#include "pose_snapshot.h"

#include <game/recomp/runtime.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/log.h>
#include <xmem/guest.h>
#include <xmem/thread_tag.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include "guest_readable.h"
#include "overrides.h"
#include "spin_lock.h"

namespace native {

bool g_pose_snapshot_active = false;
uint32_t g_pose_low = 0, g_pose_span = 0;
PoseHit g_pose_hit[4] = {};

namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;
using game::recomp::load32;

constexpr size_t kMaxEntries = 4;
constexpr uint32_t kArenaBytes = 1u << 20;
constexpr uint32_t kMaxBones = 256;
constexpr uint32_t kMaxBlock = 64u << 10;
// The bone tree's links (0x0005DAB0: the child at +100, the sibling at +0x68) and the node's bytes the walk reads.
constexpr uint32_t kChild = 0x64, kSibling = 0x68, kNodeBytes = 0x6C;
constexpr uint32_t kRecordBytes = 16;

struct Region {
    uint32_t original, size, copy;
};

SpinLock g_lock;                         // the registry
struct Model {
    uint32_t tree = 0;
    uint64_t seen = 0;   // the post count when a pose entry last named it
    // The layout the copy needs, found once (the tree walk and the sort are far too dear for every post) and checked each post by the
    // sum of the records' array pointers; found again when the sum changes.
    bool layout_known = false, layout_ok = false;
    uint32_t bones = 0, key = 0;
    uint32_t first[3] = {}, size[3] = {};
};
std::map<uint32_t, Model> g_registry;   // output record base [P+4] -> bone tree root
constexpr uint64_t kForgetAfterPosts = 120;   // a model no pose entry has named for two seconds of ticks is forgotten
Function g_originals[kMaxEntries] = {};
xmem::GuestAddr g_arena = 0;
std::vector<Region> g_regions;   // the last post's blocks
uint32_t g_low = 0, g_high = 0;   // the span of all the blocks: most addresses are outside it
size_t g_last_hit[4] = {};   // by role (record, translation, rotation, scale): the walker asks one model's blocks in turn
PoseSnapshotCounts g_counts;

template <size_t I>
void wrapper(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        const uint32_t tree = load32(c.esp + 4);
        const uint32_t pose = load32(c.esp + 8);
        if (tree && pose) {
            const uint32_t records = load32(pose + 4);
            if (records) {
                std::lock_guard<SpinLock> guard(g_lock);
                Model& model = g_registry[records];
                if (model.tree != tree) model = Model{};   // another model at this address
                model.tree = tree;
                model.seen = g_counts.posts;
            }
        }
    }
    g_originals[I](c);
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> wrappers(std::index_sequence<I...>) {
    return {&wrapper<I>...};
}
constexpr auto kWrappers = wrappers(std::make_index_sequence<kMaxEntries>{});

bool readable(uint32_t address, uint32_t size) {
    return guest_readable(address, size);
}

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

// The bones of a tree, in the order 0x0005DAB0 gives them records (a node, its child's subtree, then its sibling's); 0 when the
// tree is unreadable or has too many.
uint32_t count_bones(uint32_t root) {
    uint32_t count = 0;
    std::vector<uint32_t> pending{root};   // siblings are chained in the loop; children go on the stack
    while (!pending.empty()) {
        uint32_t node = pending.back();
        pending.pop_back();
        while (node) {
            if (++count > kMaxBones || !readable(node, kNodeBytes)) return 0;
            const uint32_t child = load32(node + kChild);
            if (child) pending.push_back(child);
            node = load32(node + kSibling);
        }
    }
    return count;
}

// One array's block over all bones: the lowest pointer to the highest plus one stride (the smallest gap between neighbours). False
// when the block is implausible.
bool array_block(uint32_t records, uint32_t bones, uint32_t field, uint32_t& first, uint32_t& size) {
    std::vector<uint32_t> pointers;
    for (uint32_t i = 0; i < bones; ++i) {
        const uint32_t p = load32(records + kRecordBytes * i + field);
        if (p) pointers.push_back(p);
    }
    if (pointers.empty()) {
        size = 0;
        return true;
    }
    std::sort(pointers.begin(), pointers.end());
    pointers.erase(std::unique(pointers.begin(), pointers.end()), pointers.end());
    uint32_t stride = 0;
    for (size_t i = 1; i < pointers.size(); ++i) {
        const uint32_t gap = pointers[i] - pointers[i - 1];
        if (stride == 0 || gap < stride) stride = gap;
    }
    if (stride == 0) stride = 0x40;   // one array: a generous slot block
    first = pointers.front();
    size = pointers.back() - first + stride;
    return size <= kMaxBlock && readable(first, size);
}

}  // namespace

bool install_pose_snapshot(std::string& error, const uint32_t* entries, size_t count) {
    error.clear();
    if (count > kMaxEntries) {
        error = "native pose snapshot: more entries than wrappers";
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const DispatchEntry* e = find_entry(entries[i]);
        if (!e || !e->slot || !*e->slot) {
            error = "native pose snapshot: the translation has no slot at a pose entry";
            return false;
        }
    }
    uint32_t size = kArenaBytes;
    xmem::GuestAddr base = 0;
    // MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE (xkrnl's mm_constants.h).
    if (xkrnl::allocate_virtual_memory(base, 0, size, 0x3000, 0x04) < 0 || base == 0) {
        error = "native pose snapshot: no guest memory for the copies";
        return false;
    }
    g_arena = base;
    for (size_t i = 0; i < count; ++i) {
        g_originals[i] = *find_entry(entries[i])->slot;
        if (!override_with_function(entries[i], kWrappers[i])) {
            error = "native pose snapshot: no writable translated slot";
            return false;
        }
    }
    return true;
}

void pose_snapshot_post() {
    if (!g_arena) return;
    ++g_counts.posts;
    g_regions.clear();
    g_pose_snapshot_active = false;
    static std::vector<std::pair<uint32_t, Model*>> models;   // (scratch: no allocation a post)
    models.clear();
    std::lock_guard<SpinLock> guard(g_lock);
    {
        for (auto it = g_registry.begin(); it != g_registry.end();) {
            if (g_counts.posts - it->second.seen > kForgetAfterPosts || !readable(it->first, kRecordBytes) ||
                !readable(it->second.tree, kNodeBytes)) {
                it = g_registry.erase(it);   // freed, or no longer animated
            } else {
                models.emplace_back(it->first, &it->second);
                ++it;
            }
        }
    }
    g_counts.registered = models.size();
    uint32_t used = 0;
    const auto add = [&](uint32_t original, uint32_t size) {
        for (const Region& r : g_regions)
            if (r.original == original && r.size >= size) return true;   // shared by two models
        const uint32_t padded = (size + 15u) & ~15u;
        if (used + padded > kArenaBytes) return false;
        std::memcpy(xmem::host<uint8_t>(g_arena + used), xmem::host<const uint8_t>(original), size);
        g_regions.push_back({original, size, g_arena + used});
        used += padded;
        return true;
    };
    for (const auto& model : models) {
        const uint32_t records = model.first;
        Model& m = *model.second;
        // The layout is checked by the first and last bone's three array pointers (a model reloaded at this address gets other arrays).
        const auto key_of = [&](uint32_t bones_count) {
            uint32_t k = 0;
            for (uint32_t i : {uint32_t(0), bones_count ? bones_count - 1 : uint32_t(0)})
                k += load32(records + kRecordBytes * i + 4) + load32(records + kRecordBytes * i + 8) + load32(records + kRecordBytes * i + 12);
            return k;
        };
        // The cached layout's key reads the last bone's record: it may have been released since the layout was found (a stage unload
        // decommits the model's pages; the PC's stage route died of this load at tick 17,309, spec M19-D13), so look before reading.
        const bool cached_readable = m.layout_known && readable(records, m.bones * kRecordBytes);
        uint32_t key = cached_readable ? key_of(m.bones) : 0;
        if (!m.layout_known || !cached_readable || key != m.key) {
            m.bones = count_bones(m.tree);
            m.layout_ok = m.bones != 0 && readable(records, m.bones * kRecordBytes);
            for (uint32_t k = 0; m.layout_ok && k < 3; ++k) m.layout_ok = array_block(records, m.bones, 4 + 4 * k, m.first[k], m.size[k]);
            m.key = m.layout_ok ? key_of(m.bones) : 0;
            m.layout_known = true;
        }
        const uint32_t bones = m.bones;
        const uint32_t* first = m.first;
        const uint32_t* size = m.size;
        // The layout was found some posts ago: its blocks may have been freed since (the game frees a model's arrays with the model).
        bool ok = m.layout_ok && readable(records, bones * kRecordBytes);
        for (uint32_t k = 0; ok && k < 3; ++k) ok = size[k] == 0 || readable(first[k], size[k]);
        if (ok) {
            const size_t keep = g_regions.size();
            const uint32_t keep_used = used;
            ok = add(records, bones * kRecordBytes);
            for (uint32_t k = 0; ok && k < 3; ++k)
                if (size[k]) ok = add(first[k], size[k]);
            if (!ok) {   // the arena is full: this model is read live
                g_regions.resize(keep);
                used = keep_used;
            }
        }
        if (ok) ++g_counts.models; else ++g_counts.refused;
    }
    g_counts.bytes += used;
    g_pose_snapshot_active = !g_regions.empty();
    for (size_t& hit : g_last_hit) hit = 0;
    for (PoseHit& hit : g_pose_hit) hit = PoseHit{0, 0, 0};
    g_low = 0xFFFFFFFFu;
    g_high = 0;
    for (const Region& r : g_regions) {
        g_low = std::min(g_low, r.original);
        g_high = std::max(g_high, r.original + r.size);
    }
    g_pose_low = g_low;
    g_pose_span = g_high - g_low;
}

uint32_t pose_snapshot_rebase_copy(uint32_t address) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) return address;
    return pose_snapshot_rebase_copy_draw(address, 0);
}

uint32_t pose_snapshot_rebase_copy_draw(uint32_t address, uint32_t role) {
    for (size_t i = 0; i < g_regions.size(); ++i) {
        const uint32_t offset = address - g_regions[i].original;
        if (offset < g_regions[i].size) {
            g_last_hit[role & 3] = i;
            g_pose_hit[role & 3] = PoseHit{g_regions[i].original, g_regions[i].size, g_regions[i].copy};
            return g_regions[i].copy + offset;
        }
    }
    return address;
}

PoseSnapshotCounts pose_snapshot_counts() {
    return g_counts;
}

void pose_snapshot_disable() {
    g_arena = 0;
    g_regions.clear();
    g_pose_snapshot_active = false;
}

bool pose_snapshot_installed() {
    return g_arena != 0;
}

void clear_pose_snapshot() {
    std::lock_guard<SpinLock> guard(g_lock);
    g_registry.clear();
    g_regions.clear();
    g_pose_snapshot_active = false;
    g_pose_low = g_pose_span = 0;
    for (size_t i = 0; i < kMaxEntries; ++i) g_originals[i] = nullptr;
    g_counts = PoseSnapshotCounts{};
    if (g_arena) {
        xmem::GuestAddr base = g_arena;
        uint32_t size = 0;
        xkrnl::free_virtual_memory(base, size, 0x8000);   // MEM_RELEASE
    }
    g_arena = 0;
}

}  // namespace native
