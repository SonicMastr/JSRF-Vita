#include "gxm/m17/key_table.h"

namespace rhi::gxm::m17 {
namespace {

uint64_t pack_fixed(const FixedVertexKey& key) {
    return uint64_t(key.mode) | uint64_t(key.lighting) << 2 | uint64_t(key.tex_source[0]) << 3 |
           uint64_t(key.tex_source[1]) << 5 | uint64_t(key.tex_matrix[0]) << 7 | uint64_t(key.tex_matrix[1]) << 8 |
           uint64_t(key.diffuse_d3dcolor) << 9 | uint64_t(key.specular_d3dcolor) << 10 |
           uint64_t(key.point_size_input) << 11 | uint64_t(key.points) << 12;
}

}  // namespace

uint64_t key_hash(const VertexProgramKey& key) {
    KeyHasher h;
    h.add(uint64_t(key.family));
    if (key.family == Family::FixedVertex) {
        h.add(pack_fixed(key.fixed));
    } else {
        h.add(uint64_t(key.lowering) | uint64_t(key.points) << 8 | uint64_t(key.xvs.size()) << 16);
        for (const uint32_t word : key.xvs) h.add(word);
    }
    return h.finish();
}

uint64_t key_hash(const FragmentProgramKey& key) {
    KeyHasher h;
    uint64_t reads = 0;
    for (size_t stage = 0; stage < key.reads.size(); ++stage) {
        const StageReadBits& bits = key.reads[stage];
        const uint64_t byte = uint64_t(bits.bias) | uint64_t(bits.unit_q) << 2 | uint64_t(bits.fold_u) << 3 |
                              uint64_t(bits.fold_v) << 4;
        reads |= byte << (8 * stage);
    }
    h.add(uint64_t(key.family) | uint64_t(key.certified_alpha) << 8 | reads << 16);
    if (key.family == Family::Stage) {
        uint64_t word = key.stage.lod_free;
        for (size_t i = 0; i < key.stage.values.size(); ++i) {
            word = word << 8 | key.stage.values[i];
            if (i % 7 == 6) {
                h.add(word);
                word = 0;
            }
        }
        h.add(word);
    } else {
        h.add(uint64_t(key.combiner.lod_free) | uint64_t(key.combiner.unit_q) << 8);
        for (const uint32_t word : key.combiner.words) h.add(word);
    }
    return h.finish();
}

uint64_t key_hash(const PairKey& key) {
    KeyHasher h;
    h.add(uint64_t(key.keys.vertex) | uint64_t(key.keys.fragment) << 32);
    h.add(uint64_t(key.keys.strict_fallback) | uint64_t(key.inputs) << 32);
    h.add(key.blend);
    return h.finish();
}

uint32_t blend_bits(const BlendKey& blend) {
    return uint32_t(blend.enabled) | uint32_t(blend.mask & 15) << 1 | uint32_t(blend.op) << 5 | uint32_t(blend.src) << 8 |
           uint32_t(blend.dst) << 12 | uint32_t(blend.alpha_src) << 16 | uint32_t(blend.alpha_dst) << 20;
}

KeyId KeyTable::intern(const VertexProgramKey& key) {
    if (last_vertex_ == 0 || !(vertices_.at(last_vertex_) == key)) last_vertex_ = vertices_.intern(key, key_hash(key));
    return last_vertex_;
}

KeyId KeyTable::intern(const FragmentProgramKey& key) {
    if (last_fragment_ == 0 || !(fragments_.at(last_fragment_) == key))
        last_fragment_ = fragments_.intern(key, key_hash(key));
    return last_fragment_;
}

DrawKeyIds KeyTable::intern(const DrawKeys& keys) {
    DrawKeyIds ids;
    ids.vertex = intern(keys.vertex);
    ids.fragment = intern(keys.fragment);
    if (keys.strict_fallback) ids.strict_fallback = intern(*keys.strict_fallback);
    return ids;
}

DrawKeys KeyTable::keys(const DrawKeyIds& ids) const {
    DrawKeys keys;
    keys.vertex = vertex(ids.vertex);
    keys.fragment = fragment(ids.fragment);
    if (ids.strict_fallback != 0) keys.strict_fallback = vertex(ids.strict_fallback);
    return keys;
}

}  // namespace rhi::gxm::m17
