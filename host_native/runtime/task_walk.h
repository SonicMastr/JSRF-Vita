#pragma once
// The native task-tree walks (plan M18 T6.5, spec M18-D8): hand-written bodies for three functions of the task system
// (game/src/task/task.h) that run every tick, written over a call policy so the tests can run them with a fake one.
//
// - draw_walk, 0x000110A0 (372 bytes; thiscall, RET 0x1C): the draw phase's walk over one run list (ECX: its first
//   task; next task at +0x34). It does not recurse. Seven stack arguments: a flags mask the task's flags (+4) must
//   meet, the draw method's argument for the first walk and for the sorted walk, flags the task's flags must all have,
//   a mask its +0xC must meet, a mask that skips the draw, and a mask that adds a second draw moved by +0x18. With
//   none of the first argument's bits 0x1110 it draws each task that passes in run-list order: push the matrix, the
//   task's +0xC method, pop. With one of them it draws in two passes: the first draws each task, stores a sort key at
//   +0x14 from the float at +0x10 and appends the task to the manager's sort list; the list is sorted by key,
//   descending (0x000131A0), and the second pass draws each task again from the sorted list (next task at +0x40).
// - update_walk, 0x00011070 (47 bytes; thiscall with no stack argument, bare RET): the update phase's walk over a
//   sibling list (ECX: its first task; next sibling at +0x30) and, depth first, each task's children (first child at
//   +0x28): load the identity matrix and run the task's +4 method, for each task that is not killed (flags bit 31).
// - late_update_walk, 0x00011D00 (157 bytes; thiscall with no stack argument, bare RET): the walk that ends the update
//   phase. For a task killed before it it deletes the task's children (their descendants through 0x00011B90 first)
//   and the task itself, through the deleting destructor (vtable +0, argument 1); for one that is not it loads the
//   identity matrix, runs the task's +8 method, and then deletes the task's children and the task when that method
//   killed it, or walks its children otherwise. The next sibling is read before the task is deleted.
//
// Only update_walk and late_update_walk recurse, each through its own slot (a translated call reads the slot at each
// call, and so do these). Each body follows its original instruction by instruction in the original's registers (the
// Cpu's, which every callee sees): the same guest stack bytes (every saved register, argument and return address the
// original pushes), the same registers at every call and at the return, the same stores of guest memory in the same
// order, and every load a call could change made after that call (a task's method may change the tree, its run list or
// the sort list). Two of the draw walk's loads move: it reads a run-list task's next task before the task's tests, not
// after them (detail::next_on_run_list says why it is the same dword), and the stack arguments its tests read once
// between calls rather than at every test (no store comes between). Its skipped tasks' registers stay in locals and
// reach the Cpu before every call and at the end, as the translation keeps them. Local TEST/CMP/FCOM flags are never
// published to the Cpu, as the translation publishes none of these functions'; whatever a callee changes in the Cpu
// stays. The x87 compare of draw_walk reads its operands through the translation's own helpers (game/recomp/ops.h),
// which set the sticky flags as it does.
//
// Precondition: no write observer (game::recomp::g_write_hook is null) for the whole call: the bodies write guest
// memory directly (DirectMemory, as a native translation does). The installer checks it at startup
// (task_walk_install.h).
//
// The call policy:
//   Calls::direct<Target, Return>(c)  pushes Return and runs the decompiled row at Target (matrix::push 0x001BA9C0,
//                                     matrix::pop 0x001BAA50, matrix::translate_by 0x001BAAA0,
//                                     matrix::load_identity 0x001BA8A0, task::clear_sort_list 0x000129D0,
//                                     task::first_sorted 0x000129F0, task::append_sorted 0x00012A00,
//                                     task::sort_descending 0x000131A0);
//   Calls::slot<Target, Return>(c)    pushes Return and runs whatever Target's slot holds now (0x00011070,
//                                     the five late walks, 0x00011B90);
//   Calls::indirect(c, Return, Cell)  reads the target from the dword at guest address Cell, pushes Return and calls
//                                     it: x86 CALL reads its operand before the push, as the generated macro does
//                                     since M18 T5.3 (a cell that aliases the return slot reads its old dword);
//   Calls::deleting(c)                a late walk is about to delete a killed task (spec M19-D4): host work only,
//                                     no guest-visible change;
//   Calls::split(c)                   the update walk is about to update a task (spec M25-D3): true when it ran a split
//                                     run of siblings from there (split_updates.h), false (nothing done) otherwise.
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>

#include <cstdint>

#if defined(_MSC_VER)
#define JSRF_TASK_WALK_INLINE __forceinline
#else
#define JSRF_TASK_WALK_INLINE inline __attribute__((always_inline))
#endif

namespace native::task_walk {

constexpr uint32_t kDrawWalk = 0x000110A0;
constexpr uint32_t kUpdateWalk = 0x00011070;
constexpr uint32_t kLateUpdateWalk = 0x00011D00;
constexpr uint32_t kDeleteChildren = 0x00011B90;   // a translation: it calls each task's deleting destructor

// The five late walks (spec M19-D4). The tick 0x000123E0 calls one of them each tick (CALLs at 0x00012516..0x00012547,
// chosen by the manager's +0x40..+0x4C). They are the same 157 bytes, instruction for instruction and length for
// length, except the late method's vtable offset (FF 50 xx) and the walk each recurses into, itself; so each return
// address is the walk's own address plus the 0x00011D00 walk's offset of it.
constexpr uint32_t kLateWalks[] = {0x00011D00, 0x00011DA0, 0x00011E40, 0x00011EE0, 0x00011F80};
constexpr uint32_t kLateMethods[] = {0x08, 0x14, 0x20, 0x2C, 0x38};

namespace detail {
// An address inside the 0x00011D00 walk, moved into the late walk at `self`.
constexpr uint32_t in_late_walk(uint32_t self, uint32_t original) {
    return self + (original - kLateUpdateWalk);
}

// PUSH and POP of a dword on the guest stack.
JSRF_TASK_WALK_INLINE void push(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem, uint32_t value) {
    c.esp -= 4;
    mem.store32(c.esp, value);
}
JSRF_TASK_WALK_INLINE uint32_t pop(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem) {
    const uint32_t value = mem.load32(c.esp);
    c.esp += 4;
    return value;
}
// The draw walk's next task on the run list (+0x34), read when the walk reaches a task rather than after its tests as
// the original reads it (MOV ESI,[ESI+0x34] at 0x00011133 and 0x00011206). A task that fails a test makes no call and
// no store before that read, so the dword is the same; the walk reads a drawn task's next again after its calls. The
// draw walk visits about 12,400 tasks a tick in the stage and draws about 1,360 of them (plan M18 T6.5, the PC count),
// so its time is mostly these dependent loads: read first, the link's line (+0x34) and the flags' (+4, +0xC), two
// cache lines on the Cortex-A9, are requested together, whatever the core makes of the tests between them.
JSRF_TASK_WALK_INLINE uint32_t next_on_run_list(const game::recomp::DirectMemory& mem, uint32_t task) {
    return mem.load32(task + 0x34);
}
}  // namespace detail

namespace detail {
// 110E6..11133, one drawn task of the sorted walk's first pass (ESI): push, and unless its flags have one of the skip
// flags (read after the push) its draw with argument [1], its sort key and its place on the sort list; then pop.
template <class Calls>
JSRF_TASK_WALK_INLINE void draw_and_append(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem) {
    using namespace game::recomp;
    Calls::template direct<0x001BA9C0, 0x000110EB>(c);   // matrix::push
    // 110EB: TEST [ESI+4],EBP; JNE 1112E.
    if ((mem.load32(c.esi + 4) & c.ebp) == 0) {
        // 110F0..110F9: MOV EAX,[ESP+0x18]; MOV EDX,[ESI]; PUSH EAX; MOV ECX,ESI; CALL [EDX+0xC].
        c.eax = mem.load32(c.esp + 0x18);   // [1]
        c.edx = mem.load32(c.esi);
        push(c, mem, c.eax);
        c.ecx = c.esi;
        Calls::indirect(c, 0x000110FC, c.edx + 0xC);
        // 110FC..11107: FLD [ESI+0x10]; FCOMP [0x001C43D0] (0.0f); FNSTSW AX; TEST AH,1. C0 is set for a value below
        // 0 and for an unordered compare (a NaN), which take the negated bits.
        const double value = x87_f32(c, mem.load32(c.esi + 0x10));
        const uint16_t conditions = x87_compare(value, x87_f32(c, mem.load32(0x001C43D0)));
        c.eax = (c.eax & 0xFFFF0000u) | x87_status_word(conditions, 0, c.x87_status);
        if ((c.eax & 0x0100u) != 0) {
            // 1111A..1111F: MOV EDX,[ESI+0x10]; NEG EDX; MOV [ESI+0x14],EDX.
            c.edx = 0u - mem.load32(c.esi + 0x10);
            mem.store32(c.esi + 0x14, c.edx);
        } else {
            // 1110C..11115: MOV ECX,[ESI+0x10]; OR ECX,0x80000000; MOV [ESI+0x14],ECX.
            c.ecx = mem.load32(c.esi + 0x10) | 0x80000000u;
            mem.store32(c.esi + 0x14, c.ecx);
        }
        // 11122..11129: MOV ECX,[0x0022FCE0]; PUSH ESI; CALL 0x00012A00 (append it to the sort list).
        c.ecx = mem.load32(0x0022FCE0);
        push(c, mem, c.esi);
        Calls::template direct<0x00012A00, 0x0001112E>(c);
    }
    Calls::template direct<0x001BAA50, 0x00011133>(c);   // 1112E: matrix::pop
}

// 111CB..11206, one drawn task of the unsorted walk (ESI): push, and unless its flags have one of the skip flags, the
// moved draw when they have one of [6]'s, then its draw with argument [1] (EDI); then pop.
template <class Calls>
JSRF_TASK_WALK_INLINE void draw_unsorted(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem) {
    Calls::template direct<0x001BA9C0, 0x000111D0>(c);   // matrix::push
    c.eax = mem.load32(c.esi + 4);
    if ((c.ebp & c.eax) == 0) {
        c.ecx = mem.load32(c.esp + 0x2C);   // [6]
        if ((c.ecx & c.eax) != 0) {
            // 111DF..111F4: push, translate_by(ESI+0x18), the +0xC method (MOV EDX,[ESI]; PUSH EDI; MOV ECX,ESI;
            // CALL [EDX+0xC]), pop.
            Calls::template direct<0x001BA9C0, 0x000111E4>(c);
            c.ecx = c.esi + 0x18;
            Calls::template direct<0x001BAAA0, 0x000111EC>(c);
            c.edx = mem.load32(c.esi);
            push(c, mem, c.edi);
            c.ecx = c.esi;
            Calls::indirect(c, 0x000111F4, c.edx + 0xC);
            Calls::template direct<0x001BAA50, 0x000111F9>(c);
        }
        // 111F9..111FE: MOV EAX,[ESI]; PUSH EDI; MOV ECX,ESI; CALL [EAX+0xC] (3 bytes, at 0x111FE), which returns to
        // 0x11201, matrix::pop's call below.
        c.eax = mem.load32(c.esi);
        push(c, mem, c.edi);
        c.ecx = c.esi;
        Calls::indirect(c, 0x00011201, c.eax + 0xC);
    }
    Calls::template direct<0x001BAA50, 0x00011206>(c);   // 11201: matrix::pop
}
}  // namespace detail

// 0x000110A0. ECX: the run list's first task. Stack, after the return address: [0] the flags mask (EBX), [1] the first
// walk's draw argument, [2] the sorted walk's draw argument, [3] the flags every drawn task has, [4] the mask its +0xC
// meets, [5] the flags that skip its draw, [6] the flags that add the moved draw.
template <class Calls>
void draw_walk(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    const DirectMemory mem;
    using detail::pop;
    using detail::push;

    // 110A0..110B0: PUSH EBX; MOV EBX,[ESP+8]; TEST EBX,0x1110; PUSH EBP; PUSH ESI; PUSH EDI; MOV ESI,ECX; JE 111A1.
    // From here ESP is the entry's minus 0x10, so the arguments are at [ESP+0x14] (the first) to [ESP+0x2C].
    push(c, mem, c.ebx);
    c.ebx = mem.load32(c.esp + 8);
    const bool sorted = (c.ebx & 0x1110) != 0;
    push(c, mem, c.ebp);
    push(c, mem, c.esi);
    push(c, mem, c.edi);
    c.esi = c.ecx;

    if (sorted) {
        // 110B6..110BC: empty the manager's sort list.
        c.ecx = mem.load32(0x0022FCE0);
        Calls::template direct<0x000129D0, 0x000110C1>(c);
        if (c.esi != 0) {
            c.ebp = mem.load32(c.esp + 0x28);   // [5] the flags that skip the draw
            c.edi = mem.load32(c.esp + 0x20);   // [3] the flags every drawn task has
            // The skipped tasks' work in locals: the task in hand (ESI), EAX and ECX as the tests leave them, the
            // walk's EBX and EDI, and argument [4]. They go to the Cpu before a drawn task's calls, come back from it
            // after them (a callee may change any of them, the stack argument included), and go to it after the last
            // task, when ESI is 0, as the original's last MOV ESI,[ESI+0x34] leaves it (the sort's call sees it).
            uint32_t task = c.esi, eax = c.eax, ecx = c.ecx, ebx = c.ebx, edi = c.edi;
            uint32_t mask = mem.load32(c.esp + 0x24);   // [4]
            do {
                uint32_t next = detail::next_on_run_list(mem, task);
                // 110D0..110E4: the three tests. EAX keeps the task's flags, then those ANDed with EDI; ECX the
                // +0xC mask: both reach the next call's registers or the return.
                eax = mem.load32(task + 4);
                bool drawn = (ebx & eax) != 0;
                if (drawn) {
                    ecx = mask;
                    drawn = (mem.load32(task + 0xC) & ecx) != 0;
                }
                if (drawn) {
                    eax &= edi;
                    drawn = eax == edi;
                }
                if (drawn) {
                    c.eax = eax;
                    c.ecx = ecx;
                    c.esi = task;
                    detail::draw_and_append<Calls>(c, mem);
                    next = mem.load32(c.esi + 0x34);   // 11133: after the calls, which may change the run list
                    eax = c.eax;
                    ecx = c.ecx;
                    ebx = c.ebx;
                    edi = c.edi;
                    mask = mem.load32(c.esp + 0x24);
                }
                task = next;
            } while (task != 0);   // 11136..11138
            c.eax = eax;
            c.ecx = ecx;
            c.esi = 0;
        }
        // 1113A..11150: sort the list, then walk it from its head.
        c.ecx = mem.load32(0x0022FCE0);
        Calls::template direct<0x000131A0, 0x00011145>(c);
        c.ecx = mem.load32(0x0022FCE0);
        Calls::template direct<0x000129F0, 0x00011150>(c);
        c.esi = c.eax;
        if (c.esi != 0) {
            c.ebx = mem.load32(c.esp + 0x2C);   // [6] the flags that add the moved draw
            c.edi = mem.load32(c.esp + 0x1C);   // [2] the sorted walk's draw argument
            do {
                Calls::template direct<0x001BA9C0, 0x00011167>(c);   // 11162: matrix::push
                if ((mem.load32(c.esi + 4) & c.ebx) != 0) {
                    // 1116C..11181: a second draw, moved by the vector at +0x18: push, translate_by(ESI+0x18), the
                    // +0xC method (MOV EAX,[ESI]; PUSH EDI; MOV ECX,ESI; CALL [EAX+0xC]), pop.
                    Calls::template direct<0x001BA9C0, 0x00011171>(c);
                    c.ecx = c.esi + 0x18;
                    Calls::template direct<0x001BAAA0, 0x00011179>(c);
                    c.eax = mem.load32(c.esi);
                    push(c, mem, c.edi);
                    c.ecx = c.esi;
                    Calls::indirect(c, 0x00011181, c.eax + 0xC);
                    Calls::template direct<0x001BAA50, 0x00011186>(c);
                }
                // 11186..1118E: MOV EDX,[ESI]; PUSH EDI; MOV ECX,ESI; CALL [EDX+0xC]; then 1118E: matrix::pop.
                c.edx = mem.load32(c.esi);
                push(c, mem, c.edi);
                c.ecx = c.esi;
                Calls::indirect(c, 0x0001118E, c.edx + 0xC);
                Calls::template direct<0x001BAA50, 0x00011193>(c);
            } while ((c.esi = mem.load32(c.esi + 0x40)) != 0);   // 11193..11198: the next task on the sort list
        }
    } else if (c.esi != 0) {
        // 111A5..111AD: the unsorted walk's arguments.
        c.ebp = mem.load32(c.esp + 0x28);   // [5] the flags that skip the draw
        c.ebx = mem.load32(c.esp + 0x20);   // [3] the flags every drawn task has
        c.edi = mem.load32(c.esp + 0x18);   // [1] the draw argument
        // As in the sorted walk's first pass: the skipped tasks' work in locals, with EDX and arguments [0] and [4].
        uint32_t task = c.esi, eax = c.eax, ecx = c.ecx, edx = c.edx, ebx = c.ebx;
        uint32_t flags_mask = mem.load32(c.esp + 0x14), mask = mem.load32(c.esp + 0x24);   // [0], [4]
        do {
            uint32_t next = detail::next_on_run_list(mem, task);
            // 111B1..111C9: the three tests; EAX, ECX and EDX keep what they load (the return may pass them on).
            eax = mem.load32(task + 4);
            ecx = flags_mask;
            bool drawn = (ecx & eax) != 0;
            if (drawn) {
                edx = mask;
                drawn = (mem.load32(task + 0xC) & edx) != 0;
            }
            if (drawn) {
                eax &= ebx;
                drawn = eax == ebx;
            }
            if (drawn) {
                c.eax = eax;
                c.ecx = ecx;
                c.edx = edx;
                c.esi = task;
                detail::draw_unsorted<Calls>(c, mem);
                next = mem.load32(c.esi + 0x34);   // 11206: after the calls, which may change the run list
                eax = c.eax;
                ecx = c.ecx;
                edx = c.edx;
                ebx = c.ebx;
                flags_mask = mem.load32(c.esp + 0x14);
                mask = mem.load32(c.esp + 0x24);
            }
            task = next;
        } while (task != 0);   // 11209..1120B
        c.eax = eax;
        c.ecx = ecx;
        c.edx = edx;
        c.esi = 0;
    }
    // 1119A..1119E and 1120D..11211 (the same): POP EDI; POP ESI; POP EBP; POP EBX; RET 0x1C.
    c.edi = pop(c, mem);
    c.esi = pop(c, mem);
    c.ebp = pop(c, mem);
    c.ebx = pop(c, mem);
    c.returns_float = 0;
    c.esp += 4 + 0x1C;
}

// 0x00011070's update of one task that is not killed (ESI the task, EAX its flags): 11077..11091. Spec M25's split runs
// it for each task of a split run's halves (split_updates.h), on whichever thread runs the half.
template <class Calls>
JSRF_TASK_WALK_INLINE void update_task(game::recomp::Cpu& c) {
    const game::recomp::DirectMemory mem;
    Calls::template direct<0x001BA8A0, 0x00011083>(c);   // matrix::load_identity
    // 11083..11087: MOV EAX,[ESI]; MOV ECX,ESI; CALL [EAX+4]: the update method.
    c.eax = mem.load32(c.esi);
    c.ecx = c.esi;
    Calls::indirect(c, 0x0001108A, c.eax + 4);
    // 1108A..11091: MOV ECX,[ESI+0x28]; TEST ECX,ECX; JE 11096; CALL 0x00011070: the children, read after the method,
    // through this function's own slot.
    c.ecx = mem.load32(c.esi + 0x28);
    if (c.ecx != 0) Calls::template slot<kUpdateWalk, 0x00011096>(c);
}

// 0x00011070. ECX: the first task of a sibling list.
template <class Calls>
void update_walk(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    const DirectMemory mem;
    using detail::pop;
    using detail::push;

    // 11070..11075: PUSH ESI; MOV ESI,ECX; TEST ESI,ESI; JE 1109D.
    push(c, mem, c.esi);
    c.esi = c.ecx;
    if (c.esi != 0) {
        do {
            // 11077..1107C: MOV EAX,[ESI+4]; TEST EAX,EAX; JS 11096: a killed task (bit 31) and its children are
            // skipped. EAX keeps the flags.
            c.eax = mem.load32(c.esi + 4);
            if ((c.eax & 0x80000000u) != 0) continue;
            // Spec M25-D3: a run of siblings starting here may be split over two cores. Calls::split then leaves the
            // Cpu as this loop leaves it after the run's last task (ESI that task), whose next sibling it reads next.
            if (Calls::split(c)) continue;
            update_task<Calls>(c);
        } while ((c.esi = mem.load32(c.esi + 0x30)) != 0);   // 11096..1109B: the next sibling
    }
    // 1109D..1109E: POP ESI; RET.
    c.esi = pop(c, mem);
    c.returns_float = 0;
    c.esp += 4;
}

// 0x00011D00 (Self 0x00011D00, Method 8) and the four other late walks (kLateWalks, kLateMethods). ECX: the first task
// of a sibling list. Calls::deleting(c) runs before the first deletion of each killed task (before 0x00011B90 or the
// destructors): spec M19-D4's join, a host call that changes no guest state.
template <class Calls, uint32_t Self = kLateUpdateWalk, uint32_t Method = 0x08>
void late_update_walk(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    const DirectMemory mem;
    using detail::pop;
    using detail::push;

    // 11D00..11D09: PUSH ECX (a local: the next sibling, below); PUSH EBP; MOV EBP,ECX; TEST EBP,EBP; PUSH EDI;
    // MOV EDI,EBP; JE 11D99. EBP keeps the list's first task for the whole walk: 0x00011B90 is called with it in ECX.
    push(c, mem, c.ecx);
    push(c, mem, c.ebp);
    c.ebp = c.ecx;
    push(c, mem, c.edi);
    c.edi = c.ebp;
    if (c.ebp != 0) {
        // 11D0F..11D10: PUSH EBX; PUSH ESI. From here [ESP+0x10] is the local the first PUSH made.
        push(c, mem, c.ebx);
        push(c, mem, c.esi);
        do {
            // 11D11..11D22: MOV EAX,[EDI+4]; MOV EBX,[EDI+0x30]; MOV ESI,0x80000000; TEST ESI,EAX;
            // MOV [ESP+0x10],EBX; JE 11D5E. The next sibling is read before anything can delete this task.
            c.eax = mem.load32(c.edi + 4);
            c.ebx = mem.load32(c.edi + 0x30);
            c.esi = 0x80000000u;
            const bool killed = (c.esi & c.eax) != 0;
            mem.store32(c.esp + 0x10, c.ebx);
            if (killed) {
                Calls::deleting(c);
                // 11D24..11D29: MOV ESI,[EDI+0x28]; TEST ESI,ESI; JE 11D54: delete each child, its own children
                // first (11D30..11D4E), each child's next sibling read before it is deleted.
                c.esi = mem.load32(c.edi + 0x28);
                if (c.esi != 0) {
                    do {
                        c.eax = mem.load32(c.esi + 0x28);
                        c.ebx = mem.load32(c.esi + 0x30);
                        if (c.eax != 0) {
                            // 11D3A..11D3D: PUSH EAX; MOV ECX,EBP; CALL 0x00011B90 (delete the grandchildren).
                            push(c, mem, c.eax);
                            c.ecx = c.ebp;
                            Calls::template slot<kDeleteChildren, detail::in_late_walk(Self, 0x00011D42)>(c);
                        }
                        // 11D42..11D48: MOV EAX,[ESI]; PUSH 1; MOV ECX,ESI; CALL [EAX]: the deleting destructor.
                        c.eax = mem.load32(c.esi);
                        push(c, mem, 1);
                        c.ecx = c.esi;
                        Calls::indirect(c, detail::in_late_walk(Self, 0x00011D4A), c.eax);
                        // 11D4A..11D4E: TEST EBX,EBX; MOV ESI,EBX; JNE 11D30.
                        c.esi = c.ebx;
                    } while (c.esi != 0);
                    c.ebx = mem.load32(c.esp + 0x10);   // 11D50: the task's next sibling again
                }
                // 11D54..11D5A: MOV EDX,[EDI]; PUSH 1; MOV ECX,EDI; CALL [EDX]: delete the task.
                c.edx = mem.load32(c.edi);
                push(c, mem, 1);
                c.ecx = c.edi;
                Calls::indirect(c, detail::in_late_walk(Self, 0x00011D5C), c.edx);
            } else {
                // 11D5E: matrix::load_identity.
                Calls::template direct<0x001BA8A0, detail::in_late_walk(Self, 0x00011D63)>(c);
                // 11D63..11D67: MOV EAX,[EDI]; MOV ECX,EDI; CALL [EAX+Method]: the late update method.
                c.eax = mem.load32(c.edi);
                c.ecx = c.edi;
                Calls::indirect(c, detail::in_late_walk(Self, 0x00011D6A), c.eax + Method);
                // 11D6A..11D70: TEST [EDI+4],ESI; MOV ECX,[EDI+0x28]; JE 11D84. ESI is 0x80000000 unless the method
                // changed it; both reads come after the method, which may have killed the task.
                const bool killed_now = (mem.load32(c.edi + 4) & c.esi) != 0;
                c.ecx = mem.load32(c.edi + 0x28);
                if (killed_now) {
                    Calls::deleting(c);
                    // 11D72..11D80: PUSH ECX; MOV ECX,EBP; CALL 0x00011B90 (delete the children, null included);
                    // MOV EDX,[EDI]; PUSH 1; MOV ECX,EDI; CALL [EDX] (delete the task).
                    push(c, mem, c.ecx);
                    c.ecx = c.ebp;
                    Calls::template slot<kDeleteChildren, detail::in_late_walk(Self, 0x00011D7A)>(c);
                    c.edx = mem.load32(c.edi);
                    push(c, mem, 1);
                    c.ecx = c.edi;
                    Calls::indirect(c, detail::in_late_walk(Self, 0x00011D82), c.edx);
                } else if (c.ecx != 0) {
                    Calls::template slot<Self, detail::in_late_walk(Self, 0x00011D8D)>(c);   // 11D88: the children, ECX the first
                }
            }
            // 11D8D..11D91: TEST EBX,EBX; MOV EDI,EBX; JNE 11D11.
            c.edi = c.ebx;
        } while (c.ebx != 0);
        c.esi = pop(c, mem);
        c.ebx = pop(c, mem);
    }
    // 11D99..11D9C: POP EDI; POP EBP; POP ECX (the local: the last next sibling stored, or the entry's ECX); RET.
    c.edi = pop(c, mem);
    c.ebp = pop(c, mem);
    c.ecx = pop(c, mem);
    c.returns_float = 0;
    c.esp += 4;
}

}  // namespace native::task_walk
