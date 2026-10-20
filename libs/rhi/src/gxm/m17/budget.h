#pragma once
// M17 native GXM renderer: the memory budget (spec M17-D3; plan Task 26). Portable code with no libgxm call: the pool
// table the Vita core (vita/device_vita.cpp) allocates from, the check against the Vita's two GPU memory budgets, and
// the boot log lines. tests/rhi/test_gxm_budget.cpp pins every figure.
//
// The renderer's own GPU memory comes from CDRAM or from physically contiguous main memory (USER_MAIN_PHYCONT_NC_RW),
// never from the user RAM the guest block and the heap leave (M17-D3). The one exception is the frame arenas (M17-D5a):
// uncached user memory (USER_RW_UNCACHE) the Vita host allocates for the recordings and the renderer only maps, listed
// here so that they are logged and counted as memblocks; they are user RAM, outside both GPU budgets. Memblocks come in
// granules: CDRAM 256 KiB, contiguous 1 MiB (SDK sysmem; the contiguous granule is M16's depth-memory finding,
// notes/2026-10-11-m16-gxm-depth-memory.md), other main memory 4 KiB.
//
// Sizes marked "census" are the spikes note's (notes/2026-10-17-m17-gxm-spikes.md, "Census, full model"); the rest are
// provisional until the devkit run of gate D15 measures them, as the spec says.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rhi::gxm::m17 {

constexpr uint32_t kCdramGranule = 256u << 10;
constexpr uint32_t kContiguousGranule = 1u << 20;
constexpr uint32_t kMainGranule = 4u << 10;
// What a process may take: 112 MiB of CDRAM and 26 MiB of contiguous memory (117,440,512 and 27,262,976 bytes free
// before the renderer, spikes note "Console Size baseline").
constexpr uint32_t kCdramBudgetBytes = 112u << 20;
constexpr uint32_t kContiguousBudgetBytes = 26u << 20;
constexpr uint32_t kMaxMemblocks = 2048;           // spec M17-D3: at most 2,048 memblocks
constexpr uint32_t kMaxRenderTargetObjects = 48;   // spec M17-D3: the SDK's render-target limit
constexpr uint32_t kMaxScenesPerFrame = 8;         // SCE_GXM_MAX_SCENES_PER_RENDERTARGET
constexpr uint32_t kMaxTargetSide = 4096;

// UncachedMain: uncached user memory (USER_RW_UNCACHE), the frame arenas of spec M17-D5a.
enum class PoolMemory : uint8_t { Cdram, Contiguous, UncachedMain };

// How a pool is made visible to the GPU. ByLibgxm is the parameter buffer, which libgxm allocates and maps itself;
// Unmapped is render-target driver memory, which libgxm refuses when it is mapped.
enum class PoolMapping : uint8_t { Read, ReadWrite, VertexUsse, FragmentUsse, ByLibgxm, Unmapped };

const char* memory_name(PoolMemory memory);     // "cdram", "contiguous", "uncached-main"
const char* mapping_name(PoolMapping mapping);  // "read", "read-write", "vertex-usse", "fragment-usse", "libgxm", "unmapped"

// `bytes` rounded up to the memblock granule of `memory`. Zero stays zero.
uint32_t round_to_granule(uint32_t bytes, PoolMemory memory);

// One allocation. `requested` is what the renderer uses, `bytes` the memblock's size (a granule multiple), which is
// what the budget counts and the boot line reports.
struct Pool {
    std::string name;
    PoolMemory memory = PoolMemory::Cdram;
    PoolMapping mapping = PoolMapping::Read;
    uint32_t requested = 0;
    uint32_t bytes = 0;
};

// A render-target size beyond the two that always exist (the 640x480 back buffer and the 960x544 present), with the
// most scenes the census saw begin on it in one frame.
struct SizeCensus {
    uint32_t width = 0, height = 0;
    uint32_t scenes = 1;
};

struct BudgetOptions {
    // libgxm's own allocation: SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE (SDK init.h), "size it generously" (guide 3.1).
    uint32_t parameter_buffer_bytes = 16u << 20;
    // Context rings. SDK defaults are 128 KiB, 2 MiB, 512 KiB and 16 KiB; the SDK's budget notes say "a few hundred KB",
    // "a few MB", "a few MB" and "tens of KB". The heavy scene is one scene of about 605 draws (spikes note), so the
    // per-frame ring use is small beside these sizes: VDM and vertex rings need roughly one frame, the fragment ring
    // more than one (guide 11.4). They are sized with a wide margin and reported by libgxm's high-water-mark warning
    // when too small; the devkit run of gate D15 measures them.
    uint32_t vdm_ring_bytes = 512u << 10;
    uint32_t vertex_ring_bytes = 4u << 20;
    uint32_t fragment_ring_bytes = 4u << 20;
    uint32_t fragment_usse_ring_bytes = 64u << 10;
    // Shader patcher pools (provisional, M17-D3; read back with sceGxmShaderPatcherGet*MemAllocated).
    uint32_t patcher_buffer_bytes = 1u << 20;
    uint32_t patcher_vertex_usse_bytes = 2u << 20;
    uint32_t patcher_fragment_usse_bytes = 4u << 20;
    // Census: 19,886,080 bytes of swizzled textures x 1.25 (TextureArena's kTextureArenaBytes, checked by a test).
    uint32_t texture_arena_bytes = 24u << 20;
    // Colour and depth surfaces of RHI targets and the scratch depth per size (M8-D3, M17-D4a). No census route
    // creates one; 8 MiB holds three 512x512 colour + DF32_S8 pairs (the character select's), provisional.
    uint32_t target_pool_bytes = 8u << 20;
    // Three slots of 2 MiB (M17-D3, D5, amended by M17-D5a item 5). The vertex and index runs are drawn from the frame
    // arenas, so a slot holds a frame's uniform blocks and generated line indices (the census peak of everything but
    // the runs is 0.8 MiB a frame; S6's game run peaked at 672,576 bytes) and the runs of a frame that outgrew its
    // arena; a larger frame continues into the next slot. 2 MiB slots leave 18 MiB of contiguous memory for
    // render-target driver blocks (1 MiB each, S1). Each slot ends in the 16-byte overfetch guard, inside its size.
    uint32_t frame_slot_bytes = 2u << 20;
    uint32_t bank_bytes = 0;   // the shader bank file's size; 0 = no bank pool
    // Spec M18-D4.13: the resident mirror's CDRAM pool (resident_mirror.h); 0 = none.
    uint32_t resident_mirror_bytes = 0;
    bool probe = false;        // --probe-frames: the probe buffer exists
    std::vector<SizeCensus> extra_sizes;   // beyond 640x480 and 960x544
    // The host's frame arenas (spec M17-D5a), one entry per memblock: its whole size, arena and guard. Pools
    // "frame-arena-<i>", uncached main memory mapped READ, after every other pool.
    std::vector<uint32_t> frame_arena_bytes;
};

// A render-target size with its object parameters (spec M17-D3: one SceGxmRenderTarget per size).
struct TargetSizeBudget {
    uint32_t width = 0, height = 0;
    uint32_t scenes_per_frame = 0;
    uint32_t driver_bytes = 0;   // sceGxmGetRenderTargetMemSize; the pool "render-target-<w>x<h>" holds it, rounded to 1 MiB
};

struct Budget {
    std::vector<Pool> pools;
    std::vector<TargetSizeBudget> sizes;   // 640x480, 960x544, then the extra sizes in order
    uint32_t cdram_bytes = 0;              // the sum of the CDRAM pools' bytes (the parameter buffer included)
    uint32_t contiguous_bytes = 0;         // the frame arenas are in neither total: they are user RAM
    uint32_t memblocks = 0;                // memblocks of the process (libgxm's parameter buffer is not one; the host's
                                           // frame arenas are)

    const Pool* find(const std::string& name) const;
};

// The scenes a render-target object is created for: the census maximum on that size plus one for headroom, at least 2
// and at most 8 (spec M17-D3; the SDK bounds the scenes queued against the object).
uint32_t scenes_per_frame_for(uint32_t census_scenes);

// sceGxmGetRenderTargetMemSize for a size; 0 when the query failed.
using DriverSizeFn = std::function<uint32_t(uint32_t width, uint32_t height, uint32_t scenes_per_frame)>;

// Builds the table. Fails (naming the size) for a duplicate, empty or oversized target size, more than 48 sizes, or a
// driver size query that failed.
bool make_budget(const BudgetOptions& options, const DriverSizeFn& driver_size, Budget& out, std::string& err);

// Enforces the two GPU memory budgets and the memblock limit, naming the largest pool of the pool kind that is over
// (for contiguous memory the render-target block that does not fit comes last, so it is the one named).
bool check_budget(const Budget& budget, std::string& err);

// "gxm memory: <pool> <kind> <mapping> <bytes>" for one pool, and for every pool in allocation order.
std::string budget_line(const Pool& pool);
std::vector<std::string> budget_lines(const Budget& budget);
// "gxm memory: free user <n>, cdram <n>, contiguous <n>" (spec M17-D3), logged after the budget is held.
std::string free_memory_line(int64_t user, int64_t cdram, int64_t contiguous);

}  // namespace rhi::gxm::m17
