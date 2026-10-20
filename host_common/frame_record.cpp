#include "frame_record.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <system_error>
#include <unordered_map>

#include <rhi/diffuse_alpha.h>
#include <rhi/vertex_payload.h>
#include <xshader/native_vertex.h>

#include "gxm/m17/program_keys.h"
#include "gxm_identities.h"
#include "platform.h"
#include "util/file.h"

namespace host {

namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------------------------------------------------------
// The format's reasons to change. Each assertion pins a record this format writes field by field, or an enumeration it
// range-checks. When one fails, a field or an enumerator was added: write it in the code below and raise
// kFrameRecordFormat in frame_record.h (a recording made before the change would be read wrongly).

static_assert(sizeof(rhi::PipelineState) == 18, "frame_record.cpp: code(PipelineState) lists every field");
static_assert(sizeof(rhi::StencilState) == 8, "frame_record.cpp: code(StencilState) lists every field");
static_assert(sizeof(rhi::ProgramKey) == 21, "frame_record.cpp: code(ProgramKey) lists every field");
static_assert(sizeof(rhi::StageKey) == 6, "frame_record.cpp: code(StageKey) lists every field");
static_assert(sizeof(rhi::VertexLayout) == 36, "frame_record.cpp: code(VertexLayout) lists every field");
static_assert(sizeof(rhi::VertexAttribute) == 4, "frame_record.cpp: code(VertexAttribute) lists every field");
static_assert(sizeof(rhi::Sampler) == 12, "frame_record.cpp: code(Sampler) lists every field");
static_assert(sizeof(rhi::TextureBinding) == 16, "frame_record.cpp: code(TextureBinding) lists every field");
static_assert(sizeof(rhi::Viewport) == 24, "frame_record.cpp: code(Viewport) lists every field");
static_assert(sizeof(rhi::CombinerUniforms) == 33 * 16, "frame_record.cpp: code(CombinerUniforms) lists every field");
static_assert(sizeof(rhi::VertexUniforms) == 22 * 16, "frame_record.cpp: code(VertexUniforms) writes every float");
static_assert(sizeof(rhi::PixelUniforms) == 16, "frame_record.cpp: code(PixelUniforms) lists every field");
static_assert(sizeof(rhi::ClearOp) == 32, "frame_record.cpp: code(ClearOp) lists every field");
static_assert(sizeof(rhi::TextureDesc) == 20, "frame_record.cpp: code(TextureDesc) lists every field");
// code(ArenaRange) writes offset and size; a resident range (its third field, spec M18-D4.11) never reaches it:
// write_frame writes its bytes into the arena blob first.
static_assert(sizeof(rhi::ArenaRange) == 2 * sizeof(uint32_t) + sizeof(const uint8_t*),
              "frame_record.cpp: code(ArenaRange) lists every field");

// The last enumerator of every enumeration that crosses the file as one byte.
static_assert(uint8_t(rhi::Command::Draw) == 8);
static_assert(uint8_t(rhi::TextureFormat::D24S8) == 3);
static_assert(uint8_t(rhi::TextureUsage::DepthTarget) == 2);
static_assert(uint8_t(rhi::Prim::PointList) == 4);
static_assert(uint8_t(rhi::CompareFunc::Always) == 7);
static_assert(uint8_t(rhi::BlendFactor::SrcAlphaSaturate) == 10);
static_assert(uint8_t(rhi::BlendOp::Max) == 4);
static_assert(uint8_t(rhi::StencilOp::DecrementWrap) == 7);
static_assert(uint8_t(rhi::CullMode::Back) == 2);
static_assert(uint8_t(rhi::FrontFace::Clockwise) == 1);
static_assert(uint8_t(rhi::Filter::Linear) == 1);
static_assert(uint8_t(rhi::AddressMode::Clamp) == 2);
static_assert(uint8_t(rhi::AttribSlot::PointSize) == 8);
static_assert(uint8_t(rhi::AttribType::UByte4Norm) == 4);
static_assert(uint8_t(rhi::VertexMode::Nv2a) == 2);
static_assert(uint8_t(rhi::TexSource::CameraSpaceNormal) == 2);
static_assert(uint8_t(rhi::StageOp::BlendTextureAlpha) == 4);
static_assert(uint8_t(rhi::StageArg::Diffuse) == 2);

constexpr uint32_t kNoProgram = 0xFFFFFFFFu;   // a draw's program index when it has no NV2A vertex data

// ---------------------------------------------------------------------------------------------------------------
// One reader and writer in one: every record is described once, by a function that names its fields in file order and
// calls the codec on each. Writing takes the value out, reading puts it in, so the two directions cannot disagree.

class Codec {
public:
    // Writing: appends to `out`.
    explicit Codec(std::vector<uint8_t>& out) : out_(&out) {}
    // Reading: `size` bytes at `data`.
    Codec(const uint8_t* data, size_t size) : in_(data), size_(size), reading_(true) {}

    bool reading() const { return reading_; }
    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    size_t remaining() const { return size_ - pos_; }
    size_t position() const { return reading_ ? pos_ : out_->size(); }
    void fail(const std::string& why) {
        if (error_.empty()) error_ = why;
    }

    // The first byte offset of each named group of fields, for compare_frames's report. Off unless a caller asks.
    void record_marks(std::vector<std::pair<size_t, const char*>>* marks) { marks_ = marks; }
    void mark(const char* field) {
        if (marks_) marks_->emplace_back(position(), field);
    }

    void u8(uint8_t& v) { integer(v); }
    void u16(uint16_t& v) { integer(v); }
    void u32(uint32_t& v) { integer(v); }
    void u64(uint64_t& v) { integer(v); }
    void f32(float& v) {
        uint32_t bits = 0;
        if (!reading_) std::memcpy(&bits, &v, 4);
        u32(bits);
        if (reading_) std::memcpy(&v, &bits, 4);
    }
    void flag(bool& v) {
        uint8_t byte = v ? 1 : 0;
        u8(byte);
        if (reading_) {
            if (byte > 1) fail("a flag holds " + std::to_string(byte));
            v = byte == 1;
        }
    }
    // An enumeration held in one byte, not beyond `last`.
    template <class E>
    void en(E& v, E last, const char* what) {
        uint8_t byte = uint8_t(v);
        u8(byte);
        if (!reading_) return;
        if (byte > uint8_t(last)) {
            fail(std::string("unknown ") + what + " " + std::to_string(byte));
            return;
        }
        v = E(byte);
    }
    // A byte string with its length.
    void blob(std::vector<uint8_t>& v) {
        uint32_t size = uint32_t(v.size());
        u32(size);
        if (!reading_) {
            out_->insert(out_->end(), v.begin(), v.end());
            return;
        }
        if (!ok()) return;
        if (size > remaining()) {
            fail("a length runs past the end of the file");
            return;
        }
        v.assign(in_ + pos_, in_ + pos_ + size);
        pos_ += size;
    }
    void text(std::string& v) {
        std::vector<uint8_t> bytes(v.begin(), v.end());
        blob(bytes);
        if (reading_) v.assign(bytes.begin(), bytes.end());
    }
    // The count of a list. Reading checks that the file has at least `min_bytes_each` for every element before the
    // caller allocates for them, so a damaged length cannot ask for gigabytes.
    uint32_t count(size_t n, size_t min_bytes_each) {
        uint32_t value = uint32_t(n);
        u32(value);
        if (reading_ && ok() && uint64_t(value) * min_bytes_each > remaining()) {
            fail("a count runs past the end of the file");
            value = 0;
        }
        return ok() ? value : 0;
    }

private:
    template <class T>
    void integer(T& v) {
        if (reading_) {
            if (sizeof(T) > remaining()) {
                fail("the file ends inside a value");
                v = 0;
                return;
            }
            T value = 0;
            for (size_t i = 0; i < sizeof(T); ++i) value = T(value | (T(in_[pos_ + i]) << (8 * i)));
            pos_ += sizeof(T);
            v = value;
        } else {
            for (size_t i = 0; i < sizeof(T); ++i) out_->push_back(uint8_t(uint64_t(v) >> (8 * i)));
        }
    }

    std::vector<uint8_t>* out_ = nullptr;
    const uint8_t* in_ = nullptr;
    size_t size_ = 0, pos_ = 0;
    bool reading_ = false;
    std::string error_;
    std::vector<std::pair<size_t, const char*>>* marks_ = nullptr;
};

// ---------------------------------------------------------------------------------------------------------------
// The value records, in the order of their declarations in rhi/draw_types.h and rhi/rhi.h.

void code(Codec& c, rhi::ArenaRange& r) {
    if (r.resident) c.fail("frame record: a resident range reached the codec (write_frame writes its bytes first)");
    c.u32(r.offset);
    c.u32(r.size);
}

void code(Codec& c, rhi::TextureDesc& d) {
    c.en(d.format, rhi::TextureFormat::D24S8, "texture format");
    c.u32(d.width);
    c.u32(d.height);
    c.u32(d.mip_levels);
    c.en(d.usage, rhi::TextureUsage::DepthTarget, "texture usage");
}

void code(Codec& c, rhi::ClearOp& op) {
    c.flag(op.color);
    for (float& lane : op.rgba) c.f32(lane);
    c.flag(op.depth);
    c.f32(op.z);
    c.flag(op.stencil);
    c.u8(op.s);
}

void code(Codec& c, rhi::StencilState& s) {
    c.flag(s.enable);
    c.en(s.func, rhi::CompareFunc::Always, "compare function");
    c.u8(s.ref);
    c.u8(s.read_mask);
    c.u8(s.write_mask);
    c.en(s.fail, rhi::StencilOp::DecrementWrap, "stencil operation");
    c.en(s.depth_fail, rhi::StencilOp::DecrementWrap, "stencil operation");
    c.en(s.pass, rhi::StencilOp::DecrementWrap, "stencil operation");
}

void code(Codec& c, rhi::PipelineState& p) {
    c.flag(p.blend_enable);
    c.en(p.src, rhi::BlendFactor::SrcAlphaSaturate, "blend factor");
    c.en(p.dst, rhi::BlendFactor::SrcAlphaSaturate, "blend factor");
    c.en(p.blend_op, rhi::BlendOp::Max, "blend operation");
    c.u8(p.color_write_mask);
    c.flag(p.depth_enable);
    c.en(p.depth_func, rhi::CompareFunc::Always, "compare function");
    c.flag(p.depth_write);
    code(c, p.stencil);
    c.en(p.cull, rhi::CullMode::Back, "cull mode");
    c.en(p.front_face, rhi::FrontFace::Clockwise, "front face");
}

void code(Codec& c, rhi::StageKey& s) {
    c.en(s.color_op, rhi::StageOp::BlendTextureAlpha, "stage operation");
    c.en(s.color_arg1, rhi::StageArg::Diffuse, "stage argument");
    c.en(s.color_arg2, rhi::StageArg::Diffuse, "stage argument");
    c.en(s.alpha_op, rhi::StageOp::BlendTextureAlpha, "stage operation");
    c.en(s.alpha_arg1, rhi::StageArg::Diffuse, "stage argument");
    c.en(s.alpha_arg2, rhi::StageArg::Diffuse, "stage argument");
}

void code(Codec& c, rhi::ProgramKey& k) {
    c.en(k.vertex, rhi::VertexMode::Nv2a, "vertex mode");
    c.flag(k.lighting);
    for (rhi::TexSource& source : k.tex_source) c.en(source, rhi::TexSource::CameraSpaceNormal, "texture coordinate source");
    for (bool& matrix : k.tex_matrix) c.flag(matrix);
    for (rhi::StageKey& stage : k.stages) code(c, stage);
    c.en(k.alpha_test, rhi::CompareFunc::Always, "compare function");
    c.flag(k.combiners);
    c.u8(k.combiner_textures);
}

void code(Codec& c, rhi::VertexAttribute& a) {
    c.en(a.slot, rhi::AttribSlot::PointSize, "attribute slot");
    c.en(a.type, rhi::AttribType::UByte4Norm, "attribute type");
    c.u16(a.offset);
}

void code(Codec& c, rhi::VertexLayout& l) {
    c.u16(l.stride);
    c.u8(l.count);
    for (rhi::VertexAttribute& attribute : l.attributes) code(c, attribute);   // all eight, the unused ones too
}

void code(Codec& c, rhi::Viewport& v) {
    c.f32(v.x); c.f32(v.y); c.f32(v.width); c.f32(v.height); c.f32(v.min_z); c.f32(v.max_z);
}

void code(Codec& c, rhi::Sampler& s) {
    c.en(s.min, rhi::Filter::Linear, "filter");
    c.en(s.mag, rhi::Filter::Linear, "filter");
    c.en(s.mip, rhi::Filter::Linear, "filter");
    c.flag(s.mipmaps);
    c.en(s.u, rhi::AddressMode::Clamp, "address mode");
    c.en(s.v, rhi::AddressMode::Clamp, "address mode");
    c.f32(s.lod_bias);
}

void code(Codec& c, rhi::TextureBinding& b) {
    c.u32(b.texture);
    code(c, b.sampler);
}

void code(Codec& c, rhi::CombinerUniforms& u) {
    for (uint32_t& word : u.rgb_inputs) c.u32(word);
    for (uint32_t& word : u.rgb_outputs) c.u32(word);
    for (uint32_t& word : u.alpha_inputs) c.u32(word);
    for (uint32_t& word : u.alpha_outputs) c.u32(word);
    for (auto& row : u.c0) for (float& lane : row) c.f32(lane);
    for (auto& row : u.c1) for (float& lane : row) c.f32(lane);
    for (float& lane : u.final_c0) c.f32(lane);
    for (float& lane : u.final_c1) c.f32(lane);
    for (float& lane : u.fog_color) c.f32(lane);
    for (auto& row : u.bump) for (float& lane : row) c.f32(lane);
    c.u32(u.final_abcd);
    c.u32(u.final_efg);
    c.u32(u.stage_count);
    c.u32(u.flags);
    for (uint32_t& mode : u.texture_modes) c.u32(mode);
}

void code(Codec& c, rhi::VertexUniforms& u) {
    // 22 float4 registers, the whole structure (draw_types.h): world_view_proj, world_view, tex_matrix[2], then the
    // lighting registers. It holds only floats, so it is written as the floats it is.
    float* lanes = reinterpret_cast<float*>(&u);
    for (size_t i = 0; i < sizeof(rhi::VertexUniforms) / sizeof(float); ++i) c.f32(lanes[i]);
}

void code(Codec& c, rhi::PixelUniforms& u) {
    c.f32(u.alpha_ref);
    for (float& lane : u.pad) c.f32(lane);
}

// ---------------------------------------------------------------------------------------------------------------
// NV2A vertex programs. A draw's vertex data is a program (shared by every draw of that shader) and the values the draw
// bound. The program is rebuilt from its microcode by this build's lowering with the limits libs/xd3d8/src/shaders.cpp
// creates it with; what the file holds of it is only what that call took.

struct ProgramEntry {
    std::vector<uint32_t> microcode;
    uint16_t declared_inputs = 0;   // the input registers the program reads and the vertex declaration names
    bool bounded = false;           // the snapshot also holds the bounded lowering (JSRF_FAST_VERTEX_LOWERING builds)
};

// The programs of one frame, in first-use order, with the pointer each draw finds its index by.
struct ProgramTable {
    std::vector<ProgramEntry> entries;
    std::vector<std::shared_ptr<const rhi::VertexProgramSnapshot>> snapshots;   // reading: the rebuilt programs
    std::unordered_map<const rhi::VertexProgramSnapshot*, uint32_t> index;      // writing
    bool compare = false;   // compare_frames: draws name no index, the programs are compared by their own entries
};

ProgramEntry entry_of(const rhi::VertexProgramSnapshot& snapshot) {
    ProgramEntry entry;
    entry.microcode = snapshot.microcode();
    for (const uint8_t input : snapshot.lowered().inputs) entry.declared_inputs |= uint16_t(1u << (input & 15));
    entry.bounded = snapshot.bounded_lowering() != nullptr;
    return entry;
}

void code(Codec& c, ProgramEntry& e) {
    uint32_t words = c.count(e.microcode.size(), 4);
    if (c.reading()) e.microcode.resize(words);
    for (uint32_t& word : e.microcode) c.u32(word);
    c.u16(e.declared_inputs);
    c.flag(e.bounded);
}

std::shared_ptr<const rhi::VertexProgramSnapshot> rebuild(const ProgramEntry& entry, std::string& err) {
    xshader::VertexGlslLimits limits;
    limits.constants = 192;                 // the NV2A constant file, addressed relatively (xd3d8 shaders.cpp)
    limits.relative_constants = true;
    limits.declared_inputs = entry.declared_inputs;
    if (entry.bounded) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(
        entry.microcode.data(), entry.microcode.size(), limits, err,
        xshader::find_native_vertex(entry.microcode.data(), entry.microcode.size()));
    if (!snapshot) err = "a recorded vertex program does not lower in this build: " + err;
    return snapshot;
}

// A draw's vertex data: which program, and the values this draw bound. Reading rebuilds the VertexDrawData with
// rhi::VertexDrawData::create, passing the lowering the recorded draw had selected (resolved before it is written,
// see decide_lowering), so the constants a draw binds are exactly the slots the program's lowering names and the
// replayed draw selects the same program the recorded one did.
void code_vertex_data(Codec& c, ProgramTable& table, std::shared_ptr<const rhi::VertexDrawData>& data) {
    uint32_t program = kNoProgram;
    uint8_t selected_bounded = 0;
    float width = 0, height = 0, depth_scale = 0;
    uint64_t generation = 0;
    std::vector<std::array<float, 4>> constants;
    if (!c.reading() && data) {
        const auto found = table.index.find(data->shader_snapshot().get());
        program = table.compare ? 0 : found == table.index.end() ? kNoProgram : found->second;
        const xshader::VertexGlsl* bounded = data->shader().bounded_lowering();
        selected_bounded = bounded && &data->lowering() == bounded;
        width = data->width();
        height = data->height();
        depth_scale = data->depth_scale();
        generation = data->constant_generation();
        const rhi::ConstantRows rows = data->constants();
        constants.assign(rows.begin(), rows.end());
    }
    c.u32(program);
    if (program == kNoProgram) return;
    c.u8(selected_bounded);
    c.f32(width);
    c.f32(height);
    c.f32(depth_scale);
    c.u64(generation);
    const uint32_t rows = c.count(constants.size(), 16);
    if (c.reading()) constants.resize(rows);
    for (std::array<float, 4>& row : constants)
        for (float& lane : row) c.f32(lane);
    if (!c.reading() || !c.ok()) return;

    if (program >= table.snapshots.size()) {
        c.fail("a draw names vertex program " + std::to_string(program) + " of " + std::to_string(table.snapshots.size()));
        return;
    }
    const std::shared_ptr<const rhi::VertexProgramSnapshot>& snapshot = table.snapshots[program];
    const std::vector<uint8_t>& slots = snapshot->lowered().constants;
    if (slots.size() != constants.size()) {
        c.fail("a draw binds " + std::to_string(constants.size()) + " constants where this build's lowering of its "
               "program uses " + std::to_string(slots.size()));
        return;
    }
    float file[192][4] = {};
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i] >= 192) {
            c.fail("the lowering of a recorded program names constant slot " + std::to_string(slots[i]));
            return;
        }
        std::memcpy(file[slots[i]], constants[i].data(), sizeof file[0]);
    }
    std::string reason;
    auto rebuilt = rhi::VertexDrawData::create(snapshot, file, width, height, depth_scale, reason, selected_bounded != 0,
                                               generation);
    if (!rebuilt) {
        c.fail("a recorded draw's vertex data is refused: " + reason);
        return;
    }
    const xshader::VertexGlsl* bounded = snapshot->bounded_lowering();
    if ((bounded && &rebuilt->lowering() == bounded) != (selected_bounded != 0)) {
        c.fail("a recorded draw selected a different vertex lowering than this build does");
        return;
    }
    data = std::move(rebuilt);
}

// A draw xd3d8 makes is deferred (rhi::VertexDrawData::create_deferred): which lowering it uses is decided by whoever
// consumes it first, from the draw's own vertex bytes, and until then lowering() reports the strict one. The recorder
// runs before the renderer (RecordingBackend::execute), so without this every draw would be written as strict. The
// decision is the one the renderer takes next, from the same bytes, with the same call (gles2/programs.cpp Programs::
// vertex, gxm/m17/program_keys.cpp KeyDeriver::derive), and it is stored in the draw, so the renderer finds it made.
void decide_lowering(const rhi::FrameList& frame, const rhi::DrawCall& d) {
    if (d.program.vertex != rhi::VertexMode::Nv2a || !d.vertex_data || !d.layout.stride) return;
    if (!frame.holds(d.vertices)) return;   // rhi::validate reports it
    d.vertex_data->resolve_lowering(frame.bytes(d.vertices), d.vertices.size / d.layout.stride, d.layout);
}

void code(Codec& c, rhi::DrawCall& d, ProgramTable& programs) {
    c.mark("pipeline");
    code(c, d.pipeline);
    c.mark("program");
    code(c, d.program);
    c.mark("layout");
    code(c, d.layout);
    c.mark("viewport");
    code(c, d.viewport);
    c.mark("textures");
    for (rhi::TextureBinding& binding : d.textures) code(c, binding);
    c.mark("combiner");
    code(c, d.combiner);
    c.mark("vertex uniforms");
    code(c, d.vertex_uniforms);
    c.mark("pixel uniforms");
    code(c, d.pixel_uniforms);
    c.mark("vertex range");
    code(c, d.vertices);
    c.mark("index range");
    code(c, d.indices);
    c.mark("vertex data");
    code_vertex_data(c, programs, d.vertex_data);
    c.mark("vertex texture scale");
    for (auto& stage : d.vertex_texture_scale)
        for (float& scale : stage) c.f32(scale);
    c.mark("primitive");
    c.en(d.prim, rhi::Prim::PointList, "primitive");
    c.mark("first vertex");
    c.u32(d.first);
    c.mark("count");
    c.u32(d.count);
}

// ---------------------------------------------------------------------------------------------------------------
// The frame.

const char* command_name(rhi::Command command) {
    switch (command) {
        case rhi::Command::BeginFrame: return "BeginFrame";
        case rhi::Command::BeginPass: return "BeginPass";
        case rhi::Command::EndPass: return "EndPass";
        case rhi::Command::Present: return "Present";
        case rhi::Command::CreateTexture: return "CreateTexture";
        case rhi::Command::UpdateTexture: return "UpdateTexture";
        case rhi::Command::DestroyTexture: return "DestroyTexture";
        case rhi::Command::Clear: return "Clear";
        case rhi::Command::Draw: return "Draw";
    }
    return "?";
}

// The programs the frame's draws use, once each, in first-use order.
bool collect_programs(const rhi::FrameList& frame, ProgramTable& table, std::string& err) {
    for (const rhi::DrawCall& draw : frame.draws()) {
        if (!draw.vertex_data) continue;
        const rhi::VertexProgramSnapshot* snapshot = draw.vertex_data->shader_snapshot().get();
        if (table.index.count(snapshot)) continue;
        if (snapshot->microcode().empty()) {
            err = "an NV2A draw's vertex program has no microcode, so it cannot be rebuilt from the file";
            return false;
        }
        table.index[snapshot] = uint32_t(table.entries.size());
        table.entries.push_back(entry_of(*snapshot));
    }
    return true;
}

// Writes the frame's programs, arena and commands.
bool write_frame(Codec& c, const rhi::FrameList& frame, std::string& err) {
    ProgramTable table;
    if (!collect_programs(frame, table, err)) return false;
    uint64_t number = frame.frame_number();
    c.u64(number);
    const uint32_t programs = c.count(table.entries.size(), 1);
    for (uint32_t i = 0; i < programs; ++i) code(c, table.entries[i]);
    // Spec M18-D4.11: a draw's resident vertices are written as arena bytes appended after the frame's own arena, each
    // at a 4-byte boundary as FrameList::append places them, and the draw names them there. The file is then the file
    // of the same frame with its vertices copied, and reads back as one.
    std::vector<uint8_t> arena(frame.arena().begin(), frame.arena().end());
    std::vector<rhi::ArenaRange> written_vertices(frame.draws().size());
    for (size_t i = 0; i < frame.draws().size(); ++i) {
        const rhi::ArenaRange& vertices = frame.draws()[i].vertices;
        if (!vertices.resident) continue;
        const size_t at = (arena.size() + 3) & ~size_t(3);
        arena.resize(at, 0);
        arena.insert(arena.end(), vertices.resident, vertices.resident + vertices.size);
        written_vertices[i].offset = uint32_t(at);
        written_vertices[i].size = vertices.size;
    }
    c.blob(arena);
    c.count(frame.commands().size(), 1);
    size_t passes = 0, creates = 0, updates = 0, destroys = 0, clears = 0, draws = 0;
    for (const rhi::Command command : frame.commands()) {
        uint8_t op = uint8_t(command);
        c.u8(op);
        switch (command) {
            case rhi::Command::BeginFrame:
            case rhi::Command::EndPass:
            case rhi::Command::Present:
                break;
            case rhi::Command::BeginPass: {
                rhi::Target target = frame.pass_target(passes);
                rhi::ClearOp clear = frame.pass_clear(passes++);
                c.u32(target.color);
                c.u32(target.depth);
                code(c, clear);
                break;
            }
            case rhi::Command::CreateTexture: {
                rhi::TextureCreate create = frame.texture_creates()[creates++];
                c.u32(create.id);
                code(c, create.desc);
                break;
            }
            case rhi::Command::UpdateTexture: {
                const rhi::TextureUpdate& update = frame.texture_updates()[updates++];
                uint32_t id = update.id, mip = update.mip;
                c.u32(id);
                c.u32(mip);
                bool owned = update.pixels != nullptr;
                c.flag(owned);
                if (owned) {
                    // Owned storage is written as the bytes the update means; where they sat in it is not part of
                    // the frame (rhi::FrameList::texture_bytes).
                    const uint8_t* bytes = frame.texture_bytes(update);
                    std::vector<uint8_t> level(bytes, bytes + update.data.size);
                    c.blob(level);
                } else {
                    rhi::ArenaRange range = update.data;
                    code(c, range);
                }
                break;
            }
            case rhi::Command::DestroyTexture: {
                rhi::TextureId id = frame.texture_destroys()[destroys++];
                c.u32(id);
                break;
            }
            case rhi::Command::Clear: {
                rhi::ClearOp clear = frame.clears()[clears++];
                code(c, clear);
                break;
            }
            case rhi::Command::Draw: {
                rhi::DrawCall draw = frame.draws()[draws];
                decide_lowering(frame, draw);
                if (draw.vertices.resident) draw.vertices = written_vertices[draws];
                ++draws;
                code(c, draw, table);
                break;
            }
        }
    }
    return c.ok();
}

// Reads what write_frame wrote into `frame`, a fresh list, through the same public calls a recorder uses.
bool read_frame(Codec& c, rhi::FrameList& frame) {
    ProgramTable table;
    uint64_t number = 0;
    c.u64(number);
    table.entries.resize(c.count(0, 7));
    for (ProgramEntry& entry : table.entries) {
        code(c, entry);
        if (!c.ok()) return false;
        std::string err;
        std::shared_ptr<const rhi::VertexProgramSnapshot> snapshot = rebuild(entry, err);
        if (!snapshot) {
            c.fail(err);
            return false;
        }
        table.snapshots.push_back(std::move(snapshot));
    }
    std::vector<uint8_t> arena;
    c.blob(arena);
    const uint32_t commands = c.count(0, 1);
    if (!c.ok()) return false;
    // The arena goes first so the ranges the commands carry already point into it. An empty frame list starts it at
    // offset 0, so it is the recorded arena byte for byte.
    frame.append(arena.data(), arena.size());
    for (uint32_t i = 0; i < commands && c.ok(); ++i) {
        uint8_t op = 0;
        c.u8(op);
        if (!c.ok()) break;
        if (op > uint8_t(rhi::Command::Draw)) {
            c.fail("unknown command " + std::to_string(op));
            break;
        }
        switch (rhi::Command(op)) {
            case rhi::Command::BeginFrame:
                frame.begin_frame(number);
                break;
            case rhi::Command::EndPass:
                frame.end_pass();
                break;
            case rhi::Command::Present:
                frame.present();
                break;
            case rhi::Command::BeginPass: {
                rhi::Target target;
                rhi::ClearOp clear;
                c.u32(target.color);
                c.u32(target.depth);
                code(c, clear);
                if (c.ok()) frame.begin_pass(target, clear);
                break;
            }
            case rhi::Command::CreateTexture: {
                rhi::TextureId id = 0;
                rhi::TextureDesc desc;
                c.u32(id);
                code(c, desc);
                if (c.ok()) frame.create_texture(id, desc);
                break;
            }
            case rhi::Command::UpdateTexture: {
                rhi::TextureId id = 0;
                uint32_t mip = 0;
                bool owned = false;
                c.u32(id);
                c.u32(mip);
                c.flag(owned);
                if (owned) {
                    std::vector<uint8_t> level;
                    c.blob(level);
                    if (c.ok()) frame.update_texture(id, mip, level.data(), level.size());
                } else {
                    rhi::ArenaRange range;
                    code(c, range);
                    if (c.ok()) frame.update_texture(id, mip, range);
                }
                break;
            }
            case rhi::Command::DestroyTexture: {
                rhi::TextureId id = 0;
                c.u32(id);
                if (c.ok()) frame.destroy_texture(id);
                break;
            }
            case rhi::Command::Clear: {
                rhi::ClearOp clear;
                code(c, clear);
                if (c.ok()) frame.clear(clear);
                break;
            }
            case rhi::Command::Draw: {
                rhi::DrawCall draw;
                code(c, draw, table);
                // Spec M18-D4.15: the producer's proof of the diffuse alpha is not in the file; it is made again from
                // the recorded vertices, which are the bytes the producer read.
                if (c.ok() && frame.holds(draw.vertices)) rhi::prove_diffuse_alpha(draw, frame.bytes(draw.vertices));
                if (c.ok()) frame.draw(draw);
                break;
            }
        }
    }
    return c.ok();
}

// ---------------------------------------------------------------------------------------------------------------
// The record around the frame.

void code(Codec& c, rhi::gxm::m17::BuildIdentity& id) {
    for (uint8_t& byte : id.emitter_sha256) c.u8(byte);
    c.u32(id.format);
    c.u32(id.fast_vertex_lowering);
    c.u32(id.cg_options_mask);
}

// The fewest bytes each element of a list takes in the file, which the reader checks a count against before it
// allocates (Codec::count). They must not exceed the real size of the smallest element, or a valid file is refused
// as damaged; each is the sum of the fields its code() below writes.
//   alive texture: u32 id + TextureDesc (format byte, u32 width, height, mip levels, usage byte = 14)
constexpr size_t kStartTextureBytes = 4 + 14;
//   sampled texture: u32 id + the level list's u32 count (a level is at least u32 mip + u32 length = 8)
constexpr size_t kSampledTextureMinBytes = 4 + 4;
//   target colour: u32 id, width, height + the u32 lengths of the reason text and of the colour bytes
constexpr size_t kTargetColourMinBytes = 3 * 4 + 2 * 4;
constexpr size_t kTextureLevelMinBytes = 4 + 4;

void code(Codec& c, StartTexture& t) {
    c.u32(t.id);
    code(c, t.desc);
}

void code(Codec& c, TextureLevel& level) {
    c.u32(level.mip);
    c.blob(level.bytes);
}

template <class T>
void code_list(Codec& c, std::vector<T>& list, size_t min_bytes_each) {
    const uint32_t n = c.count(list.size(), min_bytes_each);
    if (c.reading()) list.resize(n);
    for (T& item : list) code(c, item);
}

void code(Codec& c, SampledTexture& t) {
    c.u32(t.id);
    code_list(c, t.levels, kTextureLevelMinBytes);
}

void code(Codec& c, TargetColour& t) {
    c.u32(t.id);
    c.u32(t.width);
    c.u32(t.height);
    c.text(t.unavailable);
    c.blob(t.rgba);
}

// What a reader can check about a record without a renderer: that its parts describe one start state. Returns "" when
// they do, otherwise the first problem. Replay relies on these, so a damaged file fails here, by name.
std::string check_consistency(const FrameRecord& record) {
    std::unordered_map<rhi::TextureId, const rhi::TextureDesc*> alive;
    rhi::TextureId previous = 0;
    for (const StartTexture& t : record.alive) {
        if (t.id == 0 || t.id <= previous) return "the alive textures are not in increasing id order";
        if (t.desc.width == 0 || t.desc.height == 0 || t.desc.mip_levels == 0)
            return "alive texture " + std::to_string(t.id) + " has an empty size";
        previous = t.id;
        alive[t.id] = &t.desc;
    }
    previous = 0;
    for (const SampledTexture& t : record.sampled) {
        const auto found = alive.find(t.id);
        if (found == alive.end() || t.id <= previous)
            return "sampled texture " + std::to_string(t.id) + " is not alive or out of order";
        previous = t.id;
        if (found->second->usage != rhi::TextureUsage::Sampled)
            return "texture " + std::to_string(t.id) + " has levels but is not a sampled texture";
        uint32_t last_mip = 0;
        bool first = true;
        for (const TextureLevel& level : t.levels) {
            if (level.mip >= found->second->mip_levels || (!first && level.mip <= last_mip))
                return "texture " + std::to_string(t.id) + " has a level out of range or out of order";
            if (level.bytes.size() != rhi::texture_level_size(*found->second, level.mip))
                return "texture " + std::to_string(t.id) + " level " + std::to_string(level.mip) + " has the wrong size";
            last_mip = level.mip;
            first = false;
        }
    }
    std::vector<rhi::TextureId> seen;
    for (const TargetColour& t : record.targets) {
        if (std::find(seen.begin(), seen.end(), t.id) != seen.end())
            return "target " + std::to_string(t.id) + " is listed twice";
        seen.push_back(t.id);
        uint32_t width = kBackBufferWidth, height = kBackBufferHeight;
        if (t.id != kBackBufferTarget) {
            const auto found = alive.find(t.id);
            if (found == alive.end() || found->second->usage != rhi::TextureUsage::ColorTarget)
                return "target " + std::to_string(t.id) + " is not an alive colour target";
            width = found->second->width;
            height = found->second->height;
        }
        if (t.width != width || t.height != height) return "target " + std::to_string(t.id) + " has the wrong size";
        if (t.unavailable.empty() ? t.rgba.size() != size_t(width) * height * 4 : !t.rgba.empty())
            return "target " + std::to_string(t.id) + " has colour bytes that disagree with its availability";
    }
    return {};
}

// The file bytes of a record made of these parts. The lists are copied so the one function that describes each record
// can serve reading and writing; only the frame, which is large and has no setters, is described apart (write_frame,
// read_frame), and is never copied.
std::vector<uint8_t> serialize_parts(const rhi::gxm::m17::BuildIdentity& recorder, std::vector<StartTexture> alive,
                                     std::vector<SampledTexture> sampled, std::vector<TargetColour> targets,
                                     const rhi::FrameList& frame, std::string& err) {
    std::vector<uint8_t> out(kFrameRecordMagic, kFrameRecordMagic + sizeof kFrameRecordMagic);
    Codec c(out);
    uint32_t format = kFrameRecordFormat;
    c.u32(format);
    rhi::gxm::m17::BuildIdentity identity = recorder;
    code(c, identity);
    code_list(c, alive, kStartTextureBytes);
    code_list(c, sampled, kSampledTextureMinBytes);
    code_list(c, targets, kTargetColourMinBytes);
    if (!write_frame(c, frame, err)) {
        if (err.empty()) err = c.error();
        return {};
    }
    uint64_t checksum = rhi::gxm::m17::hash_bytes(out.data(), out.size());
    c.u64(checksum);
    return out;
}

}  // namespace

std::vector<uint8_t> serialize_frame_record(const FrameRecord& record, std::string& err) {
    return serialize_parts(record.recorder, record.alive, record.sampled, record.targets, record.frame, err);
}

std::vector<uint8_t> serialize_frame_alone(const rhi::FrameList& frame, std::string& err) {
    return serialize_parts(rhi::gxm::m17::BuildIdentity{}, {}, {}, {}, frame, err);
}

bool parse_frame_record(const uint8_t* bytes, size_t size, FrameRecord& record, std::string& err) {
    constexpr size_t kEnvelope = sizeof kFrameRecordMagic + 4 + 8;   // magic, version, checksum
    if (!bytes || size < sizeof kFrameRecordMagic) {
        err = "not a frame record (too short)";
        return false;
    }
    if (std::memcmp(bytes, kFrameRecordMagic, sizeof kFrameRecordMagic) != 0) {
        err = "not a frame record (bad magic)";
        return false;
    }
    if (size < kEnvelope) {
        err = "not a frame record (too short)";
        return false;
    }
    Codec header(bytes + sizeof kFrameRecordMagic, 4);
    uint32_t format = 0;
    header.u32(format);
    if (format != kFrameRecordFormat) {
        err = "frame record format version " + std::to_string(format) + " is not supported (this build reads version " +
              std::to_string(kFrameRecordFormat) + ")";
        return false;
    }
    uint64_t stored = 0;
    for (int i = 0; i < 8; ++i) stored |= uint64_t(bytes[size - 8 + size_t(i)]) << (8 * i);
    if (stored != rhi::gxm::m17::hash_bytes(bytes, size - 8)) {
        err = "frame record checksum mismatch (the file is damaged or truncated)";
        return false;
    }
    Codec c(bytes + sizeof kFrameRecordMagic + 4, size - kEnvelope);
    FrameRecord parsed;
    code(c, parsed.recorder);
    code_list(c, parsed.alive, kStartTextureBytes);
    code_list(c, parsed.sampled, kSampledTextureMinBytes);
    code_list(c, parsed.targets, kTargetColourMinBytes);
    if (c.ok()) read_frame(c, parsed.frame);
    if (c.ok() && c.remaining() != 0) c.fail("the file has bytes after the frame");
    if (!c.ok()) {
        err = "frame record: " + c.error();
        return false;
    }
    err = check_consistency(parsed);
    if (!err.empty()) {
        err = "frame record is inconsistent: " + err;
        return false;
    }
    err = rhi::validate(parsed.frame);
    if (!err.empty()) {
        err = "frame record holds an invalid frame: " + err;
        return false;
    }
    err.clear();
    record = std::move(parsed);
    return true;
}

std::string compare_frames(const rhi::FrameList& a, const rhi::FrameList& b) {
    if (a.frame_number() != b.frame_number())
        return "frame numbers differ: " + std::to_string(a.frame_number()) + " and " + std::to_string(b.frame_number());
    if (a.commands().size() != b.commands().size())
        return "command counts differ: " + std::to_string(a.commands().size()) + " and " +
               std::to_string(b.commands().size());
    for (size_t i = 0; i < a.commands().size(); ++i)
        if (a.commands()[i] != b.commands()[i])
            return "commands differ at command " + std::to_string(i) + ": " + command_name(a.commands()[i]) + " and " +
                   command_name(b.commands()[i]);
    if (a.arena().size() != b.arena().size())
        return "arena sizes differ: " + std::to_string(a.arena().size()) + " and " + std::to_string(b.arena().size());
    for (size_t i = 0; i < a.arena().size(); ++i)
        if (a.arena()[i] != b.arena()[i]) return "arena bytes differ at offset " + std::to_string(i);

    // The records of each kind, one at a time, each through the same description the file uses.
    const auto encoded = [](auto&& write) {
        std::vector<uint8_t> bytes;
        Codec c(bytes);
        write(c);
        return bytes;
    };
    for (size_t i = 0; i < a.pass_count(); ++i) {
        const auto pass = [&](const rhi::FrameList& f) {
            return encoded([&](Codec& c) {
                rhi::Target target = f.pass_target(i);
                rhi::ClearOp clear = f.pass_clear(i);
                c.u32(target.color);
                c.u32(target.depth);
                code(c, clear);
            });
        };
        if (pass(a) != pass(b)) return "pass " + std::to_string(i) + " differs (target or clear)";
    }
    for (size_t i = 0; i < a.clears().size(); ++i) {
        const auto clear = [&](const rhi::FrameList& f) {
            return encoded([&](Codec& c) {
                rhi::ClearOp op = f.clears()[i];
                code(c, op);
            });
        };
        if (clear(a) != clear(b)) return "clear " + std::to_string(i) + " differs";
    }
    for (size_t i = 0; i < a.texture_creates().size(); ++i) {
        const auto create = [&](const rhi::FrameList& f) {
            return encoded([&](Codec& c) {
                rhi::TextureCreate t = f.texture_creates()[i];
                c.u32(t.id);
                code(c, t.desc);
            });
        };
        if (create(a) != create(b)) return "texture create " + std::to_string(i) + " differs";
    }
    for (size_t i = 0; i < a.texture_updates().size(); ++i) {
        const auto update = [&](const rhi::FrameList& f) {
            const rhi::TextureUpdate& u = f.texture_updates()[i];
            std::vector<uint8_t> level(f.texture_bytes(u), f.texture_bytes(u) + u.data.size);
            return encoded([&](Codec& c) {
                uint32_t id = u.id, mip = u.mip;
                bool owned = u.pixels != nullptr;
                c.u32(id);
                c.u32(mip);
                c.flag(owned);
                c.blob(level);
            });
        };
        if (update(a) != update(b))
            return "texture update " + std::to_string(i) + " differs (id, level, bytes or storage)";
    }
    if (a.texture_destroys() != b.texture_destroys()) return "texture destroys differ";

    // Draws: the vertex programs apart (a draw names its program by a number that depends on the frame), then every
    // field, reporting the first group of fields whose bytes differ.
    for (size_t i = 0; i < a.draws().size(); ++i) {
        const rhi::DrawCall& x = a.draws()[i];
        const rhi::DrawCall& y = b.draws()[i];
        if ((x.vertex_data != nullptr) != (y.vertex_data != nullptr))
            return "draw " + std::to_string(i) + " differs in vertex data (one has none)";
        if (x.vertex_data) {
            const auto program = [&](const rhi::DrawCall& d) {
                ProgramEntry entry = entry_of(d.vertex_data->shader());
                return encoded([&](Codec& c) { code(c, entry); });
            };
            if (program(x) != program(y)) return "draw " + std::to_string(i) + " differs in its vertex program";
        }
        std::vector<std::pair<size_t, const char*>> marks;
        const auto draw = [&](const rhi::DrawCall& d) {
            std::vector<uint8_t> bytes;
            Codec c(bytes);
            c.record_marks(&marks);
            marks.clear();
            ProgramTable table;
            table.compare = true;
            rhi::DrawCall copy = d;
            code(c, copy, table);
            return bytes;
        };
        const std::vector<uint8_t> left = draw(x);
        const std::vector<std::pair<size_t, const char*>> left_marks = marks;
        const std::vector<uint8_t> right = draw(y);
        if (left == right) continue;
        size_t at = 0;
        while (at < left.size() && at < right.size() && left[at] == right[at]) ++at;
        const char* field = "?";
        for (const auto& [offset, name] : left_marks)
            if (offset <= at) field = name;
        return "draw " + std::to_string(i) + " differs in " + field;
    }
    return {};
}

std::string frame_record_file_name(uint64_t frame_number) {
    char name[48];
    std::snprintf(name, sizeof name, "frame_%016llu.jfrec", static_cast<unsigned long long>(frame_number));
    return name;
}

std::optional<uint64_t> frame_record_file_number(const std::string& name) {
    const std::string prefix = "frame_", suffix = ".jfrec";
    if (name.size() <= prefix.size() + suffix.size() || name.compare(0, prefix.size(), prefix) != 0 ||
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0)
        return std::nullopt;
    const std::string digits = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
    if (digits.size() > 20 || digits.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
    uint64_t number = 0;
    for (const char digit : digits) {
        const uint64_t value = uint64_t(digit - '0');
        if (number > (UINT64_MAX - value) / 10) return std::nullopt;   // does not fit 64 bits
        number = number * 10 + value;
    }
    // Only the recorder's own spelling: a name that parses to a number but is spelt another way is some other file.
    if (frame_record_file_name(number) != name) return std::nullopt;
    return number;
}

bool list_frame_records(const fs::path& folder, std::vector<fs::path>& files, std::string& err) {
    std::error_code ec;
    fs::directory_iterator it(platform::file_path(folder), ec);
    if (ec) {
        err = folder.string() + ": cannot read the folder (" + ec.message() + ")";
        return false;
    }
    std::vector<std::pair<uint64_t, fs::path>> found;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) break;
        const std::optional<uint64_t> number = frame_record_file_number(it->path().filename().string());
        if (number) found.emplace_back(*number, it->path());
    }
    if (ec) {
        err = folder.string() + ": cannot read the folder (" + ec.message() + ")";
        return false;
    }
    std::sort(found.begin(), found.end());
    files.clear();
    for (auto& entry : found) files.push_back(std::move(entry.second));
    return true;
}

bool read_frame_record_file(const fs::path& file, FrameRecord& record, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!read_file(file, bytes, err)) return false;
    if (!parse_frame_record(bytes.data(), bytes.size(), record, err)) {
        err = file.string() + ": " + err;
        return false;
    }
    return true;
}

bool check_record_folder(const fs::path& folder, std::string& err) {
    std::error_code ec;
    if (!fs::is_directory(platform::file_path(folder), ec)) {
        err = folder.string() + " is not a folder";
        return false;
    }
    // The files hold game data: textures, vertices and colour (AGENTS rule 3).
    if (path_is_inside_repository(folder)) {
        err = folder.string() + ": the folder is inside the repository (frame recordings hold data from the game)";
        return false;
    }
    return true;
}

bool write_frame_record_file(const fs::path& folder, const FrameRecord& record, std::string& err) {
    if (!check_record_folder(folder, err)) return false;
    const std::vector<uint8_t> bytes = serialize_frame_record(record, err);
    if (bytes.empty()) return false;
    const fs::path path = folder / frame_record_file_name(record.frame_number());
    const fs::path temporary = fs::path(path.string() + ".tmp");
    std::error_code ec;
    {
        std::ofstream out(platform::file_path(temporary), std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        out.close();
        if (out.fail()) {
            fs::remove(platform::file_path(temporary), ec);
            err = "cannot write " + temporary.string();
            return false;
        }
    }
    fs::rename(platform::file_path(temporary), platform::file_path(path), ec);
    if (ec) {
        fs::remove(platform::file_path(temporary), ec);
        err = "cannot write " + path.string();
        return false;
    }
    return true;
}

}  // namespace host
