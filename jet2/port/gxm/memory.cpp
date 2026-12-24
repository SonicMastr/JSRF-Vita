#include "memory.h"

#include <algorithm>
#include <cstdio>

namespace jet2gxm {

uint32_t round_to_granule(uint32_t bytes, MemoryKind kind) {
    const uint32_t granule = granule_of(kind);
    return (bytes + granule - 1) / granule * granule;
}

const char* memory_kind_name(MemoryKind kind) {
    switch (kind) {
        case MemoryKind::Cdram: return "cdram";
        case MemoryKind::UncachedMain: return "uncached-main";
        case MemoryKind::Contiguous: return "contiguous";
        case MemoryKind::Libgxm: return "libgxm";
    }
    return "unknown";
}

// ---- the budget ----------------------------------------------------------------------------------------------------

std::vector<BudgetEntry> default_budget() {
    std::vector<BudgetEntry> budget;
    auto add = [&](const char* name, MemoryKind kind, uint32_t bytes, const char* why) {
        budget.push_back({name, kind, round_to_granule(bytes, kind), why});
    };
    // CDRAM. The GPU prefers it for textures and surfaces (Graphics guide 2.5); 112 MiB is what we can take.
    add("parameter-buffer", MemoryKind::Libgxm, kParameterBufferBytes,
        "libgxm's own, in CDRAM (M17 budget.cpp): SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE");
    add("vdm-ring", kRingMemory, kVdmRingBytes, "context ring, M17's validated size");
    add("vertex-ring", kRingMemory, kVertexRingBytes, "context ring, M17's validated size");
    add("fragment-ring", kRingMemory, kFragmentRingBytes, "context ring, M17's validated size");
    add("fragment-usse-ring", kRingMemory, kFragmentUsseRingBytes, "context ring, M17's validated size");
    add("patcher-buffer", MemoryKind::Cdram, kPatcherBufferBytes, "shader patcher, M17's size");
    add("patcher-vertex-usse", MemoryKind::Cdram, kPatcherVertexUsseBytes, "shader patcher, M17's size");
    add("patcher-fragment-usse", MemoryKind::Cdram, kPatcherFragmentUsseBytes, "shader patcher, M17's size");
    for (uint32_t i = 0; i < kDisplayBuffers; ++i)
        add(("display-buffer-" + std::to_string(i)).c_str(), MemoryKind::Cdram, kDisplayBufferBytes, "960x544 A8B8G8R8");
    add("targets", MemoryKind::Cdram, kTargetPoolBytes, "colour and DF32_S8 depth surfaces of the game's targets");
    add("textures", MemoryKind::Cdram, kTextureArenaBytes,
        "what the other CDRAM pools leave (the design asked 64 MiB; M17 used 24)");
    add("geometry", MemoryKind::Cdram, kGeometryArenaBytes, "kept vertex and index buffers (CreateGeometry)");
    add("spare-depth", MemoryKind::Cdram, kSpareDepthBytes, "the depth buffer of scenes without one (SpareDepth)");

    // Uncached main memory. Vertex and uniform data is written by the CPU every frame (guide 2.5: not in CDRAM, not
    // cached memory). The segments beyond the first are allocated only when needed.
    for (uint32_t i = 0; i < kFrameSlotCount; ++i)
        add(("frame-slot-" + std::to_string(i)).c_str(), MemoryKind::UncachedMain, kFrameSlotBytes,
            "dynamic vertices, indices and uniform blocks of one frame (FrameSlots: one block of all three)");
    for (uint32_t i = 0; i < kGeometryOverflowSegments; ++i)
        add(("geometry-overflow-" + std::to_string(i)).c_str(), MemoryKind::UncachedMain, kGeometryOverflowSegmentBytes,
            "allocated only when the geometry block is full");
    for (uint32_t i = 0; i < kTargetOverflowSegments; ++i)
        add(("targets-overflow-" + std::to_string(i)).c_str(), MemoryKind::UncachedMain, kTargetOverflowSegmentBytes,
            "allocated only when the CDRAM target block is full (the graffiti editor's 1024x1024 pictures)");
    for (uint32_t i = 0; i < kTextureOverflowSegments; ++i)
        add(("textures-overflow-" + std::to_string(i)).c_str(), MemoryKind::UncachedMain, kTextureOverflowSegmentBytes,
            "allocated only when the CDRAM texture block is full");

    // Contiguous memory: libgxm's per-render-target driver memory (guide 3.4; M17 allocates one block per size).
    for (uint32_t i = 0; i < kTargetSizes; ++i)
        add(("render-target-driver-" + std::to_string(i)).c_str(), MemoryKind::Contiguous, kDriverBytesPerTargetSize,
            "one SceGxmRenderTarget per size; unmapped");
    return budget;
}

bool check_budget(const std::vector<BudgetEntry>& budget, BudgetTotals& totals, std::string& err) {
    totals = BudgetTotals{};
    for (const BudgetEntry& entry : budget) {
        uint32_t* total = &totals.uncached_main;
        uint32_t limit = 0xFFFFFFFFu;
        const char* what = "main memory";
        if (entry.kind == MemoryKind::Cdram || entry.kind == MemoryKind::Libgxm) {
            total = &totals.cdram;
            limit = kCdramBudgetBytes;
            what = "CDRAM";
        } else if (entry.kind == MemoryKind::Contiguous) {
            total = &totals.contiguous;
            limit = kContiguousBudgetBytes;
            what = "contiguous memory";
        }
        if (uint64_t(*total) + entry.bytes > limit) {
            err = std::string("gxm memory: ") + what + " is over budget: " + entry.name + " (" +
                  std::to_string(entry.bytes) + " bytes) does not fit " + std::to_string(limit) + " bytes";
            return false;
        }
        *total += entry.bytes;
    }
    return true;
}

std::string budget_line(const BudgetEntry& entry) {
    return "gxm memory: " + entry.name + " " + memory_kind_name(entry.kind) + " " + std::to_string(entry.bytes);
}

namespace {
ArenaSpec arena_spec(const char* name, MemoryKind kind, uint32_t bytes, uint32_t segment, uint32_t segments,
                     MemoryAccess access, uint32_t granule) {
    ArenaSpec spec;
    spec.name = name;
    spec.primary_kind = kind;
    spec.primary_bytes = bytes;
    spec.overflow_kind = MemoryKind::UncachedMain;
    spec.segment_bytes = segment;
    spec.max_overflow_segments = segments;
    spec.access = access;
    spec.granule = granule;
    return spec;
}
}  // namespace

ArenaSpec texture_arena_spec() {
    ArenaSpec spec = arena_spec("gxm-textures", MemoryKind::Cdram, kTextureArenaBytes, kTextureOverflowSegmentBytes,
                                kTextureOverflowSegments, MemoryAccess::Read, 64);
    spec.segments_at_start = kTextureSegmentsAtStart;
    return spec;
}
ArenaSpec geometry_arena_spec() {
    ArenaSpec spec = arena_spec("gxm-geometry", MemoryKind::Cdram, kGeometryArenaBytes, kGeometryOverflowSegmentBytes,
                                kGeometryOverflowSegments, MemoryAccess::Read, 64);
    spec.segments_at_start = kGeometrySegmentsAtStart;
    return spec;
}
ArenaSpec target_arena_spec() {
    return arena_spec("gxm-targets", MemoryKind::Cdram, kTargetPoolBytes, kTargetOverflowSegmentBytes,
                      kTargetOverflowSegments, MemoryAccess::ReadWrite, 256);
}

// ---- ExtentAllocator -----------------------------------------------------------------------------------------------

ExtentAllocator::ExtentAllocator(uint32_t total_bytes) : total_(total_bytes), free_(total_bytes) {
    if (total_bytes != 0) insert(0, total_bytes);
}

void ExtentAllocator::insert(uint32_t offset, uint32_t bytes) {
    by_offset_.emplace(offset, bytes);
    by_size_.emplace(bytes, offset);
}

void ExtentAllocator::erase(std::map<uint32_t, uint32_t>::iterator it) {
    by_size_.erase({it->second, it->first});
    by_offset_.erase(it);
}

std::optional<uint32_t> ExtentAllocator::allocate(uint32_t bytes) {
    if (bytes == 0) return std::nullopt;
    // The smallest extent that holds `bytes`; (size, offset) ordering makes the lowest offset win among equals.
    const auto fit = by_size_.lower_bound({bytes, 0});
    if (fit == by_size_.end()) return std::nullopt;
    const uint32_t size = fit->first, offset = fit->second;
    erase(by_offset_.find(offset));
    if (size > bytes) insert(offset + bytes, size - bytes);
    free_ -= bytes;
    return offset;
}

bool ExtentAllocator::release(uint32_t offset, uint32_t bytes) {
    if (bytes == 0 || uint64_t(offset) + bytes > total_) return false;
    auto next = by_offset_.lower_bound(offset);
    if (next != by_offset_.end() && uint64_t(offset) + bytes > next->first) return false;   // overlaps free space
    auto previous = next == by_offset_.begin() ? by_offset_.end() : std::prev(next);
    if (previous != by_offset_.end() && uint64_t(previous->first) + previous->second > offset) return false;

    uint32_t start = offset, size = bytes;
    if (previous != by_offset_.end() && previous->first + previous->second == offset) {
        start = previous->first;
        size += previous->second;
        erase(previous);
    }
    if (next != by_offset_.end() && offset + bytes == next->first) {
        size += next->second;
        erase(next);
    }
    insert(start, size);
    free_ += bytes;
    return true;
}

// ---- GpuArena ------------------------------------------------------------------------------------------------------

GpuArena::GpuArena(MemoryDevice& memory, const ArenaSpec& spec) : memory_(memory), spec_(spec) {}

GpuArena::~GpuArena() {
    for (Segment& segment : segments_) memory_.unmap_block(segment.block);
}

bool GpuArena::init(std::string& err) {
    if (!add_segment(round_to_granule(spec_.primary_bytes, spec_.primary_kind), spec_.primary_kind, err)) return false;
    std::string no_room;   // not an error: the arena then grows later, or says that it is full
    while (stats_.overflow_segments < std::min(spec_.segments_at_start, spec_.max_overflow_segments) &&
           add_segment(round_to_granule(spec_.segment_bytes, spec_.overflow_kind), spec_.overflow_kind, no_room))
        ++stats_.overflow_segments;
    return true;
}

bool GpuArena::add_segment(uint32_t bytes, MemoryKind kind, std::string& err) {
    MemoryBlock block;
    if (!memory_.map_block(spec_.name, kind, spec_.access, bytes, block, err)) {
        err = std::string("gxm memory: cannot allocate ") + spec_.name + " (" + std::to_string(bytes) + " bytes of " +
              memory_kind_name(kind) + "): " + err;
        return false;
    }
    segments_.push_back(Segment{block, ExtentAllocator(bytes)});
    return true;
}

bool GpuArena::take(uint32_t segment, uint32_t bytes, Allocation& out) {
    const auto offset = segments_[segment].extents.allocate(bytes);
    if (!offset) return false;
    out.data = segments_[segment].block.base + *offset;
    out.offset = *offset;
    out.bytes = bytes;
    out.segment = segment;
    stats_.live_bytes += bytes;
    stats_.peak_bytes = std::max(stats_.peak_bytes, stats_.live_bytes);
    ++stats_.allocations;
    return true;
}

bool GpuArena::allocate(uint32_t bytes, Allocation& out, std::string& err) {
    out = Allocation{};
    const uint32_t granule = spec_.granule;
    const uint32_t rounded = (std::max(bytes, 1u) + granule - 1) / granule * granule;
    for (uint32_t i = 0; i < segments_.size(); ++i)
        if (take(i, rounded, out)) return true;

    if (!segments_.empty() && stats_.overflow_segments < spec_.max_overflow_segments && !growth_refused_) {
        const uint32_t size = round_to_granule(std::max(spec_.segment_bytes, rounded), spec_.overflow_kind);
        if (before_growth_) before_growth_();
        if (add_segment(size, spec_.overflow_kind, err)) {
            ++stats_.overflow_segments;
            if (take(uint32_t(segments_.size() - 1), rounded, out)) return true;
        } else {
            growth_refused_ = true;
        }
    }
    ++stats_.failures;
    err = std::string("gxm memory: no room for ") + std::to_string(rounded) + " bytes in " + spec_.name + " (" +
          std::to_string(stats_.live_bytes) + " bytes in use, " + std::to_string(stats_.parked_bytes) +
          " of them waiting for the GPU)";
    return false;
}

void GpuArena::release_now(const Allocation& allocation) {
    if (!allocation.valid() || allocation.segment >= segments_.size()) return;
    growth_refused_ = false;
    if (segments_[allocation.segment].extents.release(allocation.offset, allocation.bytes))
        stats_.live_bytes -= allocation.bytes;
}

void GpuArena::release(const Allocation& allocation, uint32_t serial) {
    if (!allocation.valid()) return;
    parked_.push_back({allocation, serial});
    stats_.parked_bytes += allocation.bytes;
}

void GpuArena::retire(uint32_t completed_serial) {
    for (size_t i = 0; i < parked_.size();) {
        if (!serial_reached(completed_serial, parked_[i].serial)) {
            ++i;
            continue;
        }
        stats_.parked_bytes -= parked_[i].allocation.bytes;
        release_now(parked_[i].allocation);
        parked_[i] = parked_.back();
        parked_.pop_back();
    }
}

}  // namespace jet2gxm
