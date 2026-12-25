// The scans of new textures and meshes (gxm/scans.h): their results from a staging block are those from the game's own
// pointers, bit for bit, and an object that has none proves nothing (gxm/objects.h).
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

#include "alpha.h"
#include "create_times.h"
#include "doctest.h"
#include "gpu_gxm.h"
#include "objects.h"
#include "scan_queue.h"
#include "scans.h"
#include "texture_data.h"

namespace {

using jet2::gxm::GeometryScan;
using jet2::gxm::HeapStaging;
using jet2::gxm::ScanJob;
using jet2::gxm::ScanQueue;
using jet2::gxm::TextureScan;

// A job for a 4x4 texture of alpha 64 as the device makes one: its block is shared, the other owner's release is the
// test's to make.
std::unique_ptr<ScanJob> texture_job(jet2::gxm::Staging& staging) {
    auto job = std::make_unique<ScanJob>();
    job->is_texture = true;
    job->desc.width = job->desc.height = 4;
    const std::vector<uint8_t> texels(64, 64);
    const gpu::SubData data{texels.data(), 16, 64};
    job->bytes = jet2::gxm::texture_data_bytes(job->desc);
    job->block = staging.allocate(job->bytes);
    jet2::gxm::pack_texture_data(job->desc, &data, job->block);
    CHECK(staging.share(job->block));
    return job;
}

// The same numbers in every run.
struct Numbers {
    uint32_t state = 0x1234567u;
    uint32_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

// A texture's data as the game hands it over, with every row and slice padded: one vector a level of a face. Mostly
// opaque with holes, so that the smallest alpha and the grid have something to tell.
struct GameData {
    std::vector<std::vector<uint8_t>> levels;
    std::vector<gpu::SubData> subs;

    GameData(const gpu::TextureDesc& desc, Numbers& numbers) {
        const uint32_t count = jet2::gxm::texture_faces(desc) * jet2::gxm::texture_data_levels(desc);
        for (uint32_t n = 0; n < count; ++n) {
            const jet2::gxm::TextureLevel level =
                jet2::gxm::texture_level(desc, n % jet2::gxm::texture_data_levels(desc));
            const uint32_t row = level.row_bytes + 12, slice = row * level.rows + 20;
            std::vector<uint8_t> bytes(static_cast<size_t>(slice) * level.depth);
            for (uint8_t& byte : bytes) byte = numbers.next() % 7 == 0 ? static_cast<uint8_t>(numbers.next()) : 0xFF;
            levels.push_back(std::move(bytes));
            subs.push_back(gpu::SubData{levels.back().data(), row, slice});
        }
    }
};

void check_equal(const TextureScan& a, const TextureScan& b) {
    CHECK(a.min_alpha == b.min_alpha);
    CHECK(a.zero_first == b.zero_first);
    CHECK(a.texels_first == b.texels_first);
    CHECK(a.zero_rest == b.zero_rest);
    CHECK(a.texels_rest == b.texels_rest);
    REQUIRE((a.grid != nullptr) == (b.grid != nullptr));
    if (a.grid) CHECK(std::memcmp(a.grid->smallest, b.grid->smallest, sizeof a.grid->smallest) == 0);
}

}  // namespace

TEST_CASE("scans: a texture's scan of a staging block is that of the game's own pointers") {
    Numbers numbers;
    uint32_t grids = 0, holed = 0;
    for (const gpu::Format format : {gpu::FORMAT_BGRA8, gpu::FORMAT_BC1, gpu::FORMAT_BC2, gpu::FORMAT_BC3}) {
        for (const gpu::Kind kind : {gpu::KIND_2D, gpu::KIND_CUBE, gpu::KIND_3D}) {
            for (uint32_t levels = 1; levels <= 7; ++levels) {
                for (const bool made : {false, true}) {
                    CAPTURE(int{format});
                    CAPTURE(int{kind});
                    CAPTURE(levels);
                    CAPTURE(made);
                    gpu::TextureDesc desc;
                    desc.format = format;
                    desc.kind = kind;
                    desc.width = 64;
                    desc.height = kind == gpu::KIND_CUBE ? 64 : 32;
                    desc.depth = kind == gpu::KIND_3D ? 4 : 1;
                    desc.levels = levels;
                    desc.generateMips = made;
                    const GameData game(desc, numbers);
                    std::vector<uint8_t> block(jet2::gxm::texture_data_bytes(desc));
                    jet2::gxm::pack_texture_data(desc, game.subs.data(), block.data());
                    std::vector<gpu::SubData> tight;
                    jet2::gxm::tight_levels(desc, block.data(), tight);
                    REQUIRE(tight.size() == game.subs.size());
                    for (const bool census : {false, true}) {
                        const TextureScan from_game = jet2::gxm::scan_texture(desc, game.subs.data(), census);
                        check_equal(from_game, jet2::gxm::scan_texture(desc, tight.data(), census));
                        grids += from_game.grid != nullptr;
                        holed += census && from_game.zero_first != 0;
                    }
                }
            }
        }
    }
    CHECK(grids > 0);
    CHECK(holed > 0);
}

TEST_CASE("scans: an object without a scan's results proves nothing") {
    const gpu::Texture texture;
    CHECK(texture.min_alpha == 0);
    CHECK(texture.alpha_grid == nullptr);
    const gpu::Geometry geometry;
    CHECK(geometry.zero_w == 0);
    CHECK(geometry.triangle_cells.empty());
    CHECK(geometry.address_values.empty());
    for (int slot = 0; slot < 16; ++slot) {
        CAPTURE(slot);
        CHECK(geometry.min_w[slot] == -1.0f);
        CHECK(geometry.max_w[slot] == std::numeric_limits<float>::infinity());
        CHECK(jet2::gxm::vertex_input(geometry.min_w[slot], geometry.max_w[slot]) == jet2::gxm::AlphaInput::kUnknown);
        CHECK_FALSE(geometry.boxes[slot].known);
    }
    // and the two proofs take such bounds as no answer: a smallest w of -1, a texture of smallest alpha 0
    jet2::gxm::AlphaFormula formula;
    formula.known = true;
    formula.vertex = 1;
    jet2::gxm::AlphaBounds bounds;
    bounds.vertex = geometry.min_w[0];
    CHECK(jet2::gxm::prove_alpha_test(formula, bounds, 0) == jet2::gxm::AlphaDecision::kKeptVertex);
    CHECK_FALSE(jet2::gxm::alpha_is_one(formula, bounds));
    formula.vertex = 0;
    formula.texture[0] = 1;
    bounds.texture[0] = texture.min_alpha / 255.0f;
    CHECK(jet2::gxm::prove_alpha_test(formula, bounds, 0) == jet2::gxm::AlphaDecision::kKeptTexture);
    CHECK_FALSE(jet2::gxm::alpha_is_one(formula, bounds));
}

TEST_CASE("scans: a shared staging block is freed at its second release") {
    HeapStaging staging;
    void* const block = staging.allocate(100);
    void* const alone = staging.allocate(8);
    REQUIRE(block != nullptr);
    CHECK(reinterpret_cast<uintptr_t>(block) % alignof(std::max_align_t) == 0);
    CHECK(staging.share(block));
    CHECK(staging.live() == 2);
    staging.release(block);
    CHECK(staging.live() == 2);
    staging.release(alone);   // one owner: freed at once
    CHECK(staging.live() == 1);
    staging.release(block);
    CHECK(staging.live() == 0);
}

TEST_CASE("scans: staging blocks come from the memory the device was given") {
    static int taken, given;
    taken = given = 0;
    HeapStaging staging([](size_t bytes) { taken++; return std::malloc(bytes); },
                        [](void* block) { given++; std::free(block); });
    void* const block = staging.allocate(100);
    REQUIRE(block != nullptr);
    staging.share(block);
    staging.release(block);
    CHECK(given == 0);
    staging.release(block);
    CHECK(taken == 1);
    CHECK(given == 1);
    HeapStaging empty([](size_t) -> void* { return nullptr; }, std::free);
    CHECK(empty.allocate(100) == nullptr);
    CHECK(empty.live() == 0);
}

TEST_CASE("scans: the block is freed once whether the render thread or the scan thread releases it first") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    ScanQueue queue(staging, wake, 1u << 20);
    for (const bool render_first : {true, false}) {
        std::unique_ptr<ScanJob> job = texture_job(staging);
        void* const block = job->block;
        queue.push(std::move(job));
        if (render_first) staging.release(block);
        CHECK(queue.run_one());
        CHECK(staging.live() == (render_first ? 0 : 1));
        if (!render_first) staging.release(block);
        CHECK(staging.live() == 0);
        const std::unique_ptr<ScanJob> done = queue.take_done();
        REQUIRE(done);
        CHECK(done->texture_scan.min_alpha == 64);
    }
    CHECK_FALSE(queue.run_one());
}

TEST_CASE("scans: jobs are taken back oldest first, and only once run") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    ScanQueue queue(staging, wake, 1u << 20);
    CHECK_FALSE(queue.take_done());
    std::vector<void*> blocks;
    for (uint32_t n = 0; n < 2; ++n) {
        std::unique_ptr<ScanJob> job = texture_job(staging);
        job->created_frame = n;
        blocks.push_back(job->block);
        queue.push(std::move(job));
    }
    CHECK_FALSE(queue.take_done());
    CHECK(queue.run_one());
    std::unique_ptr<ScanJob> first = queue.take_done();
    REQUIRE(first);
    CHECK(first->created_frame == 0);
    CHECK_FALSE(queue.take_done());
    CHECK(queue.run_one());
    std::unique_ptr<ScanJob> second = queue.take_done();
    REQUIRE(second);
    CHECK(second->created_frame == 1);
    for (void* block : blocks) staging.release(block);
    CHECK(staging.live() == 0);
}

TEST_CASE("scans: no job is pushed past the byte limit or the ring") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    {
        ScanQueue queue(staging, wake, 100);
        CHECK(queue.has_room(100));
        CHECK_FALSE(queue.has_room(101));
        std::unique_ptr<ScanJob> job = texture_job(staging);   // 64 bytes
        void* const block = job->block;
        queue.push(std::move(job));
        CHECK(queue.has_room(36));
        CHECK_FALSE(queue.has_room(37));
        CHECK(queue.run_one());
        CHECK(queue.has_room(100));   // scanned bytes no longer wait, taken back or not
        staging.release(block);
    }
    {
        ScanQueue queue(staging, wake, 1u << 30);
        std::vector<void*> blocks;
        for (uint32_t n = 0; n < ScanQueue::kSlots; ++n) {
            REQUIRE(queue.has_room(64));
            std::unique_ptr<ScanJob> job = texture_job(staging);
            blocks.push_back(job->block);
            queue.push(std::move(job));
        }
        CHECK_FALSE(queue.has_room(64));
        CHECK(queue.run_one());
        CHECK(queue.has_room(64));
        for (void* block : blocks) staging.release(block);
    }
    CHECK(staging.live() == 0);   // the queue released those never run
}

TEST_CASE("scans: the byte limit holds past 4 GB of jobs") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    ScanQueue queue(staging, wake, 1u << 31);
    for (int n = 0; n < 4; ++n) {   // the counts of bytes wrap in the third
        CAPTURE(n);
        std::unique_ptr<ScanJob> job = texture_job(staging);
        void* const block = job->block;
        job->bytes = 0x60000000u;   // as the bound sees it
        REQUIRE(queue.has_room(job->bytes));
        queue.push(std::move(job));
        CHECK(queue.has_room(0x20000000u));
        CHECK_FALSE(queue.has_room(0x20000001u));
        CHECK(queue.run_one());
        CHECK(queue.take_done() != nullptr);
        staging.release(block);
    }
    CHECK(staging.live() == 0);
}

TEST_CASE("scans: the end of the queue releases the blocks of jobs never run, and only those") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    {
        ScanQueue queue(staging, wake, 1u << 20);
        for (uint32_t n = 0; n < 3; ++n) {
            std::unique_ptr<ScanJob> job = texture_job(staging);
            void* const block = job->block;
            queue.push(std::move(job));
            staging.release(block);   // the render thread has read it
        }
        CHECK(queue.run_one());   // finished, never taken; the other two queued
    }
    CHECK(staging.live() == 0);
}

namespace {

// A staging whose release waits for the test: a scan thread stays inside its job until let go.
class HeldStaging : public jet2::gxm::Staging {
public:
    void* allocate(uint32_t bytes) override { return heap.allocate(bytes); }
    bool share(void* block) override { return heap.share(block); }
    void release(void* block) override {
        inside.store(true);
        while (hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        heap.release(block);
    }
    HeapStaging heap;
    std::atomic<bool> hold{true}, inside{false};
};

}  // namespace

TEST_CASE("scans: a queue stopped while its thread runs a job ends without running the others") {
    HeldStaging staging;
    jet2::gxm::CvWakeSignal wake;
    {
        ScanQueue queue(staging, wake, 1u << 20);
        std::vector<void*> blocks;
        for (uint32_t n = 0; n < 3; ++n) {
            std::unique_ptr<ScanJob> job = texture_job(staging);
            blocks.push_back(job->block);
            queue.push(std::move(job));
        }
        std::thread thread([&queue] { queue.run(); });
        while (!staging.inside.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        queue.stop();
        staging.hold.store(false);
        thread.join();
        for (void* block : blocks) staging.heap.release(block);   // the render thread's share
        CHECK(staging.heap.live() == 2);                          // the two jobs not run still hold theirs
    }
    CHECK(staging.heap.live() == 0);
}

TEST_CASE("scans: a sleeping thread wakes for a job and ends at stop") {
    HeapStaging staging;
    jet2::gxm::CvWakeSignal wake;
    ScanQueue queue(staging, wake, 1u << 20);
    std::thread thread([&queue] { queue.run(); });
    std::unique_ptr<ScanJob> job = texture_job(staging);
    void* const block = job->block;
    queue.push(std::move(job));
    std::unique_ptr<ScanJob> done;
    while (!(done = queue.take_done())) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(done->texture_scan.min_alpha == 64);
    queue.stop();
    thread.join();
    staging.release(block);
    CHECK(staging.live() == 0);
}

TEST_CASE("the shaders met in a second are one line of the log, and none where there was none") {
    jet2::gxm::ShaderTimes times;
    char line[256] = "";
    CHECK(!times.report(line, sizeof line));
    CHECK(line[0] == 0);
    times.shaders = 2;
    times.source_us = 9000;
    times.find_us = 400;
    times.facts_us = 12300;
    times.rest_us = 100;
    CHECK(times.report(line, sizeof line));
    CHECK(std::strcmp(line, "gxm: shaders met 2 in 21.8 ms: writing the source 9.0, finding it 0.4, facts 12.3, rest 0.1") == 0);
    CHECK(!times.report(line, sizeof line));
}
