// M17 Task 26: the native GXM renderer's memory budget (spec M17-D3), portable code with no libgxm call. The table here
// is what the Vita core allocates; tests/cmake/vita_gxm/ checks the core against it with the libgxm recording shim.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include <rhi/gxm_renderer.h>   // declared by Task 26, defined by Task 31: this only checks that the header compiles

#include "gxm/m17/budget.h"
#include "gxm/m17/texture_arena.h"

namespace {
namespace m17 = rhi::gxm::m17;

constexpr uint32_t kMiB = 1u << 20;

// A render-target driver size the way the shim computes it: a fixed part plus the tiles, rounded to 4 KiB. The real
// number comes from sceGxmGetRenderTargetMemSize; the budget rounds whatever it gets to 1 MiB.
uint32_t fake_driver_bytes(uint32_t width, uint32_t height, uint32_t scenes) {
    const uint32_t tiles = ((width + 31) / 32) * ((height + 31) / 32);
    return (16384 + tiles * 64 * scenes + 4095) / 4096 * 4096;
}

m17::Budget default_budget(const m17::BudgetOptions& options = {}) {
    m17::Budget budget;
    std::string err;
    REQUIRE_MESSAGE(m17::make_budget(options, fake_driver_bytes, budget, err), err);
    return budget;
}

const m17::Pool& pool(const m17::Budget& budget, const std::string& name) {
    const m17::Pool* found = budget.find(name);
    REQUIRE_MESSAGE(found != nullptr, name);
    return *found;
}
}  // namespace

TEST_CASE("granules: CDRAM rounds to 256 KiB, contiguous memory to 1 MiB, other main memory to 4 KiB") {
    CHECK(m17::round_to_granule(1, m17::PoolMemory::Cdram) == 256u << 10);
    CHECK(m17::round_to_granule(256u << 10, m17::PoolMemory::Cdram) == 256u << 10);
    CHECK(m17::round_to_granule((256u << 10) + 1, m17::PoolMemory::Cdram) == 512u << 10);
    CHECK(m17::round_to_granule(1, m17::PoolMemory::Contiguous) == kMiB);
    CHECK(m17::round_to_granule(kMiB + 1, m17::PoolMemory::Contiguous) == 2 * kMiB);
    CHECK(m17::round_to_granule(0, m17::PoolMemory::Contiguous) == 0);
    CHECK(m17::round_to_granule(1, m17::PoolMemory::UncachedMain) == 4096);
    CHECK(m17::round_to_granule(8u << 20, m17::PoolMemory::UncachedMain) == 8u << 20);
}

TEST_CASE("the default pool table is the spec's M17-D3 table and the spikes note's sizes") {
    const m17::Budget budget = default_budget();
    // Frame slots: three of 2 MiB in uncached contiguous memory (spec M17-D5a item 5: the vertex and index runs are
    // drawn from the frame arenas, so a slot holds uniform blocks and generated indices, a census peak of 0.8 MiB a
    // frame; a larger frame continues into the next slot).
    for (const char* name : {"frame-slot-0", "frame-slot-1", "frame-slot-2"}) {
        CHECK(pool(budget, name).bytes == 2 * kMiB);
        CHECK(pool(budget, name).memory == m17::PoolMemory::Contiguous);
        CHECK(pool(budget, name).mapping == m17::PoolMapping::Read);
    }
    CHECK(pool(budget, "texture-arena").bytes == 24 * kMiB);
    CHECK(pool(budget, "texture-arena").memory == m17::PoolMemory::Cdram);
    CHECK(pool(budget, "texture-arena").mapping == m17::PoolMapping::Read);
    CHECK(pool(budget, "parameter-buffer").bytes == 16 * kMiB);
    CHECK(pool(budget, "parameter-buffer").mapping == m17::PoolMapping::ByLibgxm);
    CHECK(pool(budget, "patcher-buffer").bytes == 1 * kMiB);
    CHECK(pool(budget, "patcher-buffer").mapping == m17::PoolMapping::ReadWrite);
    CHECK(pool(budget, "patcher-vertex-usse").bytes == 2 * kMiB);
    CHECK(pool(budget, "patcher-vertex-usse").mapping == m17::PoolMapping::VertexUsse);
    CHECK(pool(budget, "patcher-fragment-usse").bytes == 4 * kMiB);
    CHECK(pool(budget, "patcher-fragment-usse").mapping == m17::PoolMapping::FragmentUsse);
    // Display buffers: 960x544x4 = 2,088,960 bytes, rounded to 256 KiB (2 MiB), zeroed once, read-write.
    for (const char* name : {"display-buffer-0", "display-buffer-1", "display-buffer-2"}) {
        CHECK(pool(budget, name).requested == 960u * 544u * 4u);
        CHECK(pool(budget, name).bytes == 2 * kMiB);
        CHECK(pool(budget, name).mapping == m17::PoolMapping::ReadWrite);
    }
    // Back buffer: 640x480 colour (1,228,800) and DF32_S8 (640x480x5 = 1,536,000), each rounded to 256 KiB.
    CHECK(pool(budget, "back-buffer-color").requested == 1228800);
    CHECK(pool(budget, "back-buffer-color").bytes == 1310720);
    CHECK(pool(budget, "back-buffer-depth").requested == 1536000);
    CHECK(pool(budget, "back-buffer-depth").bytes == 1572864);
    CHECK(pool(budget, "index-buffer").requested == 65536 * 2);
    CHECK(pool(budget, "index-buffer").mapping == m17::PoolMapping::Read);
    // The rings are mapped READ by the application (SDK context.h); the fragment USSE ring as fragment USSE code.
    CHECK(pool(budget, "vdm-ring").mapping == m17::PoolMapping::Read);
    CHECK(pool(budget, "vertex-ring").mapping == m17::PoolMapping::Read);
    CHECK(pool(budget, "fragment-ring").mapping == m17::PoolMapping::Read);
    CHECK(pool(budget, "fragment-usse-ring").mapping == m17::PoolMapping::FragmentUsse);
    // Ring sizes: the SDK's sensible categories, above the SDK defaults where it says "a few MB".
    CHECK(pool(budget, "vdm-ring").requested >= 128u << 10);
    CHECK(pool(budget, "vertex-ring").requested >= 2 * kMiB);
    CHECK(pool(budget, "fragment-ring").requested >= 2 * kMiB);
    CHECK(pool(budget, "fragment-usse-ring").requested >= 16u << 10);
    // Without --probe-frames there is no probe buffer, and without a bank file no bank pool; without host blocks no
    // frame arena.
    CHECK(budget.find("probe") == nullptr);
    CHECK(budget.find("bank") == nullptr);
    CHECK(budget.find("frame-arena-0") == nullptr);
}

TEST_CASE("the host's frame arenas are pools of uncached main memory, mapped READ, outside the GPU budgets") {
    // Spec M17-D5a item 1: three 8 MiB USER_RW_UNCACHE memblocks the Vita host allocates at boot; the renderer maps
    // each once, READ, and logs it. They are user RAM, not CDRAM or contiguous memory, so neither total counts them,
    // but each is one of the process's memblocks.
    m17::BudgetOptions options;
    options.frame_arena_bytes = {8 * kMiB, 8 * kMiB, 8 * kMiB};
    const m17::Budget budget = default_budget(options);
    const m17::Budget without = default_budget();
    for (const char* name : {"frame-arena-0", "frame-arena-1", "frame-arena-2"}) {
        CHECK(pool(budget, name).memory == m17::PoolMemory::UncachedMain);
        CHECK(pool(budget, name).mapping == m17::PoolMapping::Read);
        CHECK(pool(budget, name).bytes == 8 * kMiB);
        CHECK(pool(budget, name).requested == 8 * kMiB);
    }
    CHECK(budget.cdram_bytes == without.cdram_bytes);
    CHECK(budget.contiguous_bytes == without.contiguous_bytes);
    CHECK(budget.memblocks == without.memblocks + 3);
    std::string err;
    CHECK(m17::check_budget(budget, err));
    bool found = false;
    for (const std::string& line : m17::budget_lines(budget))
        found = found || line == "gxm memory: frame-arena-1 uncached-main read 8388608";
    CHECK(found);
    CHECK(std::string(m17::memory_name(m17::PoolMemory::UncachedMain)) == "uncached-main");
}

TEST_CASE("the texture arena pool is the portable arena's size") {
    CHECK(m17::BudgetOptions{}.texture_arena_bytes == m17::kTextureArenaBytes);
}

TEST_CASE("the probe buffer exists only with --probe-frames, and the bank only with a bank") {
    m17::BudgetOptions options;
    options.probe = true;
    options.bank_bytes = 3 * kMiB + 1;
    const m17::Budget budget = default_budget(options);
    CHECK(pool(budget, "probe").requested == 1228800);
    CHECK(pool(budget, "probe").bytes == 1310720);
    CHECK(pool(budget, "probe").mapping == m17::PoolMapping::ReadWrite);
    CHECK(pool(budget, "bank").requested == 3 * kMiB + 1);
    CHECK(pool(budget, "bank").bytes == 3 * kMiB + (256u << 10));
    CHECK(pool(budget, "bank").mapping == m17::PoolMapping::Read);
}

TEST_CASE("render-target driver memory is one unmapped contiguous block per size, rounded to 1 MiB") {
    const m17::Budget budget = default_budget();
    REQUIRE(budget.sizes.size() == 2);
    CHECK(budget.sizes[0].width == 640);
    CHECK(budget.sizes[0].height == 480);
    CHECK(budget.sizes[1].width == 960);
    CHECK(budget.sizes[1].height == 544);
    for (const m17::TargetSizeBudget& size : budget.sizes) {
        // A named string: GCC's -Wdangling-reference cannot tell that the result does not refer to a temporary argument.
        const std::string name = "render-target-" + std::to_string(size.width) + "x" + std::to_string(size.height);
        const m17::Pool& block = pool(budget, name);
        CHECK(block.memory == m17::PoolMemory::Contiguous);
        CHECK(block.mapping == m17::PoolMapping::Unmapped);
        CHECK(block.requested == size.driver_bytes);
        CHECK(block.bytes == kMiB);   // a driver size under 1 MiB still takes a whole contiguous granule
    }
    // A driver size over 1 MiB rounds up to the next MiB.
    m17::BudgetOptions options;
    m17::Budget big;
    std::string err;
    REQUIRE(m17::make_budget(options, [](uint32_t, uint32_t, uint32_t) { return kMiB + 4096; }, big, err));
    CHECK(pool(big, "render-target-640x480").bytes == 2 * kMiB);
}

TEST_CASE("scenesPerFrame is per size: the census maximum plus one, capped at 8") {
    CHECK(m17::scenes_per_frame_for(0) == 2);
    CHECK(m17::scenes_per_frame_for(1) == 2);   // spikes note: one 640x480 scene a frame -> 2
    CHECK(m17::scenes_per_frame_for(3) == 4);
    CHECK(m17::scenes_per_frame_for(7) == 8);
    CHECK(m17::scenes_per_frame_for(8) == 8);
    CHECK(m17::scenes_per_frame_for(1000) == 8);

    m17::BudgetOptions options;
    options.extra_sizes.push_back({512, 512, 3});
    options.extra_sizes.push_back({256, 256, 50});
    const m17::Budget budget = default_budget(options);
    REQUIRE(budget.sizes.size() == 4);
    CHECK(budget.sizes[0].scenes_per_frame == 2);
    CHECK(budget.sizes[1].scenes_per_frame == 2);
    CHECK(budget.sizes[2].scenes_per_frame == 4);
    CHECK(budget.sizes[3].scenes_per_frame == 8);
}

TEST_CASE("the budget refuses a bad size list") {
    m17::Budget budget;
    std::string err;
    m17::BudgetOptions options;
    options.extra_sizes.push_back({640, 480, 1});   // already present
    CHECK_FALSE(m17::make_budget(options, fake_driver_bytes, budget, err));
    CHECK(err.find("640x480") != std::string::npos);

    options = {};
    options.extra_sizes.push_back({0, 480, 1});
    CHECK_FALSE(m17::make_budget(options, fake_driver_bytes, budget, err));
    CHECK(err.find("0x480") != std::string::npos);

    options = {};
    options.extra_sizes.push_back({4097, 480, 1});
    CHECK_FALSE(m17::make_budget(options, fake_driver_bytes, budget, err));

    options = {};
    CHECK_FALSE(m17::make_budget(options, [](uint32_t, uint32_t, uint32_t) { return 0u; }, budget, err));
    CHECK(err.find("sceGxmGetRenderTargetMemSize") != std::string::npos);

    // More size objects than the SDK allows (48 render targets).
    options = {};
    for (uint32_t i = 0; i < 60; ++i) options.extra_sizes.push_back({64 + i, 64, 1});
    CHECK_FALSE(m17::make_budget(options, fake_driver_bytes, budget, err));
    CHECK(err.find("48") != std::string::npos);
}

TEST_CASE("the default budget fits: 8 of 26 MiB of contiguous memory, CDRAM with room") {
    const m17::Budget budget = default_budget();
    // 3 frame slots of 2 MiB, plus one 1 MiB driver block for each of the two sizes: eighteen more sizes fit.
    CHECK(budget.contiguous_bytes == 8 * kMiB);
    CHECK(budget.contiguous_bytes <= m17::kContiguousBudgetBytes);
    CHECK(budget.cdram_bytes <= m17::kCdramBudgetBytes);
    CHECK(budget.cdram_bytes > 24 * kMiB);
    CHECK(budget.memblocks > 10);
    std::string err;
    CHECK(m17::check_budget(budget, err));
    CHECK(err.empty());
}

TEST_CASE("eighteen more target sizes fit the contiguous budget, a nineteenth does not, with a clear error") {
    m17::BudgetOptions options;
    options.extra_sizes.push_back({512, 512, 1});   // the character select's target (M8 survey)
    for (uint32_t i = 1; i < 18; ++i) options.extra_sizes.push_back({64 * i, 64, 1});
    std::string err;
    CHECK(m17::check_budget(default_budget(options), err));
    CHECK(default_budget(options).contiguous_bytes == 26 * kMiB);
    options.extra_sizes.push_back({32, 32, 1});
    const m17::Budget budget = default_budget(options);
    CHECK(budget.contiguous_bytes == 27 * kMiB);
    CHECK_FALSE(m17::check_budget(budget, err));
    CHECK(err.find("contiguous") != std::string::npos);
    CHECK(err.find(std::to_string(27 * kMiB)) != std::string::npos);
    CHECK(err.find(std::to_string(m17::kContiguousBudgetBytes)) != std::string::npos);
    CHECK(err.find("render-target-32x32") != std::string::npos);   // the pool that does not fit
}

TEST_CASE("CDRAM over 112 MiB is refused and names the biggest pool") {
    m17::BudgetOptions options;
    options.texture_arena_bytes = 100 * kMiB;
    const m17::Budget budget = default_budget(options);
    std::string err;
    CHECK_FALSE(m17::check_budget(budget, err));
    CHECK(err.find("CDRAM") != std::string::npos);
    CHECK(err.find(std::to_string(budget.cdram_bytes)) != std::string::npos);
    CHECK(err.find(std::to_string(m17::kCdramBudgetBytes)) != std::string::npos);
    CHECK(err.find("texture-arena") != std::string::npos);
}

TEST_CASE("more than 2,048 memblocks is refused") {
    m17::Budget budget = default_budget();
    budget.memblocks = m17::kMaxMemblocks + 1;
    std::string err;
    CHECK_FALSE(m17::check_budget(budget, err));
    CHECK(err.find("2048") != std::string::npos);
}

TEST_CASE("the boot log lines are 'gxm memory: <pool> <kind> <mapping> <bytes>'") {
    const m17::Budget budget = default_budget();
    const std::vector<std::string> lines = m17::budget_lines(budget);
    REQUIRE(lines.size() == budget.pools.size());
    CHECK(lines.front() == "gxm memory: parameter-buffer cdram libgxm 16777216");
    bool found_slot = false, found_target = false, found_ring_usse = false;
    for (const std::string& line : lines) {
        if (line == "gxm memory: frame-slot-0 contiguous read 2097152") found_slot = true;
        if (line == "gxm memory: render-target-640x480 contiguous unmapped 1048576") found_target = true;
        if (line == "gxm memory: fragment-usse-ring cdram fragment-usse 262144") found_ring_usse = true;
        CHECK(line.rfind("gxm memory: ", 0) == 0);
    }
    CHECK(found_slot);
    CHECK(found_target);
    CHECK(found_ring_usse);
    CHECK(m17::free_memory_line(1234, 5678, 91011) == "gxm memory: free user 1234, cdram 5678, contiguous 91011");
}
