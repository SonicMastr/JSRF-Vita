#include "early_visibility.h"

#include <game/recomp/runtime.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <array>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

#include "matrix/matrix.h"
#include "object_snapshot.h"
#include "overrides.h"
#include "snapshot_gate.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;
using game::recomp::load32;
using game::recomp::store32;

constexpr size_t kWords = sizeof VisibilityCall{}.words / sizeof VisibilityCall{}.words[0];
// The scratch object of the check: as large as the largest class (the 0x290 class).
constexpr uint32_t kScratchBytes = 0x1000;
// The task's fields the draw walk 0x000110A0 tests (task_walk.h): its flags, the mask the view's must meet, the next task on the run list.
constexpr uint32_t kTaskFlags = 0x4, kTaskMask = 0xC, kTaskNext = 0x34;
constexpr uint32_t kDrawSlot = 0xC;   // the vtable's draw method, the walks' CALL [EDX+0xC]
// The return address the first walk's draw call pushes (0x000110F9: CALL [EDX+0xC], 3 bytes). The pre-walk's call pushes it too, so the
// draw sees the stack it sees in the walk.
constexpr uint32_t kWalkReturn = 0x000110FC;

struct Visit {
    uint32_t object, copy;                       // the task, and what its draw is handed (its copy, or itself)
    uint32_t before[kWords], after[kWords];      // the five words before and after the pre-walk's call
};
struct ClassState {
    Function inner = nullptr;                    // what the draw slot held (the object snapshot's wrapper, or the translation)
    std::vector<Visit> visits;                   // the current viewport pass's pre-walk calls, in order
    size_t next = 0;                             // the one the pass's next call should be
    bool called_in_job = false;                  // a pre-walk of this job called the class (the gate opened on it)
    std::vector<std::pair<uint32_t, std::array<uint32_t, kWords>>> job_words;   // object -> its last pre-walk stores in the job
};
struct State {
    const ReverseClass* classes = nullptr;
    size_t count = 0;
    EarlyVisibilityLayout layout;
    ClassState cls[kReverseClassCount];
    xmem::GuestAddr scratch = 0;
    EarlyVisibilityCounts counts;
    bool installed = false;
};
State g;

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

void read_words(uint32_t base, const VisibilityCall& v, uint32_t* out) {
    for (size_t k = 0; k < kWords; ++k) out[k] = load32(base + v.words[k]);
}
void write_words(uint32_t base, const VisibilityCall& v, const uint32_t* in) {
    for (size_t k = 0; k < kWords; ++k) store32(base + v.words[k], in[k]);
}

// The draw's call with `argument` on `object` (ECX), on the guest stack below `w`'s ESP: the argument and the walk's return address pushed
// as the walk pushes them; the draw (thiscall, RET 4) pops both.
void call_draw(Cpu& w, Function draw, uint32_t object, uint32_t argument) {
    const uint32_t esp = w.esp;
    w.esp -= 4;
    store32(w.esp, argument);
    w.esp -= 4;
    store32(w.esp, kWalkReturn);
    w.ecx = object;
    draw(w);
    w.esp = esp;
}

// One task of the pre-walk: the matrix pushed and popped around the call, as 0x000110E6..0x00011133 do for a task they draw.
void prewalk_call(Cpu& w, uint32_t task, size_t k, bool earlier_view) {
    const VisibilityCall& v = g.classes[k].visibility;
    ClassState& s = g.cls[k];
    Visit visit{task, object_snapshot_copy_of(task), {}, {}};
    game::matrix::push();
    read_words(visit.copy, v, visit.before);
    call_draw(w, s.inner, task, v.argument);
    read_words(visit.copy, v, visit.after);
    game::matrix::pop();
    std::array<uint32_t, kWords> stored;
    std::memcpy(stored.data(), visit.after, sizeof visit.after);
    auto it = s.job_words.begin();
    while (it != s.job_words.end() && it->first != task) ++it;
    // A later viewport pass of the job calls a class whose gate the first one opened: the update read the first pass's words.
    if (earlier_view && (it == s.job_words.end() || it->second != stored)) ++g.counts.later_views;
    if (it == s.job_words.end()) s.job_words.emplace_back(task, stored);
    else it->second = stored;
    s.visits.push_back(visit);
    ++g.counts.calls;
}

// One walk over the run list with 0x000110A0's tests (task_walk.h, 0x000110D0..0x000110E4): the task's flags meet the class's pass, its
// +0xC the view's mask, and it has every required flag; then, unless it has a skip flag, the draw the walk would call is the class's.
void prewalk(Cpu& w, uint32_t head, uint32_t required, uint32_t mask, uint32_t skip, uint32_t& called, uint32_t earlier) {
    for (uint32_t task = head; task != 0; task = load32(task + kTaskNext)) {
        const uint32_t flags = load32(task + kTaskFlags);
        if ((flags & required) != required || (flags & skip) != 0) continue;
        uint32_t draw = 0;   // read once a task passes a class's flag tests
        for (size_t k = 0; k < g.count; ++k) {
            const ReverseClass& rc = g.classes[k];
            if (!g.cls[k].inner || (flags & rc.draw_pass) == 0 || (load32(task + kTaskMask) & mask) == 0) continue;
            if (!draw) draw = load32(load32(task) + kDrawSlot);
            if (draw != rc.visibility.draw) continue;
            prewalk_call(w, task, k, (earlier >> k) & 1u);
            called |= 1u << k;
        }
    }
}

// The pass's own call of a class's visibility argument: made on a scratch copy of the object with the five words as they were before the
// pre-walk's call, and compared with what the pre-walk stored. The call runs on the thread's own registers (host code under a translation,
// such as a typed bridge, works on the thread's Cpu, not on a copy), which it leaves as the pass's call would.
void check(Cpu& c, size_t k, const Visit& visit) {
    const VisibilityCall& v = g.classes[k].visibility;
    std::memcpy(xmem::host<uint8_t>(g.scratch), xmem::host<const uint8_t>(visit.copy), v.size);
    write_words(g.scratch, v, visit.before);
    c.ecx = g.scratch;
    g.cls[k].inner(c);   // the snapshot's wrapper hands an object it did not copy through as it is
    uint32_t words[kWords];
    read_words(g.scratch, v, words);
    ++g.counts.checked;
    if (std::memcmp(words, visit.after, sizeof words) != 0) {
        ++g.counts.differed;
        write_words(visit.copy, v, words);   // the rest of the pass draws what its own call found
    }
}

template <size_t K>
void draw_wrapper(Cpu& c) {
    const VisibilityCall& v = g.classes[K].visibility;
    ClassState& s = g.cls[K];
    const uint32_t argument = load32(c.esp + 4);
    g.counts.arguments[K] |= argument < 31 ? 1u << argument : 0x80000000u;
    if (argument == v.argument && s.called_in_job) {
        if (s.next < s.visits.size()) {
            const Visit& visit = s.visits[s.next];
            if (visit.object == c.ecx) {
                ++s.next;
                check(c, K, visit);
                return;
            }
            ++g.counts.out_of_order;
        } else {
            ++g.counts.unmatched;
        }
    }
    s.inner(c);
}
template <size_t... K>
constexpr std::array<Function, sizeof...(K)> make_wrappers(std::index_sequence<K...>) {
    return {&draw_wrapper<K>...};
}
constexpr auto kWrappers = make_wrappers(std::make_index_sequence<kReverseClassCount>{});

// The current viewport pass's calls the pass never made, then the pass's records forgotten.
void close_view(ClassState& s) {
    g.counts.not_reached += s.visits.size() - s.next;
    s.visits.clear();
    s.next = 0;
}

}  // namespace

bool install_early_visibility(const ReverseClass* classes, size_t count, std::string& error, const EarlyVisibilityLayout& layout) {
    error.clear();
    if (count > kReverseClassCount) {
        error = "early visibility: more classes than wrappers";
        return false;
    }
    for (size_t k = 0; k < count; ++k) {
        if (!classes[k].visibility.draw) continue;
        const DispatchEntry* entry = find_entry(classes[k].visibility.draw);
        if (!entry || !entry->slot || !*entry->slot || classes[k].visibility.size > kScratchBytes) {
            error = "early visibility: the translation has no slot at a visibility class's draw";
            return false;
        }
    }
    xmem::GuestAddr base = 0;
    uint32_t size = kScratchBytes;
    // MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE: the XDK's values (xkrnl's mm_constants.h).
    if (xkrnl::allocate_virtual_memory(base, 0, size, 0x3000, 0x04) < 0 || base == 0) {
        error = "early visibility: no guest memory for the check's scratch object";
        return false;
    }
    g.scratch = base;
    g.classes = classes;
    g.count = count;
    g.layout = layout;
    for (size_t k = 0; k < count; ++k) {
        if (!classes[k].visibility.draw) continue;
        const DispatchEntry* entry = find_entry(classes[k].visibility.draw);
        g.cls[k].inner = *entry->slot;
        if (!override_with_function(classes[k].visibility.draw, kWrappers[k])) {
            error = "early visibility: no writable translated slot";
            return false;
        }
    }
    g.installed = true;
    return true;
}

uint32_t early_visibility_prewalk(Cpu& at_entry) {
    if (!g.installed) return 0;
    const uint32_t game = at_entry.ecx;
    for (uint32_t mode : g.layout.walk_modes)
        if (load32(game + mode) != 0) return 0;
    const uint32_t head = load32(game + g.layout.run_list);
    if (head == 0) return 0;
    snapshot_gate_wait();   // the post's copies are made: the pre-walk reads them
    const uint32_t view = load32(game + g.layout.view);
    const uint32_t required = load32(at_entry.esp + 4);
    const bool mirrored = load32(at_entry.esp + 8) != 0;
    const uint32_t mask = load32(view + g.layout.view_mask);
    uint32_t earlier = 0;
    for (size_t k = 0; k < g.count; ++k) {
        close_view(g.cls[k]);
        if (g.cls[k].called_in_job) earlier |= 1u << k;
    }
    ++g.counts.prewalks;
    // The calls run on the thread's own registers (host code under a translation works on the thread's Cpu, not on a copy) and on the
    // guest stack below the viewport pass's entry, which its own frame will overwrite; the registers are put back as they were after.
    const Cpu saved = at_entry;
    at_entry.esp = (saved.esp - 0x40) & ~0xFu;
    uint32_t called = 0;
    prewalk(at_entry, head, required, mask, 0, called, earlier);
    if (mirrored) {
        // 0x000130B8..0x00013148: push, translate_by(view + 0x18), the walk that skips flag 0x00200000, pop.
        game::matrix::push();
        game::matrix::translate_by(xmem::host<const game::matrix::Vector3>(view + g.layout.mirror));
        prewalk(at_entry, head, required, mask, kMirrorSkip, called, earlier);
        game::matrix::pop();
    }
    at_entry = saved;
    for (size_t k = 0; k < g.count; ++k)
        if ((called >> k) & 1u) g.cls[k].called_in_job = true;
    return called;
}

void early_visibility_job_end() {
    for (size_t k = 0; k < g.count; ++k) {
        close_view(g.cls[k]);
        g.cls[k].called_in_job = false;
        g.cls[k].job_words.clear();
    }
}

EarlyVisibilityCounts early_visibility_counts() {
    return g.counts;
}

bool early_visibility_installed() {
    return g.installed;
}

void clear_early_visibility() {
    g.~State();
    new (&g) State();
}

}  // namespace native
