#include "gxm/m17/budget.h"

#include <algorithm>
#include <cstdio>

#include "gxm/m17/pass_plan.h"
#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17 {

namespace {

// The geometry of the surfaces every renderer has (spec M17-D3, D4a, D13): kBackBufferWidth/Height (pass_plan.h) and
// kDisplayTargetWidth/Height (present_plan.h), each defined once.
constexpr uint32_t kBackColorBytes = kBackBufferWidth * kBackBufferHeight * 4;        // A8B8G8R8: 1,228,800
constexpr uint32_t kBackDepthBytes = kBackBufferWidth * kBackBufferHeight * 5;        // DF32_S8, 4-byte depth + 1-byte stencil: 1,536,000
constexpr uint32_t kDisplayBufferBytes = kDisplayTargetWidth * kDisplayTargetHeight * 4;   // pitch 960: 2,088,960
constexpr uint32_t kDisplayBufferCount = 3;
constexpr uint32_t kFrameSlotCount = 3;
constexpr uint32_t kSequentialIndexBytes = 65536 * sizeof(uint16_t);      // spec M17-D5: 128 KiB (entries 0..63,999 are filled)
constexpr uint32_t kProbeBytes = kBackColorBytes;                         // spec M17-D3: 1,228,800

std::string size_name(uint32_t width, uint32_t height) {
    return std::to_string(width) + "x" + std::to_string(height);
}

void add(Budget& budget, std::string name, PoolMemory memory, PoolMapping mapping, uint32_t requested) {
    Pool pool;
    pool.name = std::move(name);
    pool.memory = memory;
    pool.mapping = mapping;
    pool.requested = requested;
    pool.bytes = round_to_granule(requested, memory);
    budget.pools.push_back(std::move(pool));
}

}  // namespace

const char* memory_name(PoolMemory memory) {
    switch (memory) {
        case PoolMemory::Cdram: return "cdram";
        case PoolMemory::Contiguous: return "contiguous";
        case PoolMemory::UncachedMain: return "uncached-main";
    }
    return "unknown";
}

const char* mapping_name(PoolMapping mapping) {
    switch (mapping) {
        case PoolMapping::Read: return "read";
        case PoolMapping::ReadWrite: return "read-write";
        case PoolMapping::VertexUsse: return "vertex-usse";
        case PoolMapping::FragmentUsse: return "fragment-usse";
        case PoolMapping::ByLibgxm: return "libgxm";
        case PoolMapping::Unmapped: return "unmapped";
    }
    return "unknown";
}

uint32_t round_to_granule(uint32_t bytes, PoolMemory memory) {
    const uint32_t granule = memory == PoolMemory::Cdram        ? kCdramGranule
                             : memory == PoolMemory::Contiguous ? kContiguousGranule
                                                                : kMainGranule;
    return (bytes + granule - 1) / granule * granule;
}

const Pool* Budget::find(const std::string& name) const {
    for (const Pool& pool : pools)
        if (pool.name == name) return &pool;
    return nullptr;
}

uint32_t scenes_per_frame_for(uint32_t census_scenes) {
    return std::min(std::max(census_scenes, 1u) + 1, kMaxScenesPerFrame);
}

bool make_budget(const BudgetOptions& options, const DriverSizeFn& driver_size, Budget& out, std::string& err) {
    Budget budget;

    // The sizes first: the two that always exist, then the census's. One census scene each (the 640x480 back buffer's
    // single scene, the present) is the spikes note's figure for both.
    std::vector<SizeCensus> sizes = {{kBackBufferWidth, kBackBufferHeight, 1}, {kDisplayTargetWidth, kDisplayTargetHeight, 1}};
    sizes.insert(sizes.end(), options.extra_sizes.begin(), options.extra_sizes.end());
    if (sizes.size() > kMaxRenderTargetObjects) {
        err = "gxm memory: " + std::to_string(sizes.size()) + " render target sizes, the SDK allows " +
              std::to_string(kMaxRenderTargetObjects);
        return false;
    }
    for (size_t i = 0; i < sizes.size(); ++i) {
        const SizeCensus& size = sizes[i];
        if (size.width == 0 || size.height == 0 || size.width > kMaxTargetSide || size.height > kMaxTargetSide) {
            err = "gxm memory: invalid render target size " + size_name(size.width, size.height);
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (sizes[j].width == size.width && sizes[j].height == size.height) {
                err = "gxm memory: render target size " + size_name(size.width, size.height) + " listed twice";
                return false;
            }
        }
        TargetSizeBudget entry;
        entry.width = size.width;
        entry.height = size.height;
        entry.scenes_per_frame = scenes_per_frame_for(size.scenes);
        entry.driver_bytes = driver_size(entry.width, entry.height, entry.scenes_per_frame);
        if (entry.driver_bytes == 0) {
            err = "gxm memory: sceGxmGetRenderTargetMemSize failed for " + size_name(size.width, size.height);
            return false;
        }
        budget.sizes.push_back(entry);
    }

    // CDRAM pools, then contiguous ones, in the order the device allocates them. libgxm allocates the parameter buffer
    // inside sceGxmInitialize; it comes first because it is the first thing in CDRAM.
    add(budget, "parameter-buffer", PoolMemory::Cdram, PoolMapping::ByLibgxm, options.parameter_buffer_bytes);
    add(budget, "vdm-ring", PoolMemory::Cdram, PoolMapping::Read, options.vdm_ring_bytes);
    add(budget, "vertex-ring", PoolMemory::Cdram, PoolMapping::Read, options.vertex_ring_bytes);
    add(budget, "fragment-ring", PoolMemory::Cdram, PoolMapping::Read, options.fragment_ring_bytes);
    add(budget, "fragment-usse-ring", PoolMemory::Cdram, PoolMapping::FragmentUsse, options.fragment_usse_ring_bytes);
    add(budget, "patcher-buffer", PoolMemory::Cdram, PoolMapping::ReadWrite, options.patcher_buffer_bytes);
    add(budget, "patcher-vertex-usse", PoolMemory::Cdram, PoolMapping::VertexUsse, options.patcher_vertex_usse_bytes);
    add(budget, "patcher-fragment-usse", PoolMemory::Cdram, PoolMapping::FragmentUsse,
        options.patcher_fragment_usse_bytes);
    add(budget, "back-buffer-color", PoolMemory::Cdram, PoolMapping::ReadWrite, kBackColorBytes);
    add(budget, "back-buffer-depth", PoolMemory::Cdram, PoolMapping::ReadWrite, kBackDepthBytes);
    for (uint32_t i = 0; i < kDisplayBufferCount; ++i)
        add(budget, "display-buffer-" + std::to_string(i), PoolMemory::Cdram, PoolMapping::ReadWrite, kDisplayBufferBytes);
    add(budget, "index-buffer", PoolMemory::Cdram, PoolMapping::Read, kSequentialIndexBytes);
    add(budget, "texture-arena", PoolMemory::Cdram, PoolMapping::Read, options.texture_arena_bytes);
    if (options.target_pool_bytes != 0)
        add(budget, "target-pool", PoolMemory::Cdram, PoolMapping::ReadWrite, options.target_pool_bytes);
    if (options.bank_bytes != 0) add(budget, "bank", PoolMemory::Cdram, PoolMapping::Read, options.bank_bytes);
    if (options.resident_mirror_bytes != 0)
        add(budget, "resident-mirror", PoolMemory::Cdram, PoolMapping::Read, options.resident_mirror_bytes);
    if (options.probe) add(budget, "probe", PoolMemory::Cdram, PoolMapping::ReadWrite, kProbeBytes);
    for (uint32_t i = 0; i < kFrameSlotCount; ++i)
        add(budget, "frame-slot-" + std::to_string(i), PoolMemory::Contiguous, PoolMapping::Read, options.frame_slot_bytes);
    for (const TargetSizeBudget& size : budget.sizes)
        add(budget, "render-target-" + size_name(size.width, size.height), PoolMemory::Contiguous, PoolMapping::Unmapped,
            size.driver_bytes);
    // The host's frame arenas (spec M17-D5a): mapped by the device, last, after everything it allocates.
    for (size_t i = 0; i < options.frame_arena_bytes.size(); ++i)
        add(budget, "frame-arena-" + std::to_string(i), PoolMemory::UncachedMain, PoolMapping::Read,
            options.frame_arena_bytes[i]);

    for (const Pool& pool : budget.pools) {
        if (pool.memory == PoolMemory::Cdram) budget.cdram_bytes += pool.bytes;
        if (pool.memory == PoolMemory::Contiguous) budget.contiguous_bytes += pool.bytes;
        if (pool.mapping != PoolMapping::ByLibgxm) ++budget.memblocks;
    }
    out = std::move(budget);
    return true;
}

bool check_budget(const Budget& budget, std::string& err) {
    const struct {
        PoolMemory memory;
        uint32_t used, limit;
        const char* label;
    } kinds[] = {{PoolMemory::Cdram, budget.cdram_bytes, kCdramBudgetBytes, "CDRAM"},
                 {PoolMemory::Contiguous, budget.contiguous_bytes, kContiguousBudgetBytes, "contiguous"}};
    for (const auto& kind : kinds) {
        if (kind.used <= kind.limit) continue;
        // The pool whose bytes carry the running total over the limit, in allocation order.
        uint64_t running = 0;
        std::string culprit;
        for (const Pool& pool : budget.pools) {
            if (pool.memory != kind.memory) continue;
            running += pool.bytes;
            if (running > kind.limit) {
                culprit = pool.name + " (" + std::to_string(pool.bytes) + " bytes)";
                break;
            }
        }
        err = std::string("gxm memory: ") + kind.label + " pools need " + std::to_string(kind.used) +
              " bytes, the budget is " + std::to_string(kind.limit) + "; " + culprit + " does not fit";
        return false;
    }
    if (budget.memblocks > kMaxMemblocks) {
        err = "gxm memory: " + std::to_string(budget.memblocks) + " memblocks, the limit is " + std::to_string(kMaxMemblocks);
        return false;
    }
    return true;
}

std::string budget_line(const Pool& pool) {
    return "gxm memory: " + pool.name + " " + memory_name(pool.memory) + " " + mapping_name(pool.mapping) + " " +
           std::to_string(pool.bytes);
}

std::vector<std::string> budget_lines(const Budget& budget) {
    std::vector<std::string> lines;
    for (const Pool& pool : budget.pools) lines.push_back(budget_line(pool));
    return lines;
}

std::string free_memory_line(int64_t user, int64_t cdram, int64_t contiguous) {
    return "gxm memory: free user " + std::to_string(user) + ", cdram " + std::to_string(cdram) + ", contiguous " +
           std::to_string(contiguous);
}

}  // namespace rhi::gxm::m17
