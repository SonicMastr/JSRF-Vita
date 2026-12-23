// The copy benchmark of start-up (gxm/copy_bench.h): its own two copy loops copy every byte, and a run leaves the
// block in each destination and a time for each way.
#include <cmath>
#include <cstring>
#include <vector>

#include "copy_bench.h"
#include "doctest.h"

using namespace jet2::gxm;

namespace {

std::vector<uint8_t> pattern(uint32_t bytes) {
    std::vector<uint8_t> data(bytes);
    for (uint32_t i = 0; i < bytes; i++) data[i] = static_cast<uint8_t>(i * 7 + 3);
    return data;
}

}  // namespace

TEST_CASE("copy bench: the vector and word loops copy every byte and no more") {
    const std::vector<uint8_t> from = pattern(300);
    for (uint32_t bytes = 0; bytes <= 260; bytes++) {
        for (int way = 0; way < 2; way++) {
            // 16 bytes of guard on each side of the destination
            std::vector<uint8_t> to(bytes + 32, 0xEE);
            if (way == 0) copy_bench_detail::copy_by_vectors(to.data() + 16, from.data(), bytes);
            else copy_bench_detail::copy_by_words(to.data() + 16, from.data(), bytes);
            CAPTURE(bytes);
            CAPTURE(way);
            CHECK(std::memcmp(to.data() + 16, from.data(), bytes) == 0);
            for (int i = 0; i < 16; i++) {
                CHECK(to[i] == 0xEE);
                CHECK(to[16 + bytes + i] == 0xEE);
            }
        }
    }
}

TEST_CASE("copy bench: a run times every way and stays inside the memory it was given") {
    // The "uncached" memory of the test is ordinary memory with a guard after it: room for 3 blocks, so the
    // destination wraps many times in 40 blocks.
    const uint32_t room = 3 * CopyBench::kBlockBytes + 64;
    std::vector<uint8_t> memory(room + 64, 0xEE);
    const CopyBench::Times times = CopyBench::run(memory.data(), room, 40);
    for (double ns : {times.memcpy_uncached, times.vectors_uncached, times.words_uncached, times.memcpy_ring,
                      times.memcpy_resident}) {
        CHECK(std::isfinite(ns));
        CHECK(ns >= 0.0);
    }
    for (uint32_t i = 0; i < 64; i++) CHECK(memory[room + i] == 0xEE);
    // the first block of the memory holds the block the bench copies
    const std::vector<uint8_t> block = CopyBench::block();
    REQUIRE(block.size() == CopyBench::kBlockBytes);
    CHECK(std::memcmp(memory.data(), block.data(), block.size()) == 0);
}

TEST_CASE("copy bench: the line names each way with its nanoseconds a byte") {
    CopyBench::Times times;
    times.memcpy_uncached = 5.25;
    times.vectors_uncached = 4.5;
    times.words_uncached = 6.0;
    times.memcpy_ring = 1.25;
    times.memcpy_resident = 0.5;
    CHECK(CopyBench::line(times) ==
          "gxm: copy bench, 2624-byte blocks, ns a byte: to uncached memory by memcpy 5.25, by 16-byte vectors 4.50, "
          "by words 6.00; to cached memory by memcpy, a megabyte in turn 1.25, 16 KB in turn 0.50");
}
