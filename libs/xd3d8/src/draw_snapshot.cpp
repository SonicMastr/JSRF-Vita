#include "draw_snapshot.h"

#include <cstring>

namespace xd3d8::detail {
namespace {

uint64_t load64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, sizeof v);   // memcpy: neither buffer is known to be 8-byte aligned
    return v;
}

// Whether two kSnapshotBytes buffers are equal. It runs at every draw, so it compares 32 bytes per branch (four 8-byte
// XORs ORed together) where a byte-wise memcmp, as some C libraries implement it, would branch per byte.
bool same_bytes(const uint8_t* a, const uint8_t* b) {
    static_assert(kSnapshotBytes % 8 == 0, "the tail loop compares whole 8-byte words");
    size_t i = 0;
    for (; i + 32 <= kSnapshotBytes; i += 32) {
        const uint64_t diff = (load64(a + i) ^ load64(b + i)) | (load64(a + i + 8) ^ load64(b + i + 8)) |
                              (load64(a + i + 16) ^ load64(b + i + 16)) | (load64(a + i + 24) ^ load64(b + i + 24));
        if (diff != 0) return false;
    }
    for (; i < kSnapshotBytes; i += 8)
        if (load64(a + i) != load64(b + i)) return false;
    return true;
}

}  // namespace

uint32_t snapshot_host_inputs(bool pixel_shader_set, const bool (&stage_has_texture)[4]) {
    uint32_t host = pixel_shader_set ? 1u : 0u;
    for (int n = 0; n < 4; ++n)
        if (stage_has_texture[n]) host |= 2u << n;
    return host;
}

bool DrawStateCache::same_inputs(const uint8_t* guarded, uint32_t host) {
    if (primed_ && host == host_ && same_bytes(guarded, guarded_)) return true;
    std::memcpy(guarded_, guarded, kSnapshotBytes);
    host_ = host;
    primed_ = true;
    forget_values();
    return false;
}

void DrawStateCache::forget_values() {
    has_pipeline = false;
    has_pixel = false;
    has_sampler = 0;
}

}  // namespace xd3d8::detail
