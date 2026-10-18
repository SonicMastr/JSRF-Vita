// The interned program keys of the gxm renderer (K1: libs/rhi/src/gxm/m17/key_table.h) and KeyDeriver::derive_ids, which
// looks NV2A keys up by program snapshot instead of copying the XVS words for every draw. The property: over random
// frames, with program snapshots freed and made again between frames (so the memo evicts, and an address may come back
// as another program), derive_ids names exactly the keys derive builds from scratch.
#include <doctest/doctest.h>

#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>

#include "gxm/m17/key_table.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/vertex_inputs.h"
#include "../xshader/microcode_builder.h"

using namespace rhi;
using namespace rhi::gxm::m17;
using rhi::gxm::BlendKey;

namespace {
namespace xt = xshader_test;

struct Random {
    uint64_t state;
    uint32_t next() {   // xorshift64*: a fixed seed keeps a failure reproducible
        state ^= state >> 12; state ^= state << 25; state ^= state >> 27;
        return uint32_t((state * 0x2545F4914F6CDD1DULL) >> 32);
    }
    uint32_t below(uint32_t limit) { return next() % limit; }
    bool chance(uint32_t one_in) { return below(one_in) == 0; }
};

// An NV2A program: oPos = v0, then `extra` moves of v1 into oD0, and oT0 = v2 written either .xy (oT0.w unwritten,
// so a combiner's PROJECT2D divide can go, M16-D2b) or .xyzw. `tag` varies the words without changing the behaviour.
std::vector<uint32_t> program_words(uint32_t extra, bool texture_w, uint32_t tag) {
    std::vector<std::array<uint32_t, 4>> instructions;
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput; position.input = 0;
    position.out_mask = 15; position.out_address = xt::output_address(0);
    instructions.push_back(xt::encode(position));
    for (uint32_t i = 0; i < extra; ++i) {
        xt::Fields colour = position;
        colour.input = 1; colour.out_address = xt::output_address(3);
        colour.constant = (tag + i) % 192;   // unread by a MOV of an input: only the words differ
        instructions.push_back(xt::encode(colour));
    }
    xt::Fields texture = position;
    texture.input = 2; texture.out_mask = texture_w ? 15 : 12; texture.out_address = xt::output_address(9);
    texture.final = 1;
    instructions.push_back(xt::encode(texture));
    std::vector<uint32_t> words = {uint32_t(instructions.size()) << 16 | 0x2078};
    for (const auto& ins : instructions) words.insert(words.end(), ins.begin(), ins.end());
    return words;
}

std::shared_ptr<const VertexProgramSnapshot> make_snapshot(const std::vector<uint32_t>& words, bool bounded) {
    xshader::VertexGlslLimits limits;
    limits.constants = 192;
    limits.relative_constants = true;
    if (bounded) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(snapshot), reason);
    return snapshot;
}

// The words of a few programs; snapshots of them are made and dropped as the frames go by.
struct ProgramPool {
    std::vector<std::vector<uint32_t>> words;
    ProgramPool() {
        for (uint32_t p = 0; p < 10; ++p) words.push_back(program_words(p % 4, p % 3 == 0, p * 13));
    }
};

DrawCall random_nv2a_draw(FrameList& frame, const std::shared_ptr<const VertexProgramSnapshot>& snapshot, Random& rng,
                          bool& deferred_out) {
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.prim = rng.chance(5) ? Prim::PointList : Prim::TriangleList;
    if (rng.chance(4)) {
        // A stage program on NV2A vertices.
        draw.program.stages[0].color_op = StageOp::Modulate;
        draw.program.stages[0].alpha_op = StageOp::SelectArg1;
        draw.program.alpha_test = rng.chance(2) ? CompareFunc::Greater : CompareFunc::Always;
    } else {
        draw.program.combiners = true;
        draw.program.combiner_textures = uint8_t(rng.below(16));
        draw.program.alpha_test = CompareFunc(rng.below(8));
        draw.combiner.stage_count = 1 + rng.below(2);
        for (int stage = 0; stage < 4; ++stage) draw.combiner.texture_modes[stage] = rng.below(8);
        draw.combiner.rgb_inputs[0] = rng.below(4) << 24 | 0x01020304u;
        draw.combiner.flags = rng.below(4);
    }
    draw.layout.stride = 48;
    draw.layout.count = uint8_t(snapshot->lowered().inputs.size());
    for (uint8_t i = 0; i < draw.layout.count; ++i)
        draw.layout.attributes[i] = VertexAttribute{AttribSlot(i), AttribType::Float4, uint16_t(16 * i)};
    const uint32_t vertices = 3 + rng.below(6);
    std::vector<float> values(size_t(vertices) * 12);
    for (float& value : values) value = float(int(rng.below(200)) - 100);
    if (rng.chance(3)) values[rng.below(uint32_t(values.size()))] = 1e30f;   // sends a bounded program back to strict
    draw.vertices = frame.append(values.data(), values.size() * sizeof(float));
    draw.count = vertices;
    for (int stage = 0; stage < 4; ++stage) {
        draw.textures[stage].texture = rng.below(10);   // 0 is the white texture; 9 is never created
        draw.textures[stage].sampler.lod_bias = rng.chance(2) ? 0.0f : -0.8f;
        draw.textures[stage].sampler.mipmaps = !rng.chance(4);
        draw.textures[stage].sampler.u = rhi::AddressMode(rng.below(3));
    }
    float constants[192][4] = {};
    if (rng.chance(4)) constants[rng.below(192)][rng.below(4)] = 1e30f;
    std::string reason;
    deferred_out = rng.chance(2);
    draw.vertex_data = deferred_out ?
        VertexDrawData::create_deferred(snapshot, constants, 640, 480, 1, reason, rng.below(3)) :
        VertexDrawData::create(snapshot, constants, 640, 480, 1, reason, rng.chance(2), rng.below(3));
    REQUIRE_MESSAGE(bool(draw.vertex_data), reason);
    return draw;
}

// A fixed-function or pre-transformed draw with every key field random, or the opaque two-texture material
// (opaque_alpha.cpp) whose certificate the keys depend on.
DrawCall random_fixed_draw(FrameList& frame, Random& rng) {
    DrawCall draw;
    const bool material = rng.chance(3);
    draw.program.vertex = rng.chance(4) ? VertexMode::PreTransformed : VertexMode::FixedFunction;
    if (material) draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = material || rng.chance(2) ? CompareFunc::Greater : CompareFunc::Always;
    draw.pixel_uniforms.alpha_ref = material ? 0.25f : 0.5f;
    for (int stage = 0; stage < 2; ++stage) {
        StageKey& key = draw.program.stages[stage];
        key.color_op = key.alpha_op = StageOp::Modulate;
        key.color_arg1 = key.alpha_arg1 = StageArg::Texture;
        key.color_arg2 = key.alpha_arg2 = stage ? StageArg::Current : StageArg::Diffuse;
        draw.textures[stage].texture = 1 + rng.below(8);
        draw.textures[stage].sampler.lod_bias = rng.chance(2) ? 0.0f : 0.5f;
    }
    draw.program.tex_source[1] = TexSource::UV1;
    if (!material) {
        draw.program.lighting = rng.chance(3);
        draw.program.tex_source[0] = TexSource(rng.below(3));
        draw.program.tex_matrix[0] = rng.chance(4);
        if (rng.chance(3)) draw.program.stages[1] = StageKey{};
    }
    // Position Float3, diffuse (D3DCOLOR or Float4), UV0, UV1, and on a point list sometimes a point size.
    draw.prim = !material && rng.chance(6) ? Prim::PointList : Prim::TriangleList;
    const bool colour_bytes = material || rng.chance(2);
    uint16_t offset = 0;
    draw.layout.attributes[draw.layout.count++] = {AttribSlot::Position, AttribType::Float3, offset};
    offset += 12;
    draw.layout.attributes[draw.layout.count++] = {AttribSlot::Diffuse,
                                                   colour_bytes ? AttribType::UByte4Norm : AttribType::Float4, offset};
    offset = uint16_t(offset + (colour_bytes ? 4 : 16));
    draw.layout.attributes[draw.layout.count++] = {AttribSlot::Tex0, AttribType::Float2, offset};
    offset += 8;
    draw.layout.attributes[draw.layout.count++] = {AttribSlot::Tex1, AttribType::Float2, offset};
    offset += 8;
    if (draw.prim == Prim::PointList && rng.chance(2)) {
        draw.layout.attributes[draw.layout.count++] = {AttribSlot::PointSize, AttribType::Float1, offset};
        offset += 4;
    }
    draw.layout.stride = offset;
    for (int i : {0, 5, 10, 15}) draw.vertex_uniforms.world_view_proj[i] = 1;
    const uint32_t vertices = 3 + rng.below(4);
    std::vector<uint8_t> bytes(size_t(vertices) * offset);
    for (uint32_t v = 0; v < vertices; ++v) {
        uint8_t* at = bytes.data() + size_t(v) * offset;
        const float xyz[3] = {float(rng.below(20)), float(rng.below(20)), 0};
        std::memcpy(at, xyz, sizeof xyz);
        if (colour_bytes) {
            const uint8_t colour[4] = {1, 2, 3, uint8_t(rng.chance(6) ? 128 : 255)};
            std::memcpy(at + 12, colour, 4);
        }
    }
    draw.vertices = frame.append(bytes.data(), bytes.size());
    draw.count = vertices;
    return draw;
}

// Textures 1-8, power-of-two squares with 1-5 levels, each level opaque or not; later frames replace some levels.
void texture_commands(FrameList& frame, uint64_t number, Random& rng) {
    for (TextureId id = 1; id <= 8; ++id) {
        if (number != 0 && !rng.chance(6)) continue;
        const uint32_t levels = 1 + (id % 5);
        const TextureDesc desc{TextureFormat::RGBA8, 16, 16, levels, TextureUsage::Sampled};
        if (number == 0) frame.create_texture(id, desc);
        for (uint32_t mip = 0; mip < levels; ++mip) {
            if (number != 0 && !rng.chance(2)) continue;
            std::vector<uint8_t> texels(texture_level_size(desc, mip), 255);
            if (rng.chance(4)) texels[3] = 7;   // one translucent texel: the level is not opaque
            frame.update_texture(id, mip, texels.data(), texels.size());
        }
    }
}

void check_same(const DrawKeys& cached, const DrawKeys& fresh) {
    CHECK(cached.vertex == fresh.vertex);
    CHECK(encode_key(cached.vertex) == encode_key(fresh.vertex));
    CHECK(cached.fragment == fresh.fragment);
    CHECK(encode_key(cached.fragment) == encode_key(fresh.fragment));
    REQUIRE(cached.strict_fallback.has_value() == fresh.strict_fallback.has_value());
    if (fresh.strict_fallback) CHECK(encode_key(*cached.strict_fallback) == encode_key(*fresh.strict_fallback));
}
}  // namespace

TEST_CASE("derive_ids names the keys derive builds, over random frames whose program snapshots are freed and remade") {
    const ProgramPool pool;
    Random rng{0x1D5EED};
    KeyDeriver cached, fresh;
    // Every key seen, by its canonical bytes, with the id it was given: an id must always mean the same key.
    std::map<std::vector<uint8_t>, KeyId> vertex_ids, fragment_ids;
    std::vector<std::shared_ptr<const VertexProgramSnapshot>> live(6);
    std::set<const VertexProgramSnapshot*> addresses_seen;
    size_t snapshots_made = 0, addresses_reused = 0, deferred_draws = 0, bounded_draws = 0, nv2a_draws = 0;
    for (uint64_t number = 0; number < 240; ++number) {
        // Between frames the producer drops snapshots and makes new ones, of old words or other words, so the memo has
        // to evict (more than 64 snapshots over the run) and a freed address can come back as another program.
        for (auto& snapshot : live) {
            if (snapshot && !rng.chance(3)) continue;
            snapshot.reset();
            snapshot = make_snapshot(pool.words[rng.below(uint32_t(pool.words.size()))], !rng.chance(4));
            ++snapshots_made;
            addresses_reused += !addresses_seen.insert(snapshot.get()).second;
        }
        FrameList frame;
        frame.begin_frame(number);
        texture_commands(frame, number, rng);
        frame.begin_pass(Target::Backbuffer, ClearOp{});
        const uint32_t draws = 10 + rng.below(30);
        for (uint32_t i = 0; i < draws; ++i) {
            if (rng.chance(2)) {
                bool deferred = false;
                frame.draw(random_nv2a_draw(frame, live[rng.below(uint32_t(live.size()))], rng, deferred));
                deferred_draws += deferred;
            } else {
                frame.draw(random_fixed_draw(frame, rng));
            }
        }
        frame.end_pass();
        frame.present();

        cached.apply_uploads(frame);
        fresh.apply_uploads(frame);
        for (const DrawCall& draw : frame.draws()) {
            const bool compat = rng.chance(3);
            // The renderer's order for a deferred draw: its run copied into a slot with the proof, the lowering decided
            // from that verdict, then the ids. Otherwise derive_ids decides from the arena, as derive does.
            if (draw.vertex_data && draw.vertex_data->lowering_pending() && rng.chance(2)) {
                std::vector<uint8_t> slot(draw.vertices.size);
                const bool verdict = VertexBoundsScan(draw.layout).copy_bounded(
                    slot.data(), frame.arena().data() + draw.vertices.offset, slot.size(),
                    draw.vertices.size / draw.layout.stride);
                draw.vertex_data->resolve_lowering_proved(verdict);
            }
            const DrawKeyIds ids = cached.derive_ids(frame, draw, compat);
            const DrawKeys from_ids = cached.table().keys(ids);
            const DrawKeys reference = fresh.derive(frame, draw, compat);
            CAPTURE(number);
            check_same(from_ids, reference);
            // An id names one key, a key has one id.
            const KeyId vertex = vertex_ids.emplace(encode_key(reference.vertex), ids.vertex).first->second;
            CHECK(vertex == ids.vertex);
            const KeyId fragment = fragment_ids.emplace(encode_key(reference.fragment), ids.fragment).first->second;
            CHECK(fragment == ids.fragment);
            if (draw.program.vertex == VertexMode::Nv2a) {
                ++nv2a_draws;
                bounded_draws += reference.vertex.lowering == Lowering::Bounded;
            }
        }
        cached.apply_destroys(frame);
        fresh.apply_destroys(frame);
        // As the renderer does at every frame's end. Some frames skip it, so programs are also pushed out of the memo
        // by newer ones.
        if (!rng.chance(4)) cached.release_unused_programs();
    }
    CHECK(cached.table().vertex_count() == vertex_ids.size());
    CHECK(cached.table().fragment_count() == fragment_ids.size());
    // The run must reach what it claims to test: eviction, both lowerings, deferred draws and many distinct keys.
    CHECK(snapshots_made > 200);
    CHECK(bounded_draws > 200);
    CHECK(nv2a_draws - bounded_draws > 200);
    CHECK(deferred_draws > 200);
    CHECK(vertex_ids.size() > 30);
    CHECK(fragment_ids.size() > 100);
    MESSAGE("snapshot addresses that came back as another snapshot: " << addresses_reused);
}

TEST_CASE("the key table gives one id per distinct key, keeps references valid and grows past its first slots") {
    KeyTable table;
    Random rng{0xAB12};
    std::map<std::vector<uint8_t>, KeyId> seen;
    std::vector<const FragmentProgramKey*> references;
    for (int round = 0; round < 3000; ++round) {
        FragmentProgramKey key;
        key.family = rng.chance(2) ? Family::Stage : Family::Combiner;
        if (key.family == Family::Stage) {
            for (auto& value : key.stage.values) value = uint8_t(rng.below(3));
        } else {
            key.combiner.words[rng.below(42)] = rng.below(4);
            key.combiner.unit_q = uint8_t(rng.below(2));
        }
        key.reads[rng.below(4)].bias = BiasForm(rng.below(3));
        key.certified_alpha = CompareFunc(rng.below(8));
        const KeyId id = table.intern(key);
        const auto inserted = seen.emplace(encode_key(key), id);
        CHECK(inserted.first->second == id);   // a key seen before gets its old id
        if (inserted.second) {
            CHECK(id == seen.size());          // a new key gets the next id
            references.push_back(&table.fragment(id));
        }
        CHECK(table.fragment(id) == key);
    }
    CHECK(seen.size() > 200);                  // well past the first 64 slots
    for (size_t i = 0; i < references.size(); ++i) CHECK(references[i] == &table.fragment(KeyId(i + 1)));

    // Vertex keys and inputs: equal values share an id whichever family, different ones never do.
    VertexProgramKey nv2a;
    nv2a.xvs = {1, 2, 3};
    VertexProgramKey other = nv2a;
    other.lowering = Lowering::Bounded;
    VertexProgramKey fixed;
    fixed.family = Family::FixedVertex;
    fixed.xvs = {9};   // not part of a fixed-function key: equality and the id ignore it
    VertexProgramKey fixed_too = fixed;
    fixed_too.xvs.clear();
    CHECK(table.intern(nv2a) != table.intern(other));
    CHECK(table.intern(nv2a) == table.intern(VertexProgramKey(nv2a)));
    CHECK(table.intern(fixed) == table.intern(fixed_too));
    // Vertex inputs, as the program cache interns them, and pairs.
    IdMap<VertexInputs> inputs;
    const VertexInputs clear = clear_vertex_inputs();
    const KeyId clear_id = inputs.intern(clear, key_hash(clear));
    CHECK(inputs.intern(present_vertex_inputs(), key_hash(present_vertex_inputs())) != clear_id);
    CHECK(inputs.intern(clear_vertex_inputs(), key_hash(clear_vertex_inputs())) == clear_id);
    CHECK(inputs.at(clear_id) == clear);
    IdMap<PairKey> pairs;
    PairKey pair;
    pair.keys = DrawKeyIds{1, 2, 0};
    pair.inputs = clear_id;
    pair.blend = blend_bits(BlendKey{});
    PairKey blended = pair;
    BlendKey alpha;
    alpha.enabled = true;
    alpha.src = BlendFactor::SrcAlpha;
    blended.blend = blend_bits(alpha);
    CHECK(blended.blend != pair.blend);
    // Intern in two statements: the order in which the operands of `!=` are evaluated is unspecified (GCC takes the
    // right one first), and which key gets the first id depends on it.
    const KeyId pair_id = pairs.intern(pair, key_hash(pair));
    const KeyId blended_id = pairs.intern(blended, key_hash(blended));
    CHECK(pair_id != blended_id);
    CHECK(pairs.intern(PairKey(pair), key_hash(pair)) == pair_id);
}

TEST_CASE("blend_bits tells apart every pair of blend keys that compare unequal") {
    // Every field over its whole range, one field at a time from a base key, and random combinations.
    std::vector<BlendKey> keys;
    BlendKey base;
    keys.push_back(base);
    for (int enabled = 0; enabled < 2; ++enabled)
        for (int mask = 0; mask < 16; ++mask)
            for (int op = 0; op < 5; ++op) {
                BlendKey key = base;
                key.enabled = enabled != 0;
                key.mask = uint8_t(mask);
                key.op = BlendOp(op);
                keys.push_back(key);
            }
    Random rng{0xB1E7D};
    for (int i = 0; i < 400; ++i) {
        BlendKey key;
        key.enabled = rng.chance(2);
        key.mask = uint8_t(rng.below(16));
        key.op = BlendOp(rng.below(5));
        key.src = BlendFactor(rng.below(11));
        key.dst = BlendFactor(rng.below(11));
        key.alpha_src = BlendFactor(rng.below(11));
        key.alpha_dst = BlendFactor(rng.below(11));
        keys.push_back(key);
    }
    for (size_t a = 0; a < keys.size(); ++a)
        for (size_t b = a; b < keys.size(); ++b) {
            CAPTURE(a); CAPTURE(b);
            CHECK((keys[a] == keys[b]) == (blend_bits(keys[a]) == blend_bits(keys[b])));
        }
}

TEST_CASE("the deriver lets go of a remembered program once nothing else holds it") {
    KeyDeriver deriver;
    std::weak_ptr<const VertexProgramSnapshot> watched;
    {
        Random rng{0x51};
        const ProgramPool pool;
        const auto snapshot = make_snapshot(pool.words[0], true);
        watched = snapshot;
        FrameList frame;
        frame.begin_frame(1);
        frame.begin_pass(Target::Backbuffer, ClearOp{});
        bool deferred = false;
        frame.draw(random_nv2a_draw(frame, snapshot, rng, deferred));
        frame.end_pass();
        frame.present();
        deriver.derive_ids(frame, frame.draws()[0], false);
        deriver.release_unused_programs();   // the frame and `snapshot` still hold it
        CHECK_FALSE(watched.expired());
    }
    CHECK_FALSE(watched.expired());          // only the memo holds it now
    deriver.release_unused_programs();
    CHECK(watched.expired());
}
