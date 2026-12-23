// gxm/programs.h with a fake patcher: resolving a source, the blend patch, the vertex layout and the cache.
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "bank_image.h"
#include "doctest.h"
#include "programs.h"

using namespace jet2::gxm;
using bank_image::Image;
using bank_image::Program;

// Counts allocations, for the promise that a draw seen before allocates nothing.
static size_t g_allocations = 0;
void* operator new(size_t size) {
    ++g_allocations;
    if (void* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, size_t) noexcept { std::free(memory); }

namespace {

const std::string kVertexSource = "a vertex shader of a test";
const std::string kPixelSource = "a pixel shader of a test";

struct FakeBackend : PatcherBackend {
    std::vector<uint8_t> registered_tags;
    std::vector<VertexPatch> vertex_patches;
    std::vector<uint8_t> vertex_tags, fragment_tags;
    std::vector<FragmentPatch> fragment_patches;
    std::set<void*> live;
    std::set<uintptr_t> ids;
    bool refuse_programs = false;
    uintptr_t next = 1;

    bool register_program(const void* gxp, uint32_t size, uintptr_t* id) override {
        CHECK(size == 0x50);
        uint8_t tag = static_cast<const uint8_t*>(gxp)[0x20];
        registered_tags.push_back(tag);
        *id = (next++ << 8) | tag;
        ids.insert(*id);
        return true;
    }
    void* create() {
        if (refuse_programs) return nullptr;
        void* program = reinterpret_cast<void*>(next++ * 64);
        live.insert(program);
        return program;
    }
    void* create_vertex_program(uintptr_t id, const VertexPatch& patch) override {
        vertex_tags.push_back(static_cast<uint8_t>(id));
        vertex_patches.push_back(patch);
        return create();
    }
    void* create_fragment_program(uintptr_t id, const FragmentPatch& patch) override {
        fragment_tags.push_back(static_cast<uint8_t>(id));
        fragment_patches.push_back(patch);
        return create();
    }
    void release_vertex_program(void* program) override { CHECK(live.erase(program) == 1); }
    void release_fragment_program(void* program) override { CHECK(live.erase(program) == 1); }
    void unregister_program(uintptr_t id) override {
        CHECK(live.empty());   // every program is released before its id goes
        CHECK(ids.erase(id) == 1);
    }
};

std::vector<Program> game_programs() {
    Program vertex;
    vertex.hash = fnv1a64(kVertexSource);
    vertex.mask = 0x020B;                  // ATTR0, 1, 3, 9
    vertex.attributes = {0, 3, 9};         // the compiler removed ATTR1
    vertex.buffer_bytes = 2016;
    vertex.tag = 0x10;
    Program full;
    full.hash = fnv1a64(kPixelSource);
    full.stage = 1;
    full.samplers = 0x3;
    full.buffer_bytes = 528;
    full.tag = 0x20;
    Program plain = full;
    plain.variant = 1;
    plain.tag = 0x21;
    Program untested = full;
    untested.variant = 3;
    untested.tag = 0x22;
    Program untested_plain = full;
    untested_plain.variant = 4;
    untested_plain.tag = 0x23;
    return {vertex, full, plain, untested, untested_plain};
}

gpu::State opaque_state() {
    gpu::State state;
    std::memset(&state, 0, sizeof state);
    state.writeMask = 15;
    return state;
}

// A bank of the three game programs and the fallbacks, a cache over it, and a draw with the game's two shaders.
struct Fixture {
    Image image;
    Bank bank;
    LookupLog log{nullptr};
    FakeBackend backend;
    std::unique_ptr<ProgramCache> cache;
    ShaderRef vertex, pixel;
    gpu::State state = opaque_state();
    DrawSetup setup;

    explicit Fixture(std::vector<Program> programs = game_programs()) : image(std::move(programs)) {
        REQUIRE_MESSAGE(bank.open(image.data(), image.size()), std::string(bank.error()));
        cache = std::make_unique<ProgramCache>(bank, backend);
        vertex = resolve_shader(bank, log, gpu::STAGE_VERTEX, kVertexSource, 0x020B);
        pixel = resolve_shader(bank, log, gpu::STAGE_PIXEL, kPixelSource, 0);
        setup.vertex = &vertex;
        setup.pixel = &pixel;
        setup.state = &state;
        setup.stride = 64;
    }
    DrawPrograms draw() {
        DrawPrograms programs;
        REQUIRE(cache->programs_for(setup, &programs));
        return programs;
    }
    uint8_t tag_of(int32_t entry) const { return bank.at(static_cast<uint32_t>(entry)).gxp[0x20]; }
};

}  // namespace

TEST_CASE("a source in the bank resolves to its programs and counts a hit") {
    Fixture f;
    CHECK_FALSE(f.vertex.fallback);
    CHECK(f.tag_of(f.vertex.full) == 0x10);
    CHECK(f.vertex.noblur == -1);
    CHECK(f.tag_of(f.pixel.full) == 0x20);
    CHECK(f.tag_of(f.pixel.noblur) == 0x21);
    CHECK(f.log.hits() == 2);
    CHECK(f.log.misses() == 0);
}

TEST_CASE("a source not in the bank gets the fallback that fits it, and counts a miss") {
    Fixture f;
    struct Case {
        const char* source;
        uint16_t mask;
        uint8_t tag;
    };
    // The tag of a test fallback is its number: colour 1, texcoord 2, untransformed 4.
    for (Case c : {Case{"screen coordinates", 0x0001, 0}, Case{"screen", 0x020B, 3},
                   Case{"uses worldViewProjection", 0x0009, 5}, Case{"worldViewProjection", 0x0601, 6},
                   Case{"index only", 0x0000, 0}}) {
        ShaderRef ref = resolve_shader(f.bank, f.log, gpu::STAGE_VERTEX, c.source, c.mask);
        CHECK(ref.fallback);
        CHECK(f.tag_of(ref.full) == c.tag);
        CHECK(ref.mask == c.mask);
    }
    ShaderRef pixel = resolve_shader(f.bank, f.log, gpu::STAGE_PIXEL, "unknown pixel", 0);
    CHECK(pixel.fallback);
    CHECK(f.tag_of(pixel.full) == 8);
    CHECK(f.log.misses() == 6);
    // The same bytes with another mask are another program.
    CHECK(resolve_shader(f.bank, f.log, gpu::STAGE_VERTEX, kVertexSource, 0x000B).fallback);
}

TEST_CASE("blur is off only when every sampled stage has no blur step") {
    Fixture f;
    std::vector<float> constants(528 / 4, 0.0f);
    float* texture_scale = constants.data() + 336 / 4;
    auto off = [&] { return blur_is_off(f.bank, f.pixel, constants.data(), constants.size() * 4); };
    CHECK(off());
    texture_scale[4 * 1 + 2] = 0.5f;   // stage 1 is sampled
    CHECK_FALSE(off());
    texture_scale[4 * 1 + 2] = 0.0f;
    texture_scale[4 * 2 + 2] = 0.5f;   // stage 2 is not
    texture_scale[4 * 0 + 3] = 0.5f;   // and .w alone does not blur
    CHECK(off());
    CHECK_FALSE(blur_is_off(f.bank, f.pixel, constants.data(), 336));   // the constants stop short
    CHECK_FALSE(blur_is_off(f.bank, f.pixel, nullptr, 0));
    CHECK_FALSE(blur_is_off(f.bank, f.vertex, constants.data(), constants.size() * 4));   // no such variant
}

TEST_CASE("the blend patch") {
    bool approximated = false;
    gpu::State state = opaque_state();

    FragmentPatch patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK_FALSE(patch.blended);
    CHECK(patch.format == OutputFormat::kUchar4);
    CHECK(fragment_patch(state, gpu::FORMAT_FLOAT16, &approximated).format == OutputFormat::kHalf4);

    state.writeMask = 1 | 8;   // red and alpha
    patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK(patch.blended);
    CHECK(patch.color_mask == (2 | 1));
    CHECK(patch.color_func == BlendFunc::kNone);

    state.writeMask = 0;   // keep the program for its discard and depth, change no colour
    patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK(patch.color_mask == 15);
    CHECK(patch.color_func == BlendFunc::kAdd);
    CHECK(patch.color_src == BlendFactor::kZero);
    CHECK(patch.color_dst == BlendFactor::kOne);
    CHECK(patch.alpha_src == BlendFactor::kZero);
    CHECK(patch.alpha_dst == BlendFactor::kOne);

    state.writeMask = 7;
    state.blendEnable = 1;
    state.blendOp = gpu::OP_REV_SUBTRACT;
    state.srcColour = gpu::BLEND_DEST_COLOR;
    state.dstColour = gpu::BLEND_INV_SRC_ALPHA;
    state.srcAlpha = gpu::BLEND_SRC_ALPHA_SAT;
    state.dstAlpha = gpu::BLEND_INV_DEST_ALPHA;
    patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK(patch.color_mask == (2 | 4 | 8));
    CHECK(patch.color_func == BlendFunc::kReverseSubtract);
    CHECK(patch.alpha_func == BlendFunc::kReverseSubtract);
    CHECK(patch.color_src == BlendFactor::kDstColor);
    CHECK(patch.color_dst == BlendFactor::kOneMinusSrcAlpha);
    CHECK(patch.alpha_src == BlendFactor::kOne);   // saturate is 1 in the alpha channel
    CHECK(patch.alpha_dst == BlendFactor::kOneMinusDstAlpha);
    CHECK_FALSE(approximated);

    state.blendOp = gpu::OP_MAX;
    patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK(patch.color_src == BlendFactor::kOne);   // libgxm requires ONE for MIN and MAX
    CHECK(patch.color_dst == BlendFactor::kOne);
    CHECK(patch.alpha_src == BlendFactor::kOne);

    state.blendOp = gpu::OP_ADD;
    state.srcColour = gpu::BLEND_FACTOR;
    state.dstColour = gpu::BLEND_INV_FACTOR;
    patch = fragment_patch(state, gpu::FORMAT_BGRA8, &approximated);
    CHECK(approximated);
    CHECK(patch.color_src == BlendFactor::kSrcAlpha);
    CHECK(patch.color_dst == BlendFactor::kOneMinusSrcAlpha);
}

TEST_CASE("a blend that changes nothing needs no blend info") {
    bool approximated = false;
    gpu::State state = opaque_state();
    state.blendEnable = 1;
    state.srcColour = state.srcAlpha = gpu::BLEND_ONE;
    state.dstColour = state.dstAlpha = gpu::BLEND_ZERO;
    CHECK_FALSE(fragment_patch(state, gpu::FORMAT_BGRA8, &approximated).blended);
}

TEST_CASE("the first draw registers and patches; the attributes keep their places in the vertex") {
    Fixture f;
    f.setup.index32 = true;
    DrawPrograms programs = f.draw();
    CHECK(programs.vertex != nullptr);
    CHECK(programs.fragment != nullptr);
    CHECK(programs.vertex_buffer_bytes == 2016);
    CHECK(programs.pixel_buffer_bytes == 528);
    CHECK(programs.samplers == 0x3);
    CHECK_FALSE(programs.vertex_fallback);
    CHECK(f.backend.registered_tags == std::vector<uint8_t>{0x10, 0x20});
    REQUIRE(f.backend.vertex_patches.size() == 1);
    const VertexPatch& patch = f.backend.vertex_patches[0];
    CHECK(patch.stride == 64);
    CHECK(patch.index32);
    REQUIRE(patch.count == 3);
    CHECK(patch.slots[0].offset == 0);
    CHECK(patch.slots[1].offset == 32);   // ATTR3, after ATTR0 and the unused ATTR1
    CHECK(patch.slots[1].reg == 4);
    CHECK(patch.slots[2].offset == 48);
}

TEST_CASE("a draw whose alpha test cannot fail takes the program without it") {
    Fixture f;
    f.setup.without_test = true;
    const DrawPrograms untested = f.draw();
    f.setup.without_blur = true;
    const DrawPrograms plain = f.draw();
    CHECK(untested.fragment != plain.fragment);
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x22, 0x23});
}

TEST_CASE("a combination drawn before comes from the cache and allocates nothing") {
    Fixture f;
    DrawPrograms first = f.draw();
    f.setup.without_blur = true;
    DrawPrograms plain = f.draw();
    CHECK(plain.fragment != first.fragment);
    CHECK(plain.vertex == first.vertex);
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x20, 0x21});

    size_t allocations = g_allocations;
    DrawPrograms again = f.draw();   // the last one used
    f.setup.without_blur = false;
    DrawPrograms back = f.draw();    // from the table
    CHECK(g_allocations == allocations);
    CHECK(again.fragment == plain.fragment);
    CHECK(back.fragment == first.fragment);
    CHECK(f.cache->stats().last_used_hits == 1);
    CHECK(f.cache->stats().table_hits == 1);
    CHECK(f.cache->stats().vertex_programs == 1);
    CHECK(f.cache->stats().fragment_programs == 2);
    CHECK(f.cache->stats().registered == 3);
}

TEST_CASE("each part of the key patches what it should and no more") {
    Fixture f;
    f.draw();
    f.state.blendEnable = 1;   // a new fragment program, the same vertex program
    f.state.srcColour = f.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
    f.state.dstColour = f.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    f.draw();
    CHECK(f.backend.vertex_patches.size() == 1);
    CHECK(f.backend.fragment_patches.size() == 2);
    f.state.depthEnable = 1;   // not baked into a program
    f.state.cull = gpu::CULL_BACK;
    f.draw();
    CHECK(f.backend.fragment_patches.size() == 2);
    f.setup.target = gpu::FORMAT_FLOAT16;
    f.draw();
    CHECK(f.backend.fragment_patches.size() == 3);
    f.setup.stride = 80;
    f.draw();
    f.setup.index32 = true;
    f.draw();
    CHECK(f.backend.vertex_patches.size() == 3);
    CHECK(f.backend.fragment_patches.size() == 3);
    CHECK(f.backend.registered_tags.size() == 2);   // each program is registered once
}

TEST_CASE("a fallback vertex program reads the vertex of the program it stands in for") {
    Fixture f;
    ShaderRef missing = resolve_shader(f.bank, f.log, gpu::STAGE_VERTEX, "worldViewProjection, unknown", 0x020B);
    f.setup.vertex = &missing;
    DrawPrograms programs = f.draw();
    CHECK(programs.vertex_fallback);
    CHECK(programs.vertex_buffer_bytes == 384);
    const VertexPatch& patch = f.backend.vertex_patches.back();
    REQUIRE(patch.count == 3);   // ATTR0, 3 and 9
    CHECK(patch.stride == 64);
    CHECK(patch.slots[1].offset == 32);
    CHECK(patch.slots[2].offset == 48);
}

TEST_CASE("a refused program skips the draw, is not cached and is counted") {
    Fixture f;
    f.backend.refuse_programs = true;
    DrawPrograms programs;
    CHECK_FALSE(f.cache->programs_for(f.setup, &programs));
    CHECK(f.cache->stats().failures == 1);
    f.backend.refuse_programs = false;
    CHECK(f.cache->programs_for(f.setup, &programs));
}

TEST_CASE("destroying the cache releases every program and then every id") {
    Fixture f;
    f.draw();
    f.setup.without_blur = true;
    f.draw();
    f.cache.reset();
    CHECK(f.backend.live.empty());
    CHECK(f.backend.ids.empty());
}

// A second bank as JET2_REFERENCE_BANK holds it: the full pixel program differs, the one without blur is the same
// bytes, and the two without the alpha test are missing.
std::vector<Program> reference_programs() {
    std::vector<Program> programs = game_programs();
    programs.resize(3);   // the vertex program, the full pixel program and the one without blur
    programs[1].tag = 0x30;
    return programs;
}

TEST_CASE("a reference shader takes the other bank's programs, and the main ones where they are the same bytes") {
    Fixture f;
    Image image{reference_programs()};
    Bank reference;
    REQUIRE_MESSAGE(reference.open(image.data(), image.size()), std::string(reference.error()));
    bool covered = false;
    const ShaderRef vertex = resolve_reference(f.bank, reference, f.vertex, &covered);
    CHECK(covered);
    CHECK(vertex.full == f.vertex.full);   // the same bytes: registered once
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    CHECK_FALSE(covered);                  // no programs without the alpha test
    CHECK(pixel.full >= static_cast<int32_t>(f.bank.size()));
    CHECK(pixel.noblur == f.pixel.noblur);
    CHECK(pixel.notest == f.pixel.notest);
    CHECK(pixel.noblur_notest == f.pixel.noblur_notest);
    const ShaderRef unknown = resolve_shader(f.bank, f.log, gpu::STAGE_PIXEL, "unknown pixel", 0);
    CHECK(resolve_reference(f.bank, reference, unknown, &covered).full == unknown.full);   // fallbacks stay
    CHECK(covered);
}

TEST_CASE("the cache draws a reference shader with the reference bank's program, registering each once") {
    Fixture f;
    Image image{reference_programs()};
    Bank reference;
    REQUIRE(reference.open(image.data(), image.size()));
    f.cache = std::make_unique<ProgramCache>(f.bank, f.backend, &reference);
    const DrawPrograms own = f.draw();
    bool covered;
    const ShaderRef vertex = resolve_reference(f.bank, reference, f.vertex, &covered);
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    f.setup.vertex = &vertex;
    f.setup.pixel = &pixel;
    const DrawPrograms other = f.draw();
    CHECK(other.vertex == own.vertex);
    CHECK(other.fragment != own.fragment);
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x20, 0x30});
    CHECK(f.backend.registered_tags == std::vector<uint8_t>{0x10, 0x20, 0x30});
    f.cache.reset();
    CHECK(f.backend.ids.empty());
}

// game_programs() and the two pixel programs without the texture scale.
std::vector<Program> programs_with_noscale() {
    std::vector<Program> programs = game_programs();
    Program unscaled = programs[1];
    unscaled.variant = 5;
    unscaled.tag = 0x24;
    Program untested_unscaled = programs[1];
    untested_unscaled.variant = 6;
    untested_unscaled.tag = 0x25;
    programs.push_back(unscaled);
    programs.push_back(untested_unscaled);
    return programs;
}

// Pixel constants with every stage's textureScale.xy (1, 1).
std::vector<float> unscaled_constants() {
    std::vector<float> constants(528 / 4, 0.0f);
    for (int unit = 0; unit < 4; ++unit) constants[336 / 4 + 4 * unit] = constants[336 / 4 + 4 * unit + 1] = 1.0f;
    return constants;
}

TEST_CASE("the scale is one only when every sampled 2D unit has textureScale.xy (1, 1)") {
    Fixture f{programs_with_noscale()};
    std::vector<float> constants = unscaled_constants();
    float* texture_scale = constants.data() + 336 / 4;
    auto one = [&] { return scale_is_one(f.bank, f.pixel, constants.data(), constants.size() * 4); };
    CHECK(one());
    texture_scale[4 * 2] = 0.5f;             // stage 2 is not sampled (samplers 0x3)
    CHECK(one());
    texture_scale[4 * 1 + 1] = 1.0f / 64;    // stage 1 is
    CHECK_FALSE(one());
    texture_scale[4 * 1 + 1] = 1.0f;
    CHECK_FALSE(scale_is_one(f.bank, f.pixel, constants.data(), 336));   // the constants stop short
    CHECK_FALSE(scale_is_one(f.bank, f.vertex, constants.data(), constants.size() * 4));   // no such variant
}

TEST_CASE("a cube unit's scale is not read") {
    std::vector<Program> programs = programs_with_noscale();
    programs[1].cubes = 0x2;
    Fixture f{programs};
    std::vector<float> constants = unscaled_constants();
    constants[336 / 4 + 4 * 1] = 0.0f;
    CHECK(scale_is_one(f.bank, f.pixel, constants.data(), constants.size() * 4));
}

TEST_CASE("a draw without blur whose scale is one takes the program without the scale, with and without the test") {
    Fixture f{programs_with_noscale()};
    f.setup.without_scale = true;
    f.draw();                      // a blurred draw keeps the scale
    f.setup.without_blur = true;
    f.draw();
    f.setup.without_test = true;
    f.draw();
    CHECK(f.backend.fragment_tags == std::vector<uint8_t>{0x20, 0x24, 0x25});
}

TEST_CASE("a reference shader takes no program without the scale that its bank does not hold") {
    Fixture f{programs_with_noscale()};
    Image image{game_programs()};
    Bank reference;
    REQUIRE(reference.open(image.data(), image.size()));
    bool covered = false;
    const ShaderRef pixel = resolve_reference(f.bank, reference, f.pixel, &covered);
    CHECK(covered);
    CHECK(pixel.noblur_noscale == -1);
    CHECK(pixel.noblur_notest_noscale == -1);
}

TEST_CASE("the table refuses to fill up and finds what it holds") {
    auto table = std::make_unique<FlatTable<int, 8>>();
    for (int i = 0; i < 6; ++i) CHECK(table->insert(static_cast<uint64_t>(i), 0, i));
    CHECK(table->full());
    CHECK_FALSE(table->insert(100, 0, 100));
    for (int i = 0; i < 6; ++i) CHECK(*table->find(static_cast<uint64_t>(i), 0) == i);
    CHECK(table->find(100, 0) == nullptr);
    CHECK(table->find(1, 1) == nullptr);
}
