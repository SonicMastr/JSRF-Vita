#include "object_snapshot.h"

#include <game/recomp/runtime.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xmem/thread_tag.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "guest_readable.h"
#include "overrides.h"
#include "snapshot_gate.h"
#include "spin_lock.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;

constexpr size_t kMaxClasses = 16;
constexpr uint32_t kMaxArrayBytes = 128u << 10;
// One post's copies: the characters (4.4 KB), their 7.8 KB children, the pools of 0x248 records and about 100 animated objects; then the
// model proxies and chain copies (spec M19-D18), made last so they never displace an object's copy. A full arena leaves a model or chain
// live (the torn path again), which the exit line's refused counts show.
constexpr uint32_t kArenaBytes = 2u << 20;

SpinLock g_lock;   // the registry: a constructor can run on any guest thread
// The live objects, (object, class index): a few dozen at most, so a vector with a linear find beats a hash (the Vita divides in software).
std::vector<std::pair<uint32_t, uint32_t>> g_registry;
size_t g_draw_wrappers = 0;
SnapshotClass g_classes[kMaxClasses] = {};
size_t g_class_count = 0;
Function g_constructors[kMaxClasses] = {};   // what the slots held
Function g_destructors[kMaxClasses] = {};
Function g_draws[kMaxClasses] = {};   // the draw methods' slots: the draw thread's call gets the copy as this, whoever calls
uint32_t g_used = 0;   // bytes of the arena the current post has used
xmem::GuestAddr g_arena = 0;   // guest memory: the translated draw methods read the copies
// The last post's table: object -> copy. Written by the game thread with the draw idle, read by the draw thread while it runs.
struct CopyEntry {
    uint32_t object, copy;
    uint32_t merge_first, merge_end;   // the merge entries of this object (its records', then its own): the range to mark drawn
    uint32_t cls;                      // its class's index
};
std::vector<CopyEntry> g_copies;   // sorted by object: the post's order
std::vector<std::pair<uint32_t, uint32_t>> g_live;     // the post's scratch: (object, class index), kept to spare an allocation a post
std::vector<std::pair<uint32_t, uint32_t>> g_proxies;  // the post's scratch: (model, its proxy), one proxy for a model several fields name
struct Merge {
    uint32_t live, copy, pristine, size;
    uint32_t parent_copy;   // the object's copy, for a record array's entry (0 for an object's): drawn follows the object
    // What proves at the join that `live` is still the block that was copied (the game thread runs while the draw does, and a freed
    // block may be another object's by the join): the owning object's vtable word, and for a record array the object's field that
    // holds the array's address (0 for an object's own entry).
    uint32_t owner, owner_vtable, pointer_field;
    bool done = false;   // merged already (object_snapshot_merge_class): the join leaves it
};
std::vector<Merge> g_merges;   // the copies the draw may store into (merge_back classes, the game object)
// Whether the draw thread called each merge entry's object's draw method (its copy may have been stored into), by merge index. Spec M19-D17:
// the draw thread sets it while the game thread may be merging at an early gate, so it is atomic. An entry past the array counts as drawn
// (merging an entry the draw never stored into changes nothing: no word of its copy differs from the copy as made).
constexpr size_t kMaxDrawnFlags = 2048;
std::atomic<bool> g_drawn[kMaxDrawnFlags];
bool merge_drawn(size_t index) {
    return index >= kMaxDrawnFlags || g_drawn[index].load(std::memory_order_acquire);
}
ObjectSnapshotCounts g_counts;

template <size_t I>
void constructor_wrapper(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        std::lock_guard<SpinLock> guard(g_lock);
        bool known = false;
        for (auto& entry : g_registry)
            if (entry.first == c.ecx) {
                entry.second = uint32_t(I);   // an address handed out again
                known = true;
                break;
            }
        if (!known) g_registry.emplace_back(c.ecx, uint32_t(I));
    }
    g_constructors[I](c);
}
template <size_t I>
void destructor_wrapper(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        std::lock_guard<SpinLock> guard(g_lock);
        for (size_t k = 0; k < g_registry.size(); ++k)
            if (g_registry[k].first == c.ecx) {
                g_registry[k] = g_registry.back();
                g_registry.pop_back();
                break;
            }
    }
    g_destructors[I](c);
}
template <size_t I>
void draw_wrapper(Cpu& c) {
    if (xmem::thread_tag() == xmem::kDrawThreadTag) {
        snapshot_gate_wait();   // the post's copies may still be being made (snapshot_gate.h)
        c.ecx = object_snapshot_copy_of(c.ecx);
    }
    g_draws[I](c);
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> draws(std::index_sequence<I...>) {
    return {&draw_wrapper<I>...};
}
constexpr auto kDrawWrappers = draws(std::make_index_sequence<kMaxClasses>{});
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

// Spec M19-D18: what a model field holds: 0 when it is not a model of a known class (kModelClasses) with a plausible bone count, the
// model's class size otherwise.
uint32_t model_size(uint32_t model) {
    if (!readable(model, 4)) return 0;
    const uint32_t vtable = game::recomp::load32(model);
    for (const ModelClass& cls : kModelClasses)
        if (vtable == cls.vtable && readable(model, cls.size) && game::recomp::load32(model + kModelBones) <= kMaxModelBones) return cls.size;
    return 0;
}

// Spec M19-D18: a proxy of `model` in the arena (its bytes, with +0x20 aimed at a copy of its matrices), or 0 when the matrices are not
// readable or the arena is full: the draw then uses the live model, as before.
uint32_t make_model_proxy(uint32_t model, uint32_t size, uint32_t& used, uint32_t arena_bytes) {
    const uint32_t matrices = game::recomp::load32(model + kModelMatrices);
    const uint32_t matrix_bytes = game::recomp::load32(model + kModelBones) * kBoneMatrixBytes;
    if (!readable(matrices, matrix_bytes)) return 0;
    const uint32_t header = (size + 15u) & ~15u;
    if (used + header + matrix_bytes > arena_bytes) return 0;
    const uint32_t proxy = g_arena + used;
    std::memcpy(xmem::host<uint8_t>(proxy), xmem::host<const uint8_t>(model), size);
    std::memcpy(xmem::host<uint8_t>(proxy + header), xmem::host<const uint8_t>(matrices), matrix_bytes);
    game::recomp::store32(proxy + kModelMatrices, proxy + header);
    used += header + matrix_bytes;   // (a matrix is 0x40 bytes: the end stays 16-aligned)
    return proxy;
}

// Spec M19-D18: a read-only copy of the hair or hood chain at `chain` (object_snapshot.h, kChainVtable) in the arena: its bytes, with
// +0x84 aimed at a copy of its points ([model+0x1C] of them, as 0x00015D90 allocated them). 0 when it is not a chain, its model's bone
// count is implausible, its points are unreadable or the arena is full: the draw then reads the live chain, as before.
uint32_t make_chain_copy(uint32_t chain, uint32_t& used, uint32_t arena_bytes) {
    if (!readable(chain, kChainSize) || game::recomp::load32(chain) != kChainVtable) return 0;
    const uint32_t model = game::recomp::load32(chain + kChainModel);
    if (!readable(model, kModelMatrices)) return 0;
    const uint32_t bones = game::recomp::load32(model + kModelBones);
    if (bones > kMaxModelBones) return 0;
    const uint32_t points = game::recomp::load32(chain + kChainPoints);
    const uint32_t point_bytes = bones * kChainPointBytes;
    if (!readable(points, point_bytes)) return 0;
    const uint32_t header = (kChainSize + 15u) & ~15u;
    const uint32_t padded = (point_bytes + 15u) & ~15u;
    if (used + header + padded > arena_bytes) return 0;
    const uint32_t copy = g_arena + used;
    std::memcpy(xmem::host<uint8_t>(copy), xmem::host<const uint8_t>(chain), kChainSize);
    std::memcpy(xmem::host<uint8_t>(copy + header), xmem::host<const uint8_t>(points), point_bytes);
    game::recomp::store32(copy + kChainPoints, copy + header);
    used += header + padded;
    return copy;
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
        if (!ctor || !ctor->slot || !*ctor->slot || (classes[i].destructor && (!dtor || !dtor->slot || !*dtor->slot))) {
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
        if (classes[i].destructor) g_destructors[i] = *find_entry(classes[i].destructor)->slot;
        const DispatchEntry* draw = find_entry(classes[i].draw);
        if (draw && draw->slot && *draw->slot) {   // (a draw method with no slot is reached through the walk's hook alone)
            g_draws[i] = *draw->slot;
            if (override_with_function(classes[i].draw, kDrawWrappers[i])) ++g_draw_wrappers; else g_draws[i] = nullptr;
        }
        if (!override_with_function(classes[i].constructor, kConstructorWrappers[i]) ||
            (classes[i].destructor && !override_with_function(classes[i].destructor, kDestructorWrappers[i]))) {
            error = "native object snapshot: no writable translated slot";
            return false;
        }
    }
    return true;
}

void object_snapshot_post() {
    if (!g_arena) return;
    ++g_counts.posts;
    // (The draw thread reads none of these before the snapshot gate opens: snapshot_gate.h.)
    for (std::atomic<bool>& drawn : g_drawn) drawn.store(false, std::memory_order_relaxed);   // (the join clears g_merges first)
    g_copies.clear();
    g_merges.clear();
    g_used = 0;
    std::vector<std::pair<uint32_t, uint32_t>>& live = g_live;
    live.clear();
    {
        std::lock_guard<SpinLock> guard(g_lock);
        for (size_t k = 0; k < g_registry.size();) {
            const SnapshotClass* cls = &g_classes[g_registry[k].second];
            // A derived class's constructor runs its base class's: the base's wrapper registered the object last, as the base. The vtable
            // the object holds now names its class.
            if (readable(g_registry[k].first, cls->size)) {
                const uint32_t held = game::recomp::load32(g_registry[k].first);
                if (held != cls->vtable) {
                    for (size_t other = 0; other < g_class_count; ++other)
                        if (g_classes[other].vtable == held && readable(g_registry[k].first, g_classes[other].size)) {
                            g_registry[k].second = uint32_t(other);
                            cls = &g_classes[other];
                            break;
                        }
                }
            }
            // Dead: freed (memory gone, or the allocator wrote its own words over the vtable) or never constructed.
            const bool unreadable = !readable(g_registry[k].first, cls->size);
            if (unreadable || game::recomp::load32(g_registry[k].first) != cls->vtable) {
                ++(unreadable ? g_counts.culled_unreadable : g_counts.culled_vtable);
                g_registry[k] = g_registry.back();   // dead: forgotten (the entry swapped in is looked at next)
                g_registry.pop_back();
            } else {
                live.push_back(g_registry[k]);
                ++k;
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
        g_copies.push_back({object, copy, uint32_t(g_merges.size()), uint32_t(g_merges.size()), entry.second});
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
                const uint32_t array_copy = g_arena + used;
                used += padded;
                if (cls.merge_back && used + padded <= kArenaBytes) {   // the draw stores into the records too: merged back as the object is
                    g_merges.push_back({records, array_copy, g_arena + used, uint32_t(bytes), copy, object, cls.vtable, object + cls.array_pointer});
                    g_copies.back().merge_end = uint32_t(g_merges.size());
                    used += padded;
                }
            }
        }
        if (cls.merge_back && used + size <= kArenaBytes) {
            // (The copy as made is stored after the pointers are aimed, below: the draw's changes are what differs from it.)
            g_merges.push_back({object, copy, g_arena + used, cls.size, 0, object, cls.vtable, 0});
            g_copies.back().merge_end = uint32_t(g_merges.size());
            used += size;
        }
    }
    // Fields that name another copied object are aimed at its copy; then the merge entries get the copies as made.
    for (const CopyEntry& e : g_copies) {
        for (uint32_t offset : g_classes[e.cls].swizzle) {
            if (!offset) break;
            const uint32_t target = game::recomp::load32(e.copy + offset);
            const auto it = std::lower_bound(g_copies.begin(), g_copies.end(), target,
                                             [](const CopyEntry& entry, uint32_t value) { return entry.object < value; });
            if (it != g_copies.end() && it->object == target) game::recomp::store32(e.copy + offset, it->copy);
        }
    }
    // Spec M19-D18: the copies' model fields are aimed at proxies, so the draw computes and reads world matrices of its own, and their chain
    // fields at read-only copies of the chains. Both come before the merge entries' copies as made (below): a merged class's copy that
    // already names its proxies merges nothing of them back, where one aimed after would write arena addresses into the live object.
    g_proxies.clear();
    for (const CopyEntry& e : g_copies) {
        const SnapshotClass& cls = g_classes[e.cls];
        for (uint32_t k = 0; k < cls.model_count; ++k) {
            const uint32_t field = e.copy + cls.models + 4 * k;
            const uint32_t model = game::recomp::load32(field);
            if (!model) continue;
            bool known_model = false;
            uint32_t proxy = 0;
            for (const auto& known : g_proxies)
                if (known.first == model) {
                    known_model = true;
                    proxy = known.second;
                }
            if (!known_model) {
                const uint32_t size = model_size(model);
                if (size && game::recomp::load32(model + kModelMatrices) == 0) continue;   // no matrices of its own: nothing the draw computes
                proxy = size ? make_model_proxy(model, size, used, kArenaBytes) : 0;
                g_proxies.emplace_back(model, proxy);   // a refused model (0) is remembered too: counted once a post
                ++(proxy ? g_counts.models : g_counts.models_refused);
            }
            if (proxy) game::recomp::store32(field, proxy);
        }
        for (uint32_t k = 0; k < cls.chain_count; ++k) {
            const uint32_t field = e.copy + cls.chains + 4 * k;
            const uint32_t chain = game::recomp::load32(field);
            if (!chain) continue;
            const uint32_t copy = make_chain_copy(chain, used, kArenaBytes);
            ++(copy ? g_counts.chains : g_counts.chains_refused);
            if (copy) game::recomp::store32(field, copy);
        }
    }
    for (const Merge& m : g_merges) std::memcpy(xmem::host<uint8_t>(m.pristine), xmem::host<const uint8_t>(m.copy), m.size);
}

// Applies one entry's draw stores to the live block: only the words the draw changed from the copy as made, and only where the live word
// still holds the value it had at the post (the update stored it as well otherwise: its value stays).
static void merge_entry(Merge& m) {
    m.done = true;
    if (!merge_drawn(size_t(&m - g_merges.data())) || !readable(m.live, m.size)) return;   // an object the draw never drew was not stored into   // freed since (the join precedes a deletion, so this is for a stray)
    // Freed and reused since the post (a pool reset or a free that no destructor wrapper saw): the draw's words would land in another
    // object, and the device died of it (d8-s47 to s56: a graffiti list, a pose record's table pointer, an H object's method).
    if (game::recomp::load32(m.owner) != m.owner_vtable || (m.pointer_field && game::recomp::load32(m.pointer_field) != m.live)) {
        ++g_counts.merge_dead;
        return;
    }
    const uint8_t* copy_bytes = xmem::host<const uint8_t>(m.copy);
    const uint8_t* pristine_bytes = xmem::host<const uint8_t>(m.pristine);
    uint32_t* live = xmem::host<uint32_t>(m.live);
    const uint32_t words = m.size / 4;
    // Guest memory reads at about 100 ns a word on the device (s44), so the copy is compared with the copy as made 64 bytes at a time,
    // by memcmp's burst loads, and only a 64-byte block that differs is walked word by word (the draw stores a few words of an object).
    for (uint32_t block = 0; block < words; block += 16) {
        const uint32_t block_words = std::min<uint32_t>(16, words - block);
        if (std::memcmp(copy_bytes + 4 * block, pristine_bytes + 4 * block, 4 * block_words) == 0) continue;
        const uint32_t* copy = reinterpret_cast<const uint32_t*>(copy_bytes);
        const uint32_t* pristine = reinterpret_cast<const uint32_t*>(pristine_bytes);
        for (uint32_t k = block; k < block + block_words; ++k) {
            if (copy[k] != pristine[k] && live[k] == pristine[k]) {
                live[k] = copy[k];
                ++g_counts.merged_words;
            } else if (copy[k] != pristine[k]) {
                ++g_counts.merge_conflicts;   // the update stored it as well: its value stays
            }
        }
    }
}

void object_snapshot_merge_class(uint32_t vtable) {
    for (Merge& m : g_merges)
        if (!m.done && m.owner_vtable == vtable) merge_entry(m);
}

void object_snapshot_merge() {
    for (Merge& m : g_merges)
        if (!m.done) merge_entry(m);
    g_merges.clear();
    g_copies.clear();
    g_counts.bytes += g_used;
    g_used = 0;
}

uint32_t object_snapshot_copy_of(uint32_t object) {
    const auto it = std::lower_bound(g_copies.begin(), g_copies.end(), object,
                                     [](const CopyEntry& entry, uint32_t value) { return entry.object < value; });
    if (it == g_copies.end() || it->object != object) return object;
    for (uint32_t i = it->merge_first; i < it->merge_end && i < kMaxDrawnFlags; ++i)
        if (!g_drawn[i].load(std::memory_order_relaxed)) g_drawn[i].store(true, std::memory_order_release);   // (the draw thread's)
    return it->copy;
}

size_t object_snapshot_draw_wrappers() {
    return g_draw_wrappers;
}

bool object_snapshot_is_draw(uint32_t draw) {
    for (size_t i = 0; i < g_class_count; ++i)
        if (g_classes[i].draw == draw) return true;
    return false;
}

ObjectSnapshotCounts object_snapshot_counts() {
    return g_counts;
}

void object_snapshot_disable() {
    g_arena = 0;
    g_copies.clear();
    g_merges.clear();
}

bool object_snapshot_installed() {
    return g_arena != 0;
}

void clear_object_snapshot() {
    std::lock_guard<SpinLock> guard(g_lock);
    g_registry.clear();
    g_copies.clear();
    g_merges.clear();
    for (std::atomic<bool>& drawn : g_drawn) drawn.store(false, std::memory_order_relaxed);
    g_used = 0;
    for (size_t i = 0; i < kMaxClasses; ++i) g_constructors[i] = g_destructors[i] = g_draws[i] = nullptr;
    g_class_count = 0;
    g_draw_wrappers = 0;
    g_counts = ObjectSnapshotCounts{};
    if (g_arena) {
        xmem::GuestAddr base = g_arena;
        uint32_t size = 0;
        xkrnl::free_virtual_memory(base, size, 0x8000);   // MEM_RELEASE
    }
    g_arena = 0;
}

}  // namespace native
