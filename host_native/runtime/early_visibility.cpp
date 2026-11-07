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
#include "objects/objects.h"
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
constexpr size_t kMatrixWords = 16;                     // VisibilityCall::matrix: 0x001BA950 stores 16 floats
constexpr size_t kCheckedWords = kWords + kMatrixWords;  // what a call class's visibility call stores, as the check compares it
// The scratch object of the check: as large as the largest class (the 0x290 class).
constexpr uint32_t kScratchBytes = 0x1000;
// The task's fields the draw walk 0x000110A0 tests (task_walk.h): its flags, the mask the view's must meet, the next task on the run list;
// and the vector an unsorted walk's moved draw is translated by (0x000111DF..0x000111E4: translate_by(ESI+0x18)).
constexpr uint32_t kTaskFlags = 0x4, kTaskMask = 0xC, kTaskNext = 0x34, kTaskMove = 0x18;
constexpr uint32_t kDrawSlot = 0xC;   // the vtable's draw method, the walks' CALL [EDX+0xC]
// The return address the first walk's draw call pushes (0x000110F9: CALL [EDX+0xC], 3 bytes). The pre-walk's call pushes it too, so the
// draw sees the stack it sees in the walk.
constexpr uint32_t kWalkReturn = 0x000110FC;
// The sort depth every call class's visibility call stores (its fifth word): the sorted walk reads it from the live task right after the
// call (0x000110FC: FLD [ESI+0x10], ESI the task, not the copy the draw was handed).
constexpr uint32_t kSortDepth = 0x10;
// The passes 0x000110A0 draws in two walks (TEST EBX,0x1110 at 0x000110A9); the others in one, with the moved draw of argument [6].
constexpr uint32_t kSortedPasses = 0x1110;
// The moved draw's flags: 0x000125E0 passes 0x00080000 as [6] for a view without the mirror (0x00012604), the mirror's walks pass 0.
constexpr uint32_t kMovedFlags = 0x00080000;

// The E class's records (reverse_classes.h): the array at the object's +0x44, its count at +0x48, 0x1E0 bytes a record, and the fields
// its draw's argument-1 path reads before it stores the four words.
constexpr uint32_t kRecordArray = 0x44, kRecordCount = 0x48, kRecordBytes = 0x1E0;
constexpr uint32_t kRecordRegion = 0x6C, kRecordState = 0x144, kRecordViewed = 0x8C;
constexpr uint32_t kRecordTranslate = 0xA8, kRecordRotate = 0xB4, kRecordScale = 0xC0;
constexpr uint32_t kRecordStateNotDrawn = 10;   // 0x000B2D80: CMP ECX,0xA
constexpr size_t kRecordWords = 4;              // +0x74, +0x78, +0x138, +0x13C

struct Visit {
    uint32_t object, copy;                       // the task, and what its draw is handed (its copy, or itself)
    uint32_t before[kCheckedWords], after[kCheckedWords];   // the call's words and matrix before and after the pre-walk's call
    std::vector<uint32_t> records;               // a records class: each record's four words before, then after (eight a record)
};
struct ClassState {
    Function inner = nullptr;                    // what the draw slot held (the object snapshot's wrapper, or the translation)
    std::vector<Visit> visits;                   // the current viewport pass's pre-walk calls, in order
    size_t next = 0;                             // the one the pass's next call should be
    bool called_in_job = false;                  // a pre-walk of this job called the class (the gate opened on it)
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> job_words;   // object -> its last pre-walk stores in the job
};
struct State {
    const ReverseClass* classes = nullptr;
    size_t count = 0;
    EarlyVisibilityLayout layout;
    ClassState cls[kReverseClassCount];
    xmem::GuestAddr scratch = 0;
    EarlyVisibilityCounts counts;
    bool installed = false;
    bool audit = false;
};
State g;

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

// The kCheckedWords of a call class: the five words, then the matrix (zeros for a class whose call stores none).
void read_words(uint32_t base, const VisibilityCall& v, uint32_t* out) {
    for (size_t k = 0; k < kWords; ++k) out[k] = load32(base + v.words[k]);
    for (size_t k = 0; k < kMatrixWords; ++k) out[kWords + k] = v.matrix ? load32(base + v.matrix + 4 * uint32_t(k)) : 0;
}
void write_words(uint32_t base, const VisibilityCall& v, const uint32_t* in) {
    for (size_t k = 0; k < kWords; ++k) store32(base + v.words[k], in[k]);
    if (v.matrix)
        for (size_t k = 0; k < kMatrixWords; ++k) store32(base + v.matrix + 4 * uint32_t(k), in[kWords + k]);
}
void read_record_words(uint32_t record, const VisibilityCall& v, uint32_t* out) {
    for (size_t k = 0; k < kRecordWords; ++k) out[k] = load32(record + v.words[k]);
}
void write_record_words(uint32_t record, const VisibilityCall& v, const uint32_t* in) {
    for (size_t k = 0; k < kRecordWords; ++k) store32(record + v.words[k], in[k]);
}

// 0x0006AC10: whether region `index` is seen (a negative index never is).
bool region_seen(int32_t index) {
    return index >= 0 && (load32(g.layout.region_bits + 4 * uint32_t(index >> 5)) & (1u << (uint32_t(index) & 31))) != 0;
}

// One record of the E draw's argument-1 path (0x000B2D40..0x000B2E6C), without its rendering: the four words it stores, from `before`.
// The record's push, translate_by(+0xA8), rotate_xyz(+0xB4), scale_by(+0xC0), 0x000B9B50 into +0x138 and +0x13C, and pop, as 0x000B2DF9..
// 0x000B2E41 and 0x000B2F12 make them (the rendering between them pushes and pops its own).
void record_visibility(uint32_t record, const uint32_t* before, uint32_t* after) {
    std::memcpy(after, before, kRecordWords * 4);
    if (load32(record) == 0) return;   // 0x000B2D43..0x000B2D4A: a record not in use
    const int32_t region = int32_t(load32(record + kRecordRegion));
    if (region == -1 || !region_seen(region)) return;   // 0x000B2D50..0x000B2D69
    after[0] = 1;                                         // 0x000B2D72: +0x74
    if (load32(record + kRecordState) == kRecordStateNotDrawn) return;
    game::matrix::push();
    game::matrix::translate_by(xmem::host<const game::matrix::Vector3>(record + kRecordTranslate));
    game::matrix::rotate_xyz(xmem::host<const int32_t>(record + kRecordRotate));
    game::matrix::scale_by(xmem::host<const game::matrix::Vector3>(record + kRecordScale));
    float depth = 0;
    std::memcpy(&depth, &before[3], 4);
    const uint32_t view_class = g.layout.classify_view_depth(load32(record + kRecordViewed), &depth);
    after[2] = view_class;               // 0x000B2E49: +0x138
    std::memcpy(&after[3], &depth, 4);   // 0x000B9B50's stores through its second argument: +0x13C
    if (view_class == 0 || view_class == 1) after[1] = 1;   // 0x000B2E60..0x000B2E6C: +0x78
    game::matrix::pop();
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

// A later viewport pass of the job that calls a class whose gate the first one opened: the update read the first pass's words.
void note_job_words(ClassState& s, uint32_t object, std::vector<uint32_t> stored, bool earlier_view) {
    auto it = s.job_words.begin();
    while (it != s.job_words.end() && it->first != object) ++it;
    if (earlier_view && (it == s.job_words.end() || it->second != stored)) ++g.counts.later_views;
    if (it == s.job_words.end()) s.job_words.emplace_back(object, std::move(stored));
    else it->second = std::move(stored);
}

// One task of the pre-walk: the matrix pushed and popped around the call, as the walks do for a task they draw (0x000110E6..0x00011133,
// 0x000111CB..0x00011206).
// Returns whether the draw works on a copy of the task (and of its records): if not (the copies are off, the arena was full, the records
// too large), the class's update methods must not run beside its pass, which then stores into the live object.
bool prewalk_call(Cpu& w, uint32_t task, size_t k, bool earlier_view) {
    const VisibilityCall& v = g.classes[k].visibility;
    ClassState& s = g.cls[k];
    Visit visit{task, object_snapshot_copy_of(task), {}, {}, {}};
    const bool copied = visit.copy != task && (!v.records || load32(visit.copy + kRecordArray) != load32(task + kRecordArray));
    game::matrix::push();
    std::vector<uint32_t> stored;
    if (v.records) {
        const uint32_t base = load32(visit.copy + kRecordArray), count = load32(visit.copy + kRecordCount);
        visit.records.resize(size_t(count) * 2 * kRecordWords);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t record = base + i * kRecordBytes;
            uint32_t* before = &visit.records[size_t(i) * 2 * kRecordWords];
            uint32_t* after = before + kRecordWords;
            read_record_words(record, v, before);
            record_visibility(record, before, after);
            write_record_words(record, v, after);
            stored.insert(stored.end(), after, after + kRecordWords);
        }
    } else {
        read_words(visit.copy, v, visit.before);
        call_draw(w, s.inner, task, v.argument);
        read_words(visit.copy, v, visit.after);
        stored.assign(visit.after, visit.after + kCheckedWords);
    }
    game::matrix::pop();
    note_job_words(s, task, std::move(stored), earlier_view);
    s.visits.push_back(std::move(visit));
    ++g.counts.calls;
    if (!copied) ++g.counts.uncopied;
    return copied;
}

// One walk over the run list with 0x000110A0's tests (task_walk.h, 0x000110D0..0x000110E4 and 0x000111B1..0x000111C9): the task's flags
// meet the class's pass, its +0xC the view's mask, and it has every required flag; then, unless it has a skip flag, the draw the walk would
// call is the class's. In a pass of one walk a task with a moved flag is drawn twice, first under translate_by(+0x18).
void prewalk(Cpu& w, uint32_t head, uint32_t required, uint32_t mask, uint32_t skip, uint32_t moved, uint32_t& called, uint32_t& uncopied,
             uint32_t earlier) {
    for (uint32_t task = head; task != 0; task = load32(task + kTaskNext)) {
        const uint32_t flags = load32(task + kTaskFlags);
        if ((flags & required) != required || (flags & skip) != 0) continue;
        uint32_t draw = 0;   // read once a task passes a class's flag tests
        for (size_t k = 0; k < g.count; ++k) {
            const ReverseClass& rc = g.classes[k];
            if (!g.cls[k].inner || (flags & rc.draw_pass) == 0 || (load32(task + kTaskMask) & mask) == 0) continue;
            if (!draw) draw = load32(load32(task) + kDrawSlot);
            if (draw != rc.visibility.draw) continue;
            const bool earlier_view = (earlier >> k) & 1u;
            bool copied = true;
            if ((rc.draw_pass & kSortedPasses) == 0 && (flags & moved) != 0) {
                game::matrix::push();
                game::matrix::translate_by(xmem::host<const game::matrix::Vector3>(task + kTaskMove));
                copied = prewalk_call(w, task, k, earlier_view);
                game::matrix::pop();
            }
            copied = prewalk_call(w, task, k, earlier_view) && copied;
            called |= 1u << k;
            if (!copied) uncopied |= 1u << k;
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
    uint32_t words[kCheckedWords];
    read_words(g.scratch, v, words);
    ++g.counts.checked;
    if (std::memcmp(words, visit.after, sizeof words) != 0) {
        ++g.counts.differed;
        write_words(visit.copy, v, words);   // the rest of the pass draws what its own call found
    }
}

// After a call class's visibility call on a copy: the sort depth into the live task, where the walk reads it (kSortDepth). The serial draw
// stores it into the task itself; the gate's merge stores the same word later (and counts it a conflict, the live word no longer the copy's
// pristine one).
void sort_depth_to_task(uint32_t task) {
    const uint32_t copy = object_snapshot_copy_of(task);
    if (copy != task) store32(task + kSortDepth, load32(copy + kSortDepth));
}

// The pass's own call of a records class (it renders too, so it is made, on the object as it comes): before it, each record's four words
// are computed again from the state the pass sees and compared with the pre-walk's; after it, the words the call stored are compared with
// them too. In the audit (JSRF_EARLY_VISIBILITY_AUDIT, the gate not opened early) the records get their words from before the pre-walk
// first, so that the call's own stores are the draw's answer to the native computation.
void check_records(Cpu& c, size_t k, const Visit& visit) {
    const VisibilityCall& v = g.classes[k].visibility;
    const uint32_t base = load32(visit.copy + kRecordArray);
    const size_t count = visit.records.size() / (2 * kRecordWords);
    bool differed = false;
    // The computation calls guest code (0x000B9B50 asks the device), which runs on the thread's registers: the pass's call needs them back.
    const Cpu saved = c;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t* before = &visit.records[i * 2 * kRecordWords];
        uint32_t now[kRecordWords];
        record_visibility(base + uint32_t(i) * kRecordBytes, before, now);
        if (std::memcmp(now, before + kRecordWords, sizeof now) != 0) differed = true;
        if (g.audit) write_record_words(base + uint32_t(i) * kRecordBytes, v, before);
    }
    c = saved;
    g.cls[k].inner(c);
    for (size_t i = 0; i < count; ++i) {
        uint32_t stored[kRecordWords];
        read_record_words(base + uint32_t(i) * kRecordBytes, v, stored);
        if (std::memcmp(stored, &visit.records[i * 2 * kRecordWords + kRecordWords], sizeof stored) != 0) differed = true;
    }
    ++g.counts.checked;
    if (differed) ++g.counts.differed;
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
                if (v.records) {
                    check_records(c, K, visit);
                } else {
                    check(c, K, visit);
                    sort_depth_to_task(visit.object);
                }
                return;
            }
            ++g.counts.out_of_order;
        } else {
            ++g.counts.unmatched;
        }
    } else if (argument == v.argument) {
        ++g.counts.unwalked[K];
    }
    const uint32_t task = c.ecx;
    s.inner(c);
    if (argument == v.argument && !v.records) sort_depth_to_task(task);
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

uint32_t game_classify_view_depth(uint32_t viewed, float* depth) {
    return game::objects::classify_view_depth(xmem::host<const game::objects::ViewedObject>(viewed), depth);
}

bool install_early_visibility(const ReverseClass* classes, size_t count, std::string& error, const EarlyVisibilityLayout& layout,
                              bool audit) {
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
    g.audit = audit;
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
    bool other_walk = false;
    for (uint32_t mode : g.layout.walk_modes) other_walk = other_walk || load32(game + mode) != 0;
    const uint32_t head = load32(game + g.layout.run_list);
    if (other_walk || head == 0) {
        ++g.counts.skipped;
        for (size_t k = 0; k < g.count; ++k) close_view(g.cls[k]);   // this pass's calls are not the last pre-walk's
        return 0;
    }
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
    uint32_t called = 0, uncopied = 0;
    prewalk(at_entry, head, required, mask, 0, mirrored ? 0 : kMovedFlags, called, uncopied, earlier);
    if (mirrored) {
        // 0x000130B8..0x00013148: push, translate_by(view + 0x18), the walk that skips flag 0x00200000, pop.
        game::matrix::push();
        game::matrix::translate_by(xmem::host<const game::matrix::Vector3>(view + g.layout.mirror));
        prewalk(at_entry, head, required, mask, kMirrorSkip, 0, called, uncopied, earlier);
        game::matrix::pop();
    }
    at_entry = saved;
    for (size_t k = 0; k < g.count; ++k)
        if ((called >> k) & 1u) g.cls[k].called_in_job = true;
    return called & ~uncopied;   // a class with an object drawn live keeps its gate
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

bool early_visibility_audit() {
    return g.audit;
}

void clear_early_visibility() {
    g.~State();
    new (&g) State();
}

}  // namespace native
