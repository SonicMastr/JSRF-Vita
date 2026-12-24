#pragma once
// GPU memory for the Jet2 gxm renderer: the pool budget, a sub-allocating arena with deferred free, and the one
// interface that maps real memory. No libgxm call and no <psp2/...> include here: memory_vita.cpp does the mapping,
// tests use a fake (jet2/port/tests/mem/fake_memory.h).
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace jet2gxm {

// ---- frame serials -------------------------------------------------------------------------------------------------

// Frames are numbered by the device. The GPU writes the number of each finished frame into a notification word, which
// is 32 bits wide (SceGxmNotification::value, Graphics guide 3.7; VitaSDK psp2/gxm.h), so numbers wrap and are
// compared with a signed window.
inline bool serial_reached(uint32_t completed, uint32_t serial) { return uint32_t(completed - serial) < 0x80000000u; }
// True when a is later than b.
inline bool serial_after(uint32_t a, uint32_t b) { return a != b && serial_reached(a, b); }

// ---- memory kinds and blocks ---------------------------------------------------------------------------------------

enum class MemoryKind : uint8_t {
    Cdram,          // SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW: video memory, CPU-uncached, widest GPU bandwidth
    UncachedMain,   // SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE: main memory, CPU-uncached (Graphics guide 3.2)
    Contiguous,     // SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW: physically contiguous, CPU-uncached
    Libgxm,         // allocated and mapped by libgxm itself (the parameter buffer, in CDRAM)
};
enum class MemoryAccess : uint8_t { Read, ReadWrite };   // what the GPU may do (SceGxmMemoryAttribFlags)

// Memblock sizes must be whole pages: 256 KiB of CDRAM, 4 KiB of main memory (Graphics guide 3.2). Contiguous memory
// is handed out in whole MiB: a finding of ours (notes/2026-10-11-m16-gxm-depth-memory.md)
// that the guide does not mention.
constexpr uint32_t granule_of(MemoryKind kind) {
    return kind == MemoryKind::Cdram || kind == MemoryKind::Libgxm ? 256u << 10
           : kind == MemoryKind::Contiguous                        ? 1u << 20
                                                                   : 4u << 10;
}
uint32_t round_to_granule(uint32_t bytes, MemoryKind kind);
const char* memory_kind_name(MemoryKind kind);

struct MemoryBlock {
    uint8_t* base = nullptr;   // GPU address equals CPU address once mapped (Graphics guide 3.2)
    uint32_t bytes = 0;
    int32_t id = -1;           // the device's handle (SceUID on the Vita)
    MemoryKind kind = MemoryKind::UncachedMain;
};

// The only thing that touches the kernel and libgxm.
class MemoryDevice {
public:
    virtual ~MemoryDevice() = default;
    // Allocates `bytes` (a multiple of granule_of(kind)) and maps them for the GPU with `access`. False and `err` when
    // the memory is not there.
    virtual bool map_block(const char* name, MemoryKind kind, MemoryAccess access, uint32_t bytes, MemoryBlock& out,
                           std::string& err) = 0;
    virtual void unmap_block(MemoryBlock& block) = 0;
};

// ---- the budget ----------------------------------------------------------------------------------------------------

// What a process may take, measured on our devkit before the renderer (notes/2026-10-09-m15-memory.md,
// 2026-10-10-m16-gxm-compressed.md): 112 MiB of CDRAM and 26 MiB of contiguous memory.
constexpr uint32_t kCdramBudgetBytes = 117440512u;
constexpr uint32_t kContiguousBudgetBytes = 27262976u;

// The sizes the renderer's pools start with. The reasons are in default_budget().
constexpr uint32_t kParameterBufferBytes = 16u << 20;
constexpr uint32_t kVdmRingBytes = 512u << 10;
constexpr uint32_t kVertexRingBytes = 4u << 20;
constexpr uint32_t kFragmentRingBytes = 4u << 20;
constexpr uint32_t kFragmentUsseRingBytes = 64u << 10;
constexpr uint32_t kPatcherBufferBytes = 1u << 20;
constexpr uint32_t kPatcherVertexUsseBytes = 2u << 20;
constexpr uint32_t kPatcherFragmentUsseBytes = 4u << 20;
constexpr uint32_t kDisplayBufferBytes = 960u * 544u * 4u;
constexpr uint32_t kDisplayBuffers = 3;
constexpr uint32_t kTargetPoolBytes = 24u << 20;
constexpr uint32_t kTargetOverflowSegmentBytes = 8u << 20;
constexpr uint32_t kTargetOverflowSegments = 2;
constexpr uint32_t kTextureArenaBytes = 48u << 20;
constexpr uint32_t kTextureOverflowSegmentBytes = 8u << 20;
constexpr uint32_t kTextureOverflowSegments = 2;
constexpr uint32_t kTextureSegmentsAtStart = 1;
// The kept geometry's first block is in CDRAM, where the GPU reads it faster and slows the CPU less (spike S6,
// docs/superpowers/notes/2026-10-17-m17-gxm-spikes.md, table (a)); 8 MiB is what the CDRAM budget leaves for it. The
// overflow segments stay in uncached main memory, and three of them keep the pool at 32 MiB, which Jet2's device.cpp is
// told (device/keep_policy.h: with more than 24 MiB of kept geometry it throws unused entries away sooner).
constexpr uint32_t kGeometryArenaBytes = 8u << 20;
constexpr uint32_t kGeometryOverflowSegmentBytes = 8u << 20;
constexpr uint32_t kGeometryOverflowSegments = 3;
// Allocating one of these blocks took 107 ms on the devkit (Razor, sceKernelAllocMemBlock of 8 MiB, 2026-12-23), which
// is a stall at a change of scene when it happens in play. Those that play is likely to reach are mapped at the start
// instead; the budget holds them all anyway.
constexpr uint32_t kGeometrySegmentsAtStart = 2;
// libgxm writes the context's four rings on the CPU for every draw and scene, so they are in uncached main memory and
// not in video memory, which the CPU is slow to reach (our GPU checklist, "Placement").
constexpr MemoryKind kRingMemory = MemoryKind::UncachedMain;
// The depth buffer of scenes without one (sink_resources.cpp SpareDepth): 960x544 in DF32 and S8 is 2,611,200 bytes.
constexpr uint32_t kSpareDepthBytes = 960u * 544u * 5u;
constexpr uint32_t kFrameSlotBytes = 6u << 20;
constexpr uint32_t kFrameSlotCount = 3;
constexpr uint32_t kDriverBytesPerTargetSize = 1u << 20;   // one per render target size, rounded to contiguous memory
constexpr uint32_t kTargetSizes = 16;                      // sizes the budget allows for

struct BudgetEntry {
    std::string name;
    MemoryKind kind;
    uint32_t bytes;       // rounded up to the kind's granule
    const char* why;
};
std::vector<BudgetEntry> default_budget();

struct BudgetTotals {
    uint32_t cdram = 0;           // includes libgxm's own blocks
    uint32_t uncached_main = 0;   // the on-demand overflow segments included
    uint32_t contiguous = 0;
};
// Sums the table and refuses one that does not fit the CDRAM or contiguous budget, naming the pool that tips it over.
bool check_budget(const std::vector<BudgetEntry>& budget, BudgetTotals& totals, std::string& err);
// "gxm memory: <pool> <kind> <bytes>", the form our M17 renderer logs.
std::string budget_line(const BudgetEntry& entry);

// ---- free extents --------------------------------------------------------------------------------------------------

// Free extents of a byte range: best fit, merge on free. Best fit (spec M17-D3): small textures fill small holes and
// large holes survive.
class ExtentAllocator {
public:
    explicit ExtentAllocator(uint32_t total_bytes);
    std::optional<uint32_t> allocate(uint32_t bytes);           // the offset, or nullopt
    bool release(uint32_t offset, uint32_t bytes);              // false (nothing changes) when it overlaps free space
    uint32_t total_bytes() const { return total_; }
    uint32_t free_bytes() const { return free_; }
    uint32_t largest_free() const { return by_size_.empty() ? 0 : by_size_.rbegin()->first; }
    size_t extent_count() const { return by_offset_.size(); }

private:
    void insert(uint32_t offset, uint32_t bytes);
    void erase(std::map<uint32_t, uint32_t>::iterator it);
    uint32_t total_;
    uint32_t free_;
    std::map<uint32_t, uint32_t> by_offset_;             // offset -> size
    std::set<std::pair<uint32_t, uint32_t>> by_size_;    // (size, offset)
};

// ---- the arena -----------------------------------------------------------------------------------------------------

struct ArenaSpec {
    const char* name = "";
    MemoryKind primary_kind = MemoryKind::Cdram;
    uint32_t primary_bytes = 0;
    MemoryKind overflow_kind = MemoryKind::UncachedMain;
    uint32_t segment_bytes = 0;          // the size of an overflow segment; a larger request gets its own size
    uint32_t max_overflow_segments = 0;  // 0: the arena never grows
    uint32_t segments_at_start = 0;      // how many of them init maps, as far as there is memory
    uint32_t granule = 64;               // allocation unit and alignment, a power of two
    MemoryAccess access = MemoryAccess::Read;
};

struct Allocation {
    uint8_t* data = nullptr;
    uint32_t offset = 0;      // inside its segment
    uint32_t bytes = 0;       // rounded up to the granule
    uint32_t segment = 0;
    bool valid() const { return data != nullptr; }
};

struct ArenaStats {
    uint32_t live_bytes = 0;       // allocated, parked ones included
    uint32_t peak_bytes = 0;
    uint32_t parked_bytes = 0;     // released, waiting for a frame to finish
    uint32_t overflow_segments = 0;
    uint64_t allocations = 0;
    uint64_t failures = 0;
};

// The arenas of the budget: textures, targets and geometry in CDRAM, each with the budget's overflow segments in
// uncached main memory. Textures and geometry are mapped read-only; targets read-write.
ArenaSpec texture_arena_spec();
ArenaSpec geometry_arena_spec();
ArenaSpec target_arena_spec();

// Sub-allocates one primary block (and, when it is full, overflow segments). Single-threaded. A block the GPU may
// still read is released with the serial of the last frame that may read it, and is reused after retire() sees that
// frame done. It never waits: a failed allocate() with waiting_can_help() true means the caller may wait for the GPU,
// call retire(), and try again.
class GpuArena {
public:
    GpuArena(MemoryDevice& memory, const ArenaSpec& spec);
    ~GpuArena();
    GpuArena(const GpuArena&) = delete;
    GpuArena& operator=(const GpuArena&) = delete;

    bool init(std::string& err);   // maps the primary block and the overflow segments of the start
    // Called before allocate maps a further block: mapping is a libgxm call, so the owner waits here until the
    // render thread, which makes all the others, is idle. A refused block is asked for again only after a release, so
    // that a full arena does not stop the render thread at every allocation.
    void set_before_growth(std::function<void()> call) { before_growth_ = std::move(call); }
    bool allocate(uint32_t bytes, Allocation& out, std::string& err);
    void release_now(const Allocation& allocation);             // the GPU has never seen it
    void release(const Allocation& allocation, uint32_t serial);
    void retire(uint32_t completed_serial);
    bool waiting_can_help() const { return !parked_.empty(); }
    MemoryKind kind_of(const Allocation& allocation) const { return segments_[allocation.segment].block.kind; }
    const ArenaStats& stats() const { return stats_; }
    const char* name() const { return spec_.name; }

private:
    struct Segment {
        MemoryBlock block;
        ExtentAllocator extents;
    };
    struct Parked {
        Allocation allocation;
        uint32_t serial;
    };
    bool add_segment(uint32_t bytes, MemoryKind kind, std::string& err);
    bool take(uint32_t segment, uint32_t bytes, Allocation& out);
    std::function<void()> before_growth_;
    bool growth_refused_ = false;   // there was no memory for a further block, and nothing was released since

    MemoryDevice& memory_;
    ArenaSpec spec_;
    std::vector<Segment> segments_;
    std::vector<Parked> parked_;
    ArenaStats stats_;
};

}  // namespace jet2gxm
