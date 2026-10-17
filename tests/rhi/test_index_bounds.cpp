#include <doctest/doctest.h>
#include "index_bounds.h"

#include <cstdint>
#include <cstring>
#include <memory>

namespace {
void put_index(uint8_t* bytes, uint32_t position, uint16_t value) {
    std::memcpy(bytes + size_t(position) * 2, &value, sizeof(value));
}

bool scalar_bounds(const uint8_t* bytes, uint32_t count, uint32_t vertices) {
    for (uint32_t i = 0; i < count; ++i) {
        uint16_t value;
        std::memcpy(&value, bytes + size_t(i) * 2, sizeof(value));
        if (value >= vertices) return false;
    }
    return true;
}
}

TEST_CASE("index bounds check all alignments, lanes and exact allocation tails") {
    for (unsigned offset = 0; offset < 16; ++offset) {
        for (uint32_t count = 0; count <= 65; ++count) {
            // The requested bytes end exactly at the allocation boundary. An
            // ASan run detects vector-tail reads beyond the caller's range.
            auto storage = std::make_unique<uint8_t[]>(size_t(offset) + size_t(count) * 2);
            uint8_t* bytes = storage.get() + offset;
            for (uint32_t vertices : {0u, 1u, 7u, 65535u, 65536u, UINT32_MAX}) {
                for (uint32_t i = 0; i < count; ++i)
                    put_index(bytes, i, uint16_t(vertices ? (i * 97u) % vertices : 0));
                CHECK(rhi::detail::indices_fit_vertices(bytes, count, vertices) ==
                      scalar_bounds(bytes, count, vertices));
                if (vertices <= UINT16_MAX) {
                    for (uint32_t i = 0; i < count; ++i) {
                        uint16_t previous;
                        std::memcpy(&previous, bytes + size_t(i) * 2, sizeof(previous));
                        put_index(bytes, i, uint16_t(vertices));
                        CHECK_FALSE(rhi::detail::indices_fit_vertices(bytes, count, vertices));
                        put_index(bytes, i, previous);
                    }
                }
            }
        }
    }
}

TEST_CASE("index bounds include the highest uint16 value and empty ranges") {
    const uint8_t little_endian[] = {0xff, 0xff};
    CHECK_FALSE(rhi::detail::indices_fit_vertices(little_endian, 1, 65535));
    CHECK(rhi::detail::indices_fit_vertices(little_endian, 1, 65536));
    CHECK(rhi::detail::indices_fit_vertices(nullptr, 0, 0));
    // No possible uint16 index can reach this vertex count. No index read is
    // necessary; structural arena checks remain in check_draw before this call.
    CHECK(rhi::detail::indices_fit_vertices(nullptr, 100, 65536));
}
