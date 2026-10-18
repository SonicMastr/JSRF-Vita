#include "renderer_fixture.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>

#include "gxm/m17/vertex_inputs.h"
#include "gxm_shim.h"
#include "gxm_test.h"

using namespace rhi;
using namespace rhi::gxm::m17;

namespace t31 {

namespace {

std::atomic<unsigned> g_files{0};

std::string temp_name(const char* stem) {
    const unsigned number = ++g_files;
    return (std::filesystem::temp_directory_path() / (std::string("jsrf_t31_") + stem + "_" + std::to_string(number) + "_" +
                                                      std::to_string(reinterpret_cast<uintptr_t>(&g_files) & 0xFFFFF)))
        .string();
}

// "GXP\0", the program's id, zeros: a program the shim knows by id (shim_define_program_by_id).
// The size field at +8 is the one the bank checks (bank_format.h kGxpHeaderBytes, kGxpSizeFieldOffset).
std::vector<uint8_t> fake_gxp(uint32_t id) {
    std::vector<uint8_t> bytes(kGxpHeaderBytes, 0);
    bytes[0] = 'G';
    bytes[1] = 'X';
    bytes[2] = 'P';
    std::memcpy(bytes.data() + 4, &id, sizeof id);
    const uint32_t size = kGxpHeaderBytes;
    std::memcpy(bytes.data() + kGxpSizeFieldOffset, &size, sizeof size);
    return bytes;
}

StageKey modulate_texture() {
    StageKey stage;
    stage.color_op = StageOp::Modulate;
    stage.color_arg1 = StageArg::Texture;
    stage.color_arg2 = StageArg::Diffuse;
    return stage;
}

// A stage draw: the texture at stage 0 modulated by the diffuse colour.
DrawCall stage_draw(FrameList& frame, TextureId texture) {
    DrawCall draw = t30::fixed_draw(frame);
    draw.program.stages[0] = modulate_texture();
    draw.textures[0].texture = texture;
    return draw;
}

}  // namespace

BankFile::BankFile() : identity(current_build_identity()), path_(temp_name("bank")) {}

BankFile::~BankFile() {
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
}

void BankFile::expect(const FrameList& frame, bool compat) {
    deriver_.apply_uploads(frame);
    for (const DrawCall& draw : frame.draws()) {
        const DrawKeys keys = deriver_.derive(frame, draw, compat);
        const VertexInputs inputs = t30::inputs_of(draw, keys);
        const auto add_vertex = [&](const VertexProgramKey& key) {
            std::vector<uint8_t> bytes = encode_key(key);
            bytes.insert(bytes.begin(), 'V');
            if (std::find(seen_.begin(), seen_.end(), bytes) != seen_.end()) return;
            seen_.push_back(bytes);
            Vertex vertex;
            vertex.key = key;
            for (const VertexInput& input : inputs.inputs) vertex.names.push_back(input_parameter_name(inputs.kind, input.id));
            vertex.nv2a = inputs.kind == InputKind::Nv2a;
            vertex.points = key.points;
            vertices_.push_back(std::move(vertex));
        };
        add_vertex(keys.vertex);
        if (keys.strict_fallback) add_vertex(*keys.strict_fallback);
        std::vector<uint8_t> bytes = encode_key(keys.fragment);
        bytes.insert(bytes.begin(), 'F');
        if (std::find(seen_.begin(), seen_.end(), bytes) == seen_.end()) {
            seen_.push_back(bytes);
            fragments_.push_back(keys.fragment);
        }
    }
    deriver_.apply_destroys(frame);
}

const std::string& BankFile::write() {
    BankWriter writer(identity);
    uint32_t id = 100;
    bool first = true;
    const auto program = [&](const ShimProgramSpec& spec) {
        std::vector<uint8_t> bytes = fake_gxp(id);
        shim_define_program_by_id(id, spec);
        ++id;
        if (first && corrupt_first_program) bytes[0] = 'X';
        first = false;
        return bytes;
    };
    for (const Vertex& vertex : vertices_) writer.add(vertex.key, program(t30::vertex_spec(vertex.names, vertex.nv2a, vertex.points)));
    for (const FragmentProgramKey& fragment : fragments_) writer.add(fragment, program(t30::fragment_spec()));
    writer.set_synthetic(SyntheticProgram::PresentVertex, program(t30::vertex_spec({"position", "uv"}, false)));
    writer.set_synthetic(SyntheticProgram::PresentFragment, program(t30::fragment_spec()));
    writer.set_synthetic(SyntheticProgram::ClearVertex, program(t30::vertex_spec({"position", "colour"}, false)));
    writer.set_synthetic(SyntheticProgram::ClearFragment, program(t30::fragment_spec()));
    writer.set_synthetic(SyntheticProgram::MagentaFragment, program(t30::fragment_spec()));
    const std::vector<uint8_t> file = writer.finish();
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
    require(bool(out), "the test bank file could not be written to " + path_);
    return path_;
}

Rig::Rig() : miss_path(temp_name("misses")) {
    shim_reset();
    options.log = [this](const std::string& line) { log.push_back(line); };
    options.gxm_miss_path = miss_path;
    options.gxm_display_queue = 3;
}

Rig::~Rig() {
    renderer.reset();
    std::error_code ignored;
    std::filesystem::remove(miss_path, ignored);
}

bool Rig::create() {
    options.gxm_bank_path = bank.write();
    renderer = create_gxm_renderer(nullptr, options, err);
    return bool(renderer);
}

void Rig::create_ok() { require(create(), "create_gxm_renderer: " + err); }

std::vector<std::string> Rig::miss_lines() const {
    std::vector<std::string> lines;
    std::ifstream in(miss_path);
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    return lines;
}

std::vector<std::string> Rig::log_with(const std::string& prefix) const {
    std::vector<std::string> found;
    for (const std::string& line : log)
        if (line.compare(0, prefix.size(), prefix) == 0) found.push_back(line);
    return found;
}

FrameList synthetic_frame(uint64_t number, const ArenaBlock* block) {
    FrameList frame;
    if (block) frame.bind_block(*block);
    frame.begin_frame(number);
    frame.create_texture(1, TextureDesc{TextureFormat::RGBA8, 4, 4, 1, TextureUsage::Sampled});
    const std::vector<uint8_t> texels(4 * 4 * 4, 0xFF);
    frame.update_texture(1, 0, texels.data(), texels.size());
    frame.create_texture(10, TextureDesc{TextureFormat::RGBA8, 640, 480, 1, TextureUsage::ColorTarget});

    ClearOp clear_all;
    clear_all.color = true;
    clear_all.rgba[0] = 0.1f;
    clear_all.rgba[1] = 0.2f;
    clear_all.rgba[2] = 0.3f;
    clear_all.depth = true;
    clear_all.z = 1.0f;
    clear_all.stencil = true;
    clear_all.s = 0;

    frame.begin_pass(Target{10, 0}, clear_all);   // the colour target, drawn on its size's scratch depth
    frame.draw(t30::fixed_draw(frame));
    frame.end_pass();

    frame.begin_pass(Target::Backbuffer, clear_all);
    frame.draw(stage_draw(frame, 1));              // a stage draw sampling the texture
    frame.draw(stage_draw(frame, 10));             // a stage draw sampling the target drawn earlier in the frame
    DrawCall nv2a = t30::nv2a_draw(frame, t30::nv2a_snapshot(), 1);
    nv2a.program.combiners = true;                 // the combiner family, on an NV2A vertex program
    frame.draw(nv2a);
    ClearOp depth_only;
    depth_only.depth = true;
    depth_only.z = 0.5f;
    frame.clear(depth_only);                       // a clear in the middle of the pass is geometry (M17-D4a)
    frame.draw(t30::fixed_draw(frame));
    frame.end_pass();
    frame.present();
    return frame;
}

FrameList later_frame(uint64_t number) {
    FrameList frame;
    frame.begin_frame(number);
    ClearOp clear;
    clear.color = true;
    clear.depth = true;
    clear.stencil = true;
    frame.begin_pass(Target::Backbuffer, clear);
    frame.draw(stage_draw(frame, 1));
    frame.draw(t30::fixed_draw(frame));
    frame.end_pass();
    frame.present();
    return frame;
}

FrameList fragment_miss_frame(uint64_t number) {
    FrameList frame;
    frame.begin_frame(number);
    ClearOp clear;
    clear.color = true;
    clear.depth = true;
    clear.stencil = true;
    frame.begin_pass(Target::Backbuffer, clear);
    DrawCall draw = t30::fixed_draw(frame);
    draw.program.stages[0].color_op = StageOp::SelectArg2;   // a stage chain the bank was not built with
    draw.program.stages[0].color_arg2 = StageArg::Diffuse;
    draw.program.alpha_test = CompareFunc::GreaterEqual;
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    return frame;
}

FrameList vertex_miss_frame(uint64_t number) {
    FrameList frame;
    frame.begin_frame(number);
    ClearOp clear;
    clear.color = true;
    clear.depth = true;
    clear.stencil = true;
    frame.begin_pass(Target::Backbuffer, clear);
    DrawCall draw = t30::fixed_draw(frame);
    draw.program.lighting = true;
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    return frame;
}

std::vector<std::string> call_names(size_t from) {
    std::vector<std::string> names;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = from; i < calls.size(); ++i) names.push_back(calls[i].name);
    return names;
}

}  // namespace t31
