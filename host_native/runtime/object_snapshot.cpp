#include "object_snapshot.h"

#include <game/recomp/runtime.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xmem/thread_tag.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "guest_readable.h"
#include "overrides.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;

constexpr size_t kMaxClasses = 16;
constexpr uint32_t kMaxArrayBytes = 128u << 10;
constexpr uint32_t kArenaBytes = 2u << 20;   // one post's copies: the characters (4.4 KB), their 7.8 KB children, the pools of 0x248 records and about 100 animated objects

std::mutex g_lock;   // the registry: a constructor can run on any guest thread
std::unordered_map<uint32_t, uint32_t> g_registry;   // object -> its class index
SnapshotClass g_classes[kMaxClasses] = {};
size_t g_class_count = 0;
Function g_constructors[kMaxClasses] = {};   // what the slots held
Function g_destructors[kMaxClasses] = {};
uint32_t g_used = 0;   // bytes of the arena the current post has used
xmem::GuestAddr g_arena = 0;   // guest memory: the translated draw methods read the copies
// The last post's table: object -> copy. Written by the game thread with the draw idle, read by the draw thread while it runs.
std::unordered_map<uint32_t, uint32_t> g_copies;
struct Merge {
    uint32_t live, copy, pristine, size;
};
std::vector<Merge> g_merges;   // the copies the draw may store into (merge_back classes, the game object)
ObjectSnapshotCounts g_counts;

template <size_t I>
void constructor_wrapper(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        std::lock_guard<std::mutex> guard(g_lock);
        g_registry[c.ecx] = uint32_t(I);
    }
    g_constructors[I](c);
}
template <size_t I>
void destructor_wrapper(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        std::lock_guard<std::mutex> guard(g_lock);
        g_registry.erase(c.ecx);
    }
    g_destructors[I](c);
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> constructors(std::index_sequence<I...>) {
    return {&constructor_wrapper<I>...};
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> destructors(std::index_sequence<I...>) {
    return {&destructor_wrapper<I>...};
}
constexpr auto kConstructorWrappers = constructors(std::make_index_sequence<kMaxClasses>{});
constexpr auto kDestructorWrappers = destructors(std::make_index_sequence<kMaxClasses>{});

// The object's bytes are committed, readable memory (a stage unload frees heap regions the destructor never saw).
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

}  // namespace

bool install_object_snapshot(std::string& error, const SnapshotClass* classes, size_t count) {
    error.clear();
    if (count > kMaxClasses) {
        error = "native object snapshot: more classes than wrappers";
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const DispatchEntry* ctor = find_entry(classes[i].constructor);
        const DispatchEntry* dtor = find_entry(classes[i].destructor);
        if (!ctor || !ctor->slot || !*ctor->slot || !dtor || !dtor->slot || !*dtor->slot) {
            error = "native object snapshot: the translation has no slot at a constructor or a destructor";
            return false;
        }
    }
    uint32_t size = kArenaBytes;
    xmem::GuestAddr base = 0;
    // MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE: the XDK's values (xkrnl's mm_constants.h).
    if (xkrnl::allocate_virtual_memory(base, 0, size, 0x3000, 0x04) < 0 || base == 0) {
        error = "native object snapshot: no guest memory for the copies";
        return false;
    }
    g_arena = base;
    g_class_count = count;
    for (size_t i = 0; i < count; ++i) {
        g_classes[i] = classes[i];
        g_constructors[i] = *find_entry(classes[i].constructor)->slot;
        g_destructors[i] = *find_entry(classes[i].destructor)->slot;
        if (!override_with_function(classes[i].constructor, kConstructorWrappers[i]) ||
            !override_with_function(classes[i].destructor, kDestructorWrappers[i])) {
            error = "native object snapshot: no writable translated slot";
            return false;
        }
    }
    return true;
}

void object_snapshot_post() {
    if (!g_arena) return;
    ++g_counts.posts;
    g_copies.clear();
    g_merges.clear();
    g_used = 0;
    std::vector<std::pair<uint32_t, uint32_t>> live;   // (object, class index)
    {
        std::lock_guard<std::mutex> guard(g_lock);
        for (auto it = g_registry.begin(); it != g_registry.end();) {
            const SnapshotClass& cls = g_classes[it->second];
            // Dead: freed (memory gone, or the allocator wrote its own words over the vtable) or never constructed.
            if (!readable(it->first, cls.size) || game::recomp::load32(it->first) != cls.vtable) {
                it = g_registry.erase(it);
            } else {
                live.emplace_back(it->first, it->second);
                ++it;
            }
        }
    }
    std::sort(live.begin(), live.end());   // a stable assignment of copies from one post to the next
    g_counts.registered = live.size();
    uint32_t& used = g_used;
    for (const auto& entry : live) {
        const uint32_t object = entry.first;
        const SnapshotClass& cls = g_classes[entry.second];
        const uint32_t size = (cls.size + 15u) & ~15u;
        if (used + size > kArenaBytes) {
            ++g_counts.overflow;
            continue;
        }
        const xmem::GuestAddr copy = g_arena + used;
        std::memcpy(xmem::host<uint8_t>(copy), xmem::host<const uint8_t>(object), cls.size);
        g_copies[object] = copy;
        used += size;
        ++g_counts.copied;
        ++g_counts.copied_by_class[entry.second];
        if (cls.array_element) {
            // The records the draw reads live in another allocation: copy them after the object and aim the object's copy at them.
            const uint32_t records = game::recomp::load32(object + cls.array_pointer);
            const uint64_t bytes = uint64_t(game::recomp::load32(object + cls.array_count)) * cls.array_element;
            const uint32_t padded = uint32_t((bytes + 15u) & ~15u);
            if (records && bytes && bytes <= kMaxArrayBytes && readable(records, uint32_t(bytes)) && used + padded <= kArenaBytes) {
                std::memcpy(xmem::host<uint8_t>(g_arena + used), xmem::host<const uint8_t>(records), size_t(bytes));
                game::recomp::store32(copy + cls.array_pointer, g_arena + used);
                used += padded;
            }
        }
        if (cls.merge_back && used + size <= kArenaBytes) {
            // The copy as made (after the array pointer was aimed at its copy), to tell later what the draw changed.
            std::memcpy(xmem::host<uint8_t>(g_arena + used), xmem::host<const uint8_t>(copy), cls.size);
            g_merges.push_back({object, copy, g_arena + used, cls.size});
            used += size;
        }
    }
}

void object_snapshot_merge() {
    for (const Merge& m : g_merges) {
        if (!readable(m.live, m.size)) continue;   // freed since (the join precedes a deletion, so this is for a stray)
        const uint32_t* copy = xmem::host<const uint32_t>(m.copy);
        const uint32_t* pristine = xmem::host<const uint32_t>(m.pristine);
        uint32_t* live = xmem::host<uint32_t>(m.live);
        for (uint32_t i = 0; i < m.size / 4; ++i) {
            if (copy[i] != pristine[i] && live[i] == pristine[i]) {
                live[i] = copy[i];
                ++g_counts.merged_words;
            } else if (copy[i] != pristine[i]) {
                ++g_counts.merge_conflicts;   // the update stored it as well: its value stays
            }
        }
    }
    g_merges.clear();
    g_copies.clear();
    g_counts.bytes += g_used;
    g_used = 0;
}

uint32_t object_snapshot_copy_of(uint32_t object) {
    const auto it = g_copies.find(object);
    return it == g_copies.end() ? object : it->second;
}

bool object_snapshot_is_draw(uint32_t draw) {
    for (size_t i = 0; i < g_class_count; ++i)
        if (g_classes[i].draw == draw) return true;
    return false;
}

ObjectSnapshotCounts object_snapshot_counts() {
    return g_counts;
}

void clear_object_snapshot() {
    std::lock_guard<std::mutex> guard(g_lock);
    g_registry.clear();
    g_copies.clear();
    g_merges.clear();
    g_used = 0;
    for (size_t i = 0; i < kMaxClasses; ++i) g_constructors[i] = g_destructors[i] = nullptr;
    g_class_count = 0;
    g_counts = ObjectSnapshotCounts{};
    if (g_arena) {
        xmem::GuestAddr base = g_arena;
        uint32_t size = 0;
        xkrnl::free_virtual_memory(base, size, 0x8000);   // MEM_RELEASE
    }
    g_arena = 0;
}

}  // namespace native
