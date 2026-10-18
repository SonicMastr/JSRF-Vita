#include "draw_fixture.h"

#include <algorithm>
#include <cstring>

#include "../../xshader/microcode_builder.h"
#include "gxm/m17/frame_walk.h"
#include "gxm/m17/state_shadow.h"
#include "gxm/m17/vita/device_vita.h"
#include "gxm_shim_internal.h"

using namespace rhi;
using namespace rhi::gxm::m17;

// ---- the shim model of a program inside the bank ------------------------------------------------------------------------

void shim_attach_program(const void* address, const ShimProgramSpec& spec) {
    std::lock_guard<std::recursive_mutex> lock(shim::mutex());
    shim::ProgramModel& model = shim::state().programs[reinterpret_cast<const SceGxmProgram*>(address)];
    model.spec = spec;
    model.spec.size_bytes = std::max(spec.size_bytes, 16u);
    model.parameters.clear();
    for (const ShimParameter& parameter : spec.parameters)
        model.parameters.push_back(std::make_unique<ShimParameter>(parameter));
}

namespace t30 {

namespace {

// "GXP\0", zeros, and the size field the bank checks at +8 (bank_format.h kGxpHeaderBytes, kGxpSizeFieldOffset).
std::vector<uint8_t> fake_gxp() {
    std::vector<uint8_t> bytes(kGxpHeaderBytes, 0);
    bytes[0] = 'G';
    bytes[1] = 'X';
    bytes[2] = 'P';
    const uint32_t size = kGxpHeaderBytes;
    std::memcpy(bytes.data() + kGxpSizeFieldOffset, &size, sizeof size);
    return bytes;
}

ShimParameter attribute(const std::string& name, unsigned reg) {
    ShimParameter parameter;
    parameter.name = name;
    parameter.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
    parameter.type = SCE_GXM_PARAMETER_TYPE_F32;
    parameter.component_count = 4;
    parameter.resource_index = reg;
    return parameter;
}

ShimParameter uniform(const std::string& name, unsigned word_offset) {
    ShimParameter parameter;
    parameter.name = name;
    parameter.category = SCE_GXM_PARAMETER_CATEGORY_UNIFORM;
    parameter.type = SCE_GXM_PARAMETER_TYPE_F32;
    parameter.component_count = 4;
    parameter.resource_index = word_offset;
    return parameter;
}

}  // namespace

ShimProgramSpec vertex_spec(const std::vector<std::string>& attribute_names, bool nv2a_defaults, bool points) {
    ShimProgramSpec spec;
    spec.type = SCE_GXM_VERTEX_PROGRAM;
    spec.size_bytes = 32;
    spec.writes_point_size = points;
    // psp2cgc numbers the registers of the attributes it keeps in declaration order (fixed_vertex_cg.h): 0, 4, 8, ...
    for (size_t i = 0; i < attribute_names.size(); ++i)
        spec.parameters.push_back(attribute(attribute_names[i], unsigned(4 * i)));
    if (nv2a_defaults) {
        spec.parameters.push_back(uniform("nv_target", 0));
        spec.parameters.push_back(uniform("nv_texture_scale01", 4));
        spec.parameters.push_back(uniform("nv_texture_scale23", 8));
        spec.parameters.push_back(uniform("nv_special", 12));
        spec.default_uniform_buffer_bytes = 64;
    }
    return spec;
}

ShimProgramSpec fragment_spec() {
    ShimProgramSpec spec;
    spec.type = SCE_GXM_FRAGMENT_PROGRAM;
    spec.size_bytes = 32;
    return spec;
}

TestBank::TestBank() : identity(current_build_identity()) {}

void TestBank::add_vertex(const VertexProgramKey& key, const VertexInputs& inputs) {
    std::vector<uint8_t> bytes = encode_key(key);
    bytes.insert(bytes.begin(), 'V');
    if (std::find(encoded_.begin(), encoded_.end(), bytes) != encoded_.end()) return;
    encoded_.push_back(bytes);
    std::vector<std::string> names;
    for (const VertexInput& input : inputs.inputs) names.push_back(input_parameter_name(inputs.kind, input.id));
    vertices_.push_back({key, vertex_spec(names, inputs.kind == InputKind::Nv2a, key.points)});
}

void TestBank::add_fragment(const FragmentProgramKey& key) {
    std::vector<uint8_t> bytes = encode_key(key);
    bytes.insert(bytes.begin(), 'F');
    if (std::find(encoded_.begin(), encoded_.end(), bytes) != encoded_.end()) return;
    encoded_.push_back(bytes);
    fragments_.push_back(key);
}

void TestBank::add(const DrawKeys& keys, const VertexInputs& inputs) {
    add_vertex(keys.vertex, inputs);
    if (keys.strict_fallback) add_vertex(*keys.strict_fallback, inputs);
    add_fragment(keys.fragment);
}

Fixture::Fixture() = default;

vita::Span Fixture::allocate(const char* name, SceKernelMemBlockType type, uint32_t bytes, bool map) {
    vita::Span span;
    span.uid = sceKernelAllocMemBlock(name, type, bytes, nullptr);
    require(span.uid >= 0, std::string("allocate ") + name);
    require(sceKernelGetMemBlockBase(span.uid, &span.base) == SCE_OK, "memblock base");
    span.bytes = bytes;
    if (map) {
        require(sceGxmMapMemory(span.base, bytes, SCE_GXM_MEMORY_ATTRIB_READ) == SCE_OK, std::string("map ") + name);
        span.mapped = true;
    }
    return span;
}

ArenaBlock Fixture::add_frame_arena(uint32_t block_bytes) {
    vita::MappedArena arena;
    arena.block = allocate("frame arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, block_bytes, true);
    arena.block.uid = -1;   // the host's block: the device never frees it (the shim frees it at reset)
    arena.arena_bytes = block_bytes - 4096;
    device.frame_arenas.push_back(arena);
    return ArenaBlock{static_cast<uint8_t*>(arena.block.base), arena.arena_bytes, 4096};
}

void Fixture::open() {
    constexpr uint32_t kMiB = 1u << 20;
    session.open();
    device.context = session.context;
    device.patcher = session.patcher;
    device.serials.word = sceGxmGetNotificationRegion() + 16;
    *device.serials.word = 0;
    device.serials.next = 1;
    device.serials.submitted = 0;

    // The texture arena's first block holds the constant block (spec M17-D9a); the arena itself starts after it.
    device.texture_arena = allocate("t30 arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, kMiB, true);
    device.constant_block = device.texture_arena.base;
    for (vita::Span& slot : device.frame_slots)
        slot = allocate("t30 slot", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, kMiB, true);
    device.sequential_indices = allocate("t30 indices", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256u << 10, true);
    device.back_color = allocate("t30 colour", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 5u * (256u << 10), true);
    // What create_device does once the pools exist: the index buffer, the constant block and the slot guards.
    vita::write_static_memory(device);
    require(sceGxmColorSurfaceInit(&color_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 640, 480, 640,
                                   device.back_color.base) == SCE_OK, "colour surface");
}

void Fixture::load_bank(const TestBank& source) {
    BankWriter writer(source.identity);
    for (const TestBank::VertexEntry& entry : source.vertices_) writer.add(entry.key, fake_gxp());
    for (const FragmentProgramKey& key : source.fragments_) writer.add(key, fake_gxp());
    for (SyntheticProgram program : {SyntheticProgram::PresentVertex, SyntheticProgram::PresentFragment,
                                     SyntheticProgram::ClearVertex, SyntheticProgram::ClearFragment,
                                     SyntheticProgram::MagentaFragment})
        writer.set_synthetic(program, fake_gxp());
    bank_bytes = writer.finish();

    const uint32_t granule = 256u << 10;
    const uint32_t bytes = uint32_t((bank_bytes.size() + granule - 1) / granule * granule);
    device.bank = allocate("t30 bank", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, true);
    std::memcpy(device.bank.base, bank_bytes.data(), bank_bytes.size());
    std::string why;
    bank = BankView::open(ByteView{static_cast<const uint8_t*>(device.bank.base), bank_bytes.size()}, source.identity, why);
    require(bank.has_value(), "the test bank was refused: " + why);

    // The shim answers reflection for a program by its address, so give every bank program its model.
    for (const TestBank::VertexEntry& entry : source.vertices_)
        shim_attach_program(bank->lookup(entry.key).gxp, entry.spec);
    for (const FragmentProgramKey& key : source.fragments_) shim_attach_program(bank->lookup(key).gxp, fragment_spec());
    shim_attach_program(bank->synthetic(SyntheticProgram::PresentVertex), vertex_spec({"position", "uv"}, false));
    shim_attach_program(bank->synthetic(SyntheticProgram::ClearVertex), vertex_spec({"position", "colour"}, false));
    for (SyntheticProgram program : {SyntheticProgram::PresentFragment, SyntheticProgram::ClearFragment,
                                     SyntheticProgram::MagentaFragment})
        shim_attach_program(bank->synthetic(program), fragment_spec());
}

void Fixture::begin_scene() {
    require(sceGxmBeginScene(device.context, 0, session.target, nullptr, nullptr, nullptr, &color_surface, nullptr) ==
                SCE_OK, "sceGxmBeginScene");
}

uint32_t Fixture::end_scene() {
    const uint32_t serial = device.serials.next;
    SceGxmNotification fragment;
    fragment.address = device.serials.word;
    fragment.value = serial;
    require(sceGxmEndScene(device.context, nullptr, &fragment) == SCE_OK, "sceGxmEndScene");
    device.serials.submitted = serial;
    ++device.serials.next;
    return serial;
}

size_t count_calls(const char* name, size_t from) {
    size_t count = 0;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = from; i < calls.size(); ++i) count += calls[i].name == name;
    return count;
}

std::vector<GxmCall> calls_named(const char* name, size_t from) {
    std::vector<GxmCall> found;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = from; i < calls.size(); ++i)
        if (calls[i].name == name) found.push_back(calls[i]);
    return found;
}

namespace {
template <class T>
std::vector<T> blob_array(const GxmCall& call, size_t arg) {
    const GxmBlob* blob = shim_blob(call, arg);
    std::vector<T> values(blob ? blob->bytes.size() / sizeof(T) : 0);
    if (blob) std::memcpy(values.data(), blob->bytes.data(), values.size() * sizeof(T));
    return values;
}
}  // namespace

std::vector<SceGxmVertexAttribute> attributes_of(const GxmCall& create) { return blob_array<SceGxmVertexAttribute>(create, 2); }
std::vector<SceGxmVertexStream> streams_of(const GxmCall& create) { return blob_array<SceGxmVertexStream>(create, 4); }

DrawCall fixed_draw(FrameList& frame, uint32_t vertex_count) {
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    // Stage 1 reads UV1, which the layout lacks, so the program reads the constant block (stream 1) as well: a stage
    // fragment program's vertex program reads no specular, UV2 or UV3 (fixed_vertex_cg.h), the attributes it fed before.
    draw.program.tex_source[1] = TexSource::UV1;
    draw.layout.stride = 24;
    draw.layout.count = 3;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float2, 16};
    std::vector<uint8_t> vertices(size_t(vertex_count) * 24);
    for (size_t i = 0; i < vertices.size(); ++i) vertices[i] = uint8_t(i * 7 + 1);
    draw.vertices = frame.append(vertices.data(), vertices.size());
    draw.count = vertex_count;
    return draw;
}

std::shared_ptr<const VertexProgramSnapshot> nv2a_snapshot(bool bounded) {
    namespace xt = xshader_test;
    auto mov = [](uint32_t input, uint32_t out, bool last) {
        xt::Fields fields;
        fields.mac = xt::kMacMov;
        fields.a_mux = xt::kMuxInput;
        fields.input = input;
        fields.out_mask = 15;
        fields.out_address = xt::output_address(out);
        fields.final = last ? 1 : 0;
        return xt::encode(fields);
    };
    xt::Fields constant;   // mov oD1, c[1]: one static constant binding, so the draw has a uniform block
    constant.mac = xt::kMacMov;
    constant.a_mux = xt::kMuxConstant;
    constant.constant = 96 + 1;
    constant.out_mask = 15;
    constant.out_address = xt::output_address(4);
    constant.final = 1;
    const std::vector<uint32_t> words = xt::program({mov(0, 0, false), mov(3, 3, false), xt::encode(constant)});
    xshader::VertexGlslLimits limits;
    limits.declared_inputs = 0x0009;
    if (bounded) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    require(bool(snapshot), reason);
    return snapshot;
}

DrawCall nv2a_draw(FrameList& frame, const std::shared_ptr<const VertexProgramSnapshot>& snapshot, uint64_t generation,
                   uint32_t vertex_count) {
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
    std::vector<uint8_t> vertices(size_t(vertex_count) * 32);
    for (size_t i = 0; i < vertices.size(); ++i) vertices[i] = uint8_t(i * 5 + 3);
    draw.vertices = frame.append(vertices.data(), vertices.size());
    draw.count = vertex_count;
    float constants[192][4] = {};
    std::string reason;
    draw.vertex_data = VertexDrawData::create(snapshot, constants, 640, 480, 1.0f, reason, false, generation);
    require(bool(draw.vertex_data), reason);
    return draw;
}

VertexInputs inputs_of(const DrawCall& call, const DrawKeys& keys) {
    VertexInputs inputs;
    std::string reason;
    if (call.program.vertex == VertexMode::Nv2a) {
        require(nv2a_vertex_inputs(call.vertex_data->shader(), call.layout, inputs, reason), reason);
    } else {
        require(fixed_vertex_inputs(keys.vertex.fixed, call.layout, inputs, reason), reason);
    }
    return inputs;
}

FrameList make_frame(const std::function<void(FrameList&)>& fill, const ArenaBlock* block) {
    static uint64_t number = 1000;
    FrameList frame;
    if (block) frame.bind_block(*block);
    frame.begin_frame(number++);
    frame.begin_pass(Target::Backbuffer, ClearOp{});
    fill(frame);
    frame.end_pass();
    frame.present();
    return frame;
}

Rig::Rig() { f.open(); }

void Rig::expect(const FrameList& frame) {
    expect_deriver.walk(frame, [&](const DrawCall& call) {
        const DrawKeys keys = expect_deriver.derive(frame, call, emitter_config.compat);
        bank.add(keys, inputs_of(call, keys));
    });
}

bool Rig::start(std::string& err) {
    f.load_bank(bank);
    cache = std::make_unique<vita::ProgramCache>(f.device, *f.bank, deriver.table(), cache_config, f.stats, f.misses,
                                                 [this](const std::string& line) { f.log_lines.push_back(line); });
    if (!cache->initialize(err)) return false;
    notifications = std::make_unique<vita::GxmNotifications>(f.device.serials.word);
    // The arena starts after the constant block (static_data.h), which create_device wrote.
    arena = std::make_unique<TextureArena>(f.device.texture_arena_base(), f.device.texture_arena_bytes(), *notifications);
    emitter = std::make_unique<vita::DrawEmitter>(f.device, *cache, *arena, f.stats, emitter_config);
    return emitter->initialize(err);
}

bool Rig::run(const FrameList& frame, std::string& err) {
    if (!arena->validate_frame(frame, err)) return false;
    // The emitter derives each draw's keys with `deriver`, which sees the texture commands where they sit in the frame.
    struct Visitor {
        Rig& rig;
        const FrameList& frame;
        std::string& err;
        bool ok = true;
        void begin_frame(uint64_t) {
            const uint32_t last = rig.f.device.serials.next + uint32_t(frame.pass_count()) - 1;
            ok = rig.emitter->begin_frame(last, err);
        }
        void begin_pass(const PassBegin&) {
            if (!ok) return;
            rig.f.begin_scene();
            rig.emitter->scene_began();
        }
        void clear(const ClearOp&) {}
        void draw(const DrawCall& call) {
            if (!ok) return;
            ok = rig.emitter->draw(frame, call, rig.deriver, true, err);
        }
        void end_pass() {
            if (!ok) return;
            rig.f.end_scene();
        }
        void present() {}
        void create_texture(const TextureCreate& create) {
            rig.deriver.apply_create(create);
            // Colour and depth targets live in the render-target pool (plan Task 26), not in the texture arena.
            if (ok && create.desc.usage == TextureUsage::Sampled) ok = rig.arena->create(create.id, create.desc, err);
        }
        void update_texture(const TextureUpdate& update) {
            rig.deriver.apply_update(frame, update);
            if (ok) ok = rig.arena->update(update.id, update.mip, frame.texture_bytes(update), update.data.size, err);
        }
        void destroy_texture(TextureId id) {
            rig.deriver.apply_destroy(id);
            if (ok) ok = rig.arena->destroy(id, err);
        }
    };
    Visitor visitor{*this, frame, err};
    walk_frame(frame, visitor);
    emitter->end_frame();
    return visitor.ok;
}

}  // namespace t30
