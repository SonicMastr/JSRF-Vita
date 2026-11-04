// The native task-tree walks' bodies (host_native/runtime/task_walk.h, plan M18 T6.5), run with a fake call policy over
// hand-built task lists and trees. The fake records every call a walk makes (its kind, target, the return address it
// pushed, the registers and the stack argument) and returns as the originals do; the sort list's four helpers run the
// decompiled functions (game/src/task/sort_list.cpp), so the sorted pass walks a really sorted list. The expected
// sequences are worked by hand from the disassembly of 0x000110A0, 0x00011070 and 0x00011D00.
#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>
#include <task/task.h>
#include <task_walk.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

// Guest addresses of the fixture (hand-picked, inside the 3 MB buffer).
constexpr uint32_t kManager = 0x00100000;       // the task manager, at *(0x0022FCE0)
constexpr uint32_t kManagerPointer = 0x0022FCE0;
constexpr uint32_t kZero = 0x001C43D0;          // 0.0f, the draw walk's FCOMP operand
constexpr uint32_t kTasks = 0x00200000;         // task n at kTasks + n * 0x100
constexpr uint32_t kVtables = 0x00010000;       // task n's vtable at kVtables + n * 0x20
constexpr uint32_t kMethods = 0x00D00000;       // task n's method at vtable +4k is kMethods + n * 0x10 + k
constexpr uint32_t kEntryEsp = 0x002F0000;      // ESP at a walk's entry (the return address is there)
constexpr uint32_t kCallerReturn = 0x0BADCAFE;

uint32_t task(uint32_t n) { return kTasks + n * 0x100; }
uint32_t method(uint32_t n, uint32_t offset) { return kMethods + n * 0x10 + offset / 4; }
// The task whose method `target` is, and the method's vtable offset.
uint32_t task_of_method(uint32_t target) { return task((target - kMethods) / 0x10); }
uint32_t offset_of_method(uint32_t target) { return ((target - kMethods) % 0x10) * 4; }

enum class Kind { Direct, Slot, Indirect };
struct Event {
    Kind kind;
    uint32_t target;   // the helper's or slot's address, or the method's
    uint32_t ret;      // the return address on the stack at the call
    uint32_t eax, ecx, edx, ebx, esi, edi, ebp, esp;
    uint32_t arg;      // the dword above the return address
};
std::vector<Event> g_events;
int g_depth = 0;   // the matrix stack's depth: push +1, pop -1

Event event(Kind kind, uint32_t target, const Cpu& c) {
    return Event{kind,  target, load32(c.esp), c.eax, c.ecx, c.edx,
                 c.ebx, c.esi,  c.edi,         c.ebp, c.esp, load32(c.esp + 4)};
}

// What the methods do. A draw method (+0xC) leaves EAX = kDrawEax and pops its argument; an update (+4) or late update
// (+8) method may kill its task or give it a first child; a deleting destructor (+0) scribbles the task's next sibling
// (which the walk read before) and pops its argument.
constexpr uint32_t kDrawEax = 0x5A5A1234;
constexpr uint32_t kDrawEdx = 0x0D0D0D0D;
std::vector<uint32_t> g_kill_in_method;          // tasks whose +8 method kills them
uint32_t g_adopt_parent = 0, g_adopt_child = 0;  // the +4 method of g_adopt_parent makes g_adopt_child its first child
uint32_t g_relink_task = 0, g_relink_next = 0;    // the draw method of g_relink_task makes g_relink_next its run_next
std::vector<uint32_t> g_deleted;
int g_deleting = 0;   // Calls::deleting, spec M19-D4's join point
// Calls::split (spec M25-D3): at g_split_from it takes the run to g_split_to, leaving ESI there and EAX kSplitEax.
uint32_t g_split_from = 0, g_split_to = 0;
std::vector<uint32_t> g_split_offers;   // the tasks Calls::split was offered
constexpr uint32_t kSplitEax = 0x5D117E57;

struct FakeCalls;
void walk_update(Cpu& c);
void walk_late_update(Cpu& c);
void walk_late_update_14(Cpu& c);

struct FakeCalls {
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        c.esp -= 4;
        store32(c.esp, Return);
        g_events.push_back(event(Kind::Direct, Target, c));
        game::task::TaskManager* manager = xmem::host<game::task::TaskManager>(c.ecx);
        if constexpr (Target == 0x001BA9C0) ++g_depth;
        if constexpr (Target == 0x001BAA50) --g_depth;
        if constexpr (Target == 0x000129D0) game::task::clear_sort_list(manager);
        if constexpr (Target == 0x000131A0) game::task::sort_descending(manager);
        if constexpr (Target == 0x000129F0) c.eax = game::task::first_sorted(manager);
        if constexpr (Target == 0x00012A00) {
            game::task::append_sorted(manager, xmem::host<game::task::SortNode>(load32(c.esp + 4)));
            c.esp += 4;   // RET 4
        }
        c.esp += 4;
    }
    template <uint32_t Target, uint32_t Return>
    static void slot(Cpu& c) {
        c.esp -= 4;
        store32(c.esp, Return);
        g_events.push_back(event(Kind::Slot, Target, c));
        if constexpr (Target == native::task_walk::kUpdateWalk) walk_update(c);
        if constexpr (Target == native::task_walk::kLateUpdateWalk) walk_late_update(c);
        if constexpr (Target == 0x00011DA0) walk_late_update_14(c);
        if constexpr (Target == native::task_walk::kDeleteChildren) c.esp += 8;   // RET 4
    }
    static void indirect(Cpu& c, uint32_t ret, uint32_t cell) {
        c.esp -= 4;
        store32(c.esp, ret);
        const uint32_t target = load32(cell);
        g_events.push_back(event(Kind::Indirect, target, c));
        const uint32_t self = task_of_method(target);
        switch (offset_of_method(target)) {
        case 0:   // the deleting destructor (1)
            g_deleted.push_back(self);
            store32(self + 0x30, 0xBAD00000);
            c.esp += 8;
            break;
        case 4:   // update
            if (self == g_adopt_parent) store32(self + 0x28, g_adopt_child);
            c.esp += 4;
            break;
        case 8:      // late update (0x00011D00)
        case 0x14:   // late update (0x00011DA0)
            for (uint32_t k : g_kill_in_method)
                if (k == self) store32(self + 4, load32(self + 4) | 0x80000000u);
            c.esp += 4;
            break;
        default:   // 0xC, draw (its argument)
            if (self == g_relink_task) store32(self + 0x34, g_relink_next);
            c.eax = kDrawEax;
            c.edx = kDrawEdx;
            c.esp += 8;
            break;
        }
    }
    static void deleting(Cpu&) { ++g_deleting; }
    static bool split(Cpu& c) {
        g_split_offers.push_back(c.esi);
        if (c.esi != g_split_from) return false;
        c.esi = g_split_to;
        c.eax = kSplitEax;
        return true;
    }
};
void walk_draw(Cpu& c) { native::task_walk::draw_walk<FakeCalls>(c); }
void walk_update(Cpu& c) { native::task_walk::update_walk<FakeCalls>(c); }
void walk_late_update(Cpu& c) { native::task_walk::late_update_walk<FakeCalls>(c); }
void walk_late_update_14(Cpu& c) { native::task_walk::late_update_walk<FakeCalls, 0x00011DA0, 0x14>(c); }

struct Memory {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x300000, 0xA5);
    uintptr_t previous_base = xmem::base();
    Memory() {
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        g_events.clear();
        g_depth = 0;
        g_kill_in_method.clear();
        g_adopt_parent = g_adopt_child = 0;
        g_relink_task = g_relink_next = 0;
        g_deleted.clear();
        g_deleting = 0;
        g_split_from = g_split_to = 0;
        g_split_offers.clear();
        store32(kManagerPointer, kManager);
        store32(kZero, 0);
        store32(kEntryEsp, kCallerReturn);
    }
    ~Memory() { xmem::set_base(previous_base); }
    // Task n: its vtable (methods +0, +4, +8, +0xC), flags, +0xC mask, the float at +0x10, no links.
    static uint32_t add_task(uint32_t n, uint32_t flags, uint32_t mask = 0, uint32_t value = 0) {
        const uint32_t t = task(n), vtable = kVtables + n * 0x20;
        for (uint32_t k = 0; k < 4; ++k) store32(vtable + 4 * k, method(n, 4 * k));
        store32(t, vtable);
        store32(t + 4, flags);
        store32(t + 0xC, mask);
        store32(t + 0x10, value);
        store32(t + 0x28, 0);
        store32(t + 0x30, 0);
        store32(t + 0x34, 0);
        return t;
    }
    // Links tasks through `offset` (0x34 the run list, 0x30 the siblings).
    static void link(uint32_t offset, std::initializer_list<uint32_t> tasks) {
        uint32_t previous = 0;
        for (uint32_t t : tasks) {
            if (previous) store32(previous + offset, t);
            previous = t;
        }
    }
    static Cpu entry(uint32_t ecx, std::initializer_list<uint32_t> arguments = {}) {
        uint32_t at = kEntryEsp + 4;
        for (uint32_t a : arguments) {
            store32(at, a);
            at += 4;
        }
        Cpu c{};
        c.eax = 0x11111111;
        c.ecx = ecx;
        c.edx = 0x33333333;
        c.ebx = 0x44444444;
        c.ebp = 0x55555555;
        c.esi = 0x66666666;
        c.edi = 0x77777777;
        c.esp = kEntryEsp;
        c.returns_float = 1;
        return c;
    }
};

void check_saved(const Cpu& c, const Cpu& before, uint32_t popped) {
    CHECK(c.esp == before.esp + 4 + popped);
    CHECK(c.ebx == before.ebx);
    CHECK(c.ebp == before.ebp);
    CHECK(c.esi == before.esi);
    CHECK(c.edi == before.edi);
    CHECK(c.returns_float == 0);
}

// One event, checked: kind, target and return address.
void check_event(size_t i, Kind kind, uint32_t target, uint32_t ret) {
    REQUIRE(g_events.size() > i);
    CAPTURE(i);
    CHECK(g_events[i].kind == kind);
    CHECK(g_events[i].target == target);
    CHECK(g_events[i].ret == ret);
}

// The draw walk's arguments (stack dwords [0] to [6]).
constexpr uint32_t kRequired = 0x0004;   // [3]
constexpr uint32_t kMask = 0x0F00;       // [4]
constexpr uint32_t kSkip = 0x0020;       // [5]
constexpr uint32_t kMoved = 0x0040;      // [6]
}  // namespace

TEST_CASE("task draw walk: in run-list order, the three tests, the skip flags and the moved draw") {
    Memory m;
    const uint32_t t1 = Memory::add_task(1, 0x05, 0x100);   // drawn
    const uint32_t t2 = Memory::add_task(2, 0x04, 0x100);   // not in the first mask
    const uint32_t t3 = Memory::add_task(3, 0x05, 0x001);   // not in the +0xC mask
    const uint32_t t4 = Memory::add_task(4, 0x25, 0x100);   // the skip flag: push and pop only
    const uint32_t t5 = Memory::add_task(5, 0x45, 0x100);   // the moved draw too
    const uint32_t t6 = Memory::add_task(6, 0x01, 0x100);   // lacks the required 0x4
    Memory::link(0x34, {t1, t2, t3, t4, t5, t6});
    Cpu c = Memory::entry(t1, {0x0001, 0xA1A1, 0xA2A2, kRequired, kMask, kSkip, kMoved});
    const Cpu before = c;
    walk_draw(c);
    check_saved(c, before, 0x1C);
    // 110A0..110AD: EBX, EBP, ESI and EDI saved below the return address, in that order.
    CHECK(load32(kEntryEsp - 4) == before.ebx);
    CHECK(load32(kEntryEsp - 8) == before.ebp);
    CHECK(load32(kEntryEsp - 0xC) == before.esi);
    CHECK(load32(kEntryEsp - 0x10) == before.edi);
    // The last task fails the third test: EAX = 0x01 & 0x4, ECX = [0], EDX = [4], all from its iteration.
    CHECK(c.eax == 0);
    CHECK(c.ecx == 0x0001);
    CHECK(c.edx == kMask);
    CHECK(g_depth == 0);

    REQUIRE(g_events.size() == 12);
    check_event(0, Kind::Direct, 0x001BA9C0, 0x000111D0);
    // 111D0: the registers at t1's push: EAX the flags ANDed with [3], ECX [0], EDX [4], EBX [3], EBP [5], EDI [1].
    CHECK(g_events[0].eax == kRequired);
    CHECK(g_events[0].ecx == 0x0001);
    CHECK(g_events[0].edx == kMask);
    CHECK(g_events[0].ebx == kRequired);
    CHECK(g_events[0].ebp == kSkip);
    CHECK(g_events[0].edi == 0xA1A1);
    CHECK(g_events[0].esi == t1);
    CHECK(g_events[0].esp == kEntryEsp - 0x14);
    check_event(1, Kind::Indirect, method(1, 0xC), 0x00011201);
    CHECK(g_events[1].ecx == t1);
    CHECK(g_events[1].eax == kVtables + 0x20);   // 111F9: MOV EAX,[ESI]
    CHECK(g_events[1].arg == 0xA1A1);
    CHECK(g_events[1].esp == kEntryEsp - 0x18);
    check_event(2, Kind::Direct, 0x001BAA50, 0x00011206);
    // t4: the skip flag, read after the push.
    check_event(3, Kind::Direct, 0x001BA9C0, 0x000111D0);
    check_event(4, Kind::Direct, 0x001BAA50, 0x00011206);
    CHECK(g_events[4].eax == 0x25);   // 111D0: MOV EAX,[ESI+4], which the skip test kept
    // t5: push, push, translate_by(t5 + 0x18), draw, pop, draw, pop.
    check_event(5, Kind::Direct, 0x001BA9C0, 0x000111D0);
    check_event(6, Kind::Direct, 0x001BA9C0, 0x000111E4);
    CHECK(g_events[6].ecx == kMoved);   // 111D7: MOV ECX,[ESP+0x2C]
    check_event(7, Kind::Direct, 0x001BAAA0, 0x000111EC);
    CHECK(g_events[7].ecx == t5 + 0x18);
    check_event(8, Kind::Indirect, method(5, 0xC), 0x000111F4);
    CHECK(g_events[8].ecx == t5);
    CHECK(g_events[8].edx == kVtables + 5 * 0x20);   // 111EC: MOV EDX,[ESI]
    CHECK(g_events[8].arg == 0xA1A1);
    check_event(9, Kind::Direct, 0x001BAA50, 0x000111F9);
    CHECK(g_events[9].eax == kDrawEax);
    check_event(10, Kind::Indirect, method(5, 0xC), 0x00011201);
    CHECK(g_events[10].arg == 0xA1A1);
    check_event(11, Kind::Direct, 0x001BAA50, 0x00011206);
}

TEST_CASE("task draw walk: the sorted walk keys, appends, sorts and draws again in key order") {
    Memory m;
    // Keys from the float at +0x10 (1110C..1111F): not below 0.0 -> its bits | 0x80000000; below, or a NaN (C0 set
    // when unordered) -> its bits negated.
    const uint32_t u1 = Memory::add_task(1, 0x05, 0x100, 0x3F800000);   // 1.0: key 0xBF800000
    const uint32_t u2 = Memory::add_task(2, 0x45, 0x100, 0x40000000);   // 2.0: key 0xC0000000, moved in pass 2
    const uint32_t u3 = Memory::add_task(3, 0x25, 0x100, 0x41000000);   // the skip flag: never appended
    const uint32_t u4 = Memory::add_task(4, 0x05, 0x100, 0xBF800000);   // -1.0: key 0x40800000
    const uint32_t u5 = Memory::add_task(5, 0x05, 0x100, 0x7FC00000);   // NaN: key 0x80400000
    const uint32_t u6 = Memory::add_task(6, 0x05, 0x100, 0x80000000);   // -0.0 equals 0.0: key 0x80000000
    const uint32_t u7 = Memory::add_task(7, 0x05, 0x100, 0x00000001);   // a denormal, above 0: key 0x80000001, DE
    const uint32_t u8 = Memory::add_task(8, 0x04, 0x100, 0x3F800000);   // not in the first mask
    Memory::link(0x34, {u1, u2, u3, u4, u5, u6, u7, u8});
    for (uint32_t n = 1; n <= 8; ++n) store32(task(n) + 0x14, 0xEEEEEEEE);
    // Stale links: the walk's append clears each.
    store32(u1 + 0x40, 0xDEADBEEF);
    Cpu c = Memory::entry(u1, {0x0011, 0xB1B1, 0xB2B2, kRequired, kMask, kSkip, kMoved});
    c.x87_status = 0;
    const Cpu before = c;
    walk_draw(c);
    check_saved(c, before, 0x1C);
    CHECK(g_depth == 0);
    CHECK(load32(u1 + 0x14) == 0xBF800000u);
    CHECK(load32(u2 + 0x14) == 0xC0000000u);
    CHECK(load32(u3 + 0x14) == 0xEEEEEEEEu);
    CHECK(load32(u4 + 0x14) == 0x40800000u);
    CHECK(load32(u5 + 0x14) == 0x80400000u);
    CHECK(load32(u6 + 0x14) == 0x80000000u);
    CHECK(load32(u7 + 0x14) == 0x80000001u);
    CHECK(load32(u8 + 0x14) == 0xEEEEEEEEu);
    CHECK((c.x87_status & game::recomp::kX87Denormal) != 0);   // u7's operand

    size_t at = 0;
    check_event(at++, Kind::Direct, 0x000129D0, 0x000110C1);
    CHECK(g_events[0].ecx == kManager);
    // The first walk: push, draw(arg [1]), append, pop for each task that passes; u3 is pushed and popped only.
    struct First {
        uint32_t task, eax_low, edx;
    };
    // EAX at the append: the draw method's high half and FNSTSW's word: conditions (C0 0x100, C3 C2 C0 0x4500),
    // TOP 0, the sticky flags (DE 0x2 once u7 is read) and PE 0x20. EDX: the negated bits on that branch.
    const First first[] = {{u1, 0x0020, kDrawEdx},   {u2, 0x0020, kDrawEdx}, {u4, 0x0120, 0x40800000},
                           {u5, 0x4520, 0x80400000}, {u6, 0x4020, kDrawEdx}, {u7, 0x0022, kDrawEdx}};
    for (const First& f : first) {
        CAPTURE(f.task);
        if (f.task == u4) {   // u3 comes before u4
            check_event(at++, Kind::Direct, 0x001BA9C0, 0x000110EB);
            check_event(at++, Kind::Direct, 0x001BAA50, 0x00011133);
            CHECK(g_events[at - 1].esi == u3);
        }
        check_event(at++, Kind::Direct, 0x001BA9C0, 0x000110EB);
        CHECK(g_events[at - 1].edi == kRequired);   // 110C9: MOV EDI,[ESP+0x20]
        CHECK(g_events[at - 1].ebp == kSkip);
        CHECK(g_events[at - 1].ebx == 0x0011);
        CHECK(g_events[at - 1].ecx == kMask);       // 110D7: MOV ECX,[ESP+0x24]
        check_event(at++, Kind::Indirect, method((f.task - kTasks) / 0x100, 0xC), 0x000110FC);
        CHECK(g_events[at - 1].ecx == f.task);
        CHECK(g_events[at - 1].arg == 0xB1B1);
        CHECK(g_events[at - 1].eax == 0xB1B1);      // 110F0: MOV EAX,[ESP+0x18]
        check_event(at++, Kind::Direct, 0x00012A00, 0x0001112E);
        CHECK(g_events[at - 1].arg == f.task);
        CHECK(g_events[at - 1].ecx == kManager);
        CHECK(g_events[at - 1].eax == ((kDrawEax & 0xFFFF0000u) | f.eax_low));
        CHECK(g_events[at - 1].edx == f.edx);
        check_event(at++, Kind::Direct, 0x001BAA50, 0x00011133);
    }
    check_event(at++, Kind::Direct, 0x000131A0, 0x00011145);
    check_event(at++, Kind::Direct, 0x000129F0, 0x00011150);
    // The sorted walk, by key descending: u2, u1, u5, u7, u6, u4; draw argument [2]; u2 also moved by +0x18.
    for (const uint32_t t : {u2, u1, u5, u7, u6, u4}) {
        CAPTURE(t);
        const uint32_t n = (t - kTasks) / 0x100;
        check_event(at++, Kind::Direct, 0x001BA9C0, 0x00011167);
        CHECK(g_events[at - 1].esi == t);
        CHECK(g_events[at - 1].ebx == kMoved);   // 1115A: MOV EBX,[ESP+0x2C]
        CHECK(g_events[at - 1].edi == 0xB2B2);   // 1115E: MOV EDI,[ESP+0x1C]
        if (t == u2) {
            check_event(at++, Kind::Direct, 0x001BA9C0, 0x00011171);
            check_event(at++, Kind::Direct, 0x001BAAA0, 0x00011179);
            CHECK(g_events[at - 1].ecx == u2 + 0x18);
            check_event(at++, Kind::Indirect, method(n, 0xC), 0x00011181);
            CHECK(g_events[at - 1].ecx == u2);
            CHECK(g_events[at - 1].arg == 0xB2B2);
            check_event(at++, Kind::Direct, 0x001BAA50, 0x00011186);
        }
        check_event(at++, Kind::Indirect, method(n, 0xC), 0x0001118E);
        CHECK(g_events[at - 1].ecx == t);
        CHECK(g_events[at - 1].edx == kVtables + n * 0x20);   // 11186: MOV EDX,[ESI]
        CHECK(g_events[at - 1].arg == 0xB2B2);
        check_event(at++, Kind::Direct, 0x001BAA50, 0x00011193);
    }
    CHECK(at == g_events.size());
    // The return passes on the last draw's registers: ECX the last task, EAX and EDX what its method left.
    CHECK(c.eax == kDrawEax);
    CHECK(c.ecx == u4);
    CHECK(c.edx == kDrawEdx);
}

TEST_CASE("task draw walk: a drawn task's next task is read after its draw, which may change the run list") {
    // 0x00011133 and 0x00011206 read +0x34 after the task's calls: t1's draw links it past t2 straight to t3. A walk
    // that kept the next task it read before the draw would draw t2.
    for (const uint32_t first : {0x0001u, 0x0011u}) {
        CAPTURE(first);
        Memory m;
        const uint32_t t1 = Memory::add_task(1, 0x05, 0x100);
        const uint32_t t2 = Memory::add_task(2, 0x05, 0x100);
        const uint32_t t3 = Memory::add_task(3, 0x05, 0x100);
        Memory::link(0x34, {t1, t2, t3});
        g_relink_task = t1;
        g_relink_next = t3;
        Cpu c = Memory::entry(t1, {first, 0xA1A1, 0xA2A2, kRequired, kMask, kSkip, 0});
        walk_draw(c);
        std::vector<uint32_t> drawn;
        for (const Event& e : g_events)
            if (e.kind == Kind::Indirect) drawn.push_back(e.ecx);
        // Unsorted: t1, t3. Sorted: the first pass t1, t3, then the sorted pass over those two (keys equal: in order).
        if (first == 0x0001u) CHECK(drawn == std::vector<uint32_t>{t1, t3});
        else CHECK(drawn == std::vector<uint32_t>{t1, t3, t1, t3});
    }
}

TEST_CASE("task draw walk: an empty run list") {
    SUBCASE("unsorted: nothing is called and EAX, ECX, EDX pass through") {
        Memory m;
        Cpu c = Memory::entry(0, {0x0001, 1, 2, 3, 4, 5, 6});
        const Cpu before = c;
        walk_draw(c);
        check_saved(c, before, 0x1C);
        CHECK(g_events.empty());
        CHECK(c.eax == before.eax);
        CHECK(c.ecx == 0);
        CHECK(c.edx == before.edx);
    }
    SUBCASE("sorted: the list is still emptied, sorted and read, and EAX is its empty head") {
        Memory m;
        Cpu c = Memory::entry(0, {0x1000, 1, 2, 3, 4, 5, 6});
        const Cpu before = c;
        walk_draw(c);
        check_saved(c, before, 0x1C);
        REQUIRE(g_events.size() == 3);
        check_event(0, Kind::Direct, 0x000129D0, 0x000110C1);
        check_event(1, Kind::Direct, 0x000131A0, 0x00011145);
        check_event(2, Kind::Direct, 0x000129F0, 0x00011150);
        CHECK(c.eax == 0);
        CHECK(c.ecx == kManager);
    }
}

TEST_CASE("task update walk: depth first, killed tasks and their children skipped, children read after the method") {
    Memory m;
    const uint32_t r1 = Memory::add_task(1, 0);
    const uint32_t r2 = Memory::add_task(2, 0x80000000u);   // killed: neither it nor its child runs
    const uint32_t r3 = Memory::add_task(3, 0x7FFFFFFFu);   // every other flag: still runs
    const uint32_t c1 = Memory::add_task(4, 0);
    const uint32_t c2 = Memory::add_task(5, 0);
    const uint32_t g1 = Memory::add_task(6, 0);
    const uint32_t c3 = Memory::add_task(7, 0);
    Memory::link(0x30, {r1, r2, r3});
    Memory::link(0x30, {c1, c2});
    store32(c1 + 0x28, g1);
    store32(r2 + 0x28, c3);
    // r1 has no child until its update method gives it c1 (1108A reads +0x28 after the method).
    g_adopt_parent = r1;
    g_adopt_child = c1;
    Cpu c = Memory::entry(r1);
    const Cpu before = c;
    walk_update(c);
    check_saved(c, before, 0);
    CHECK(load32(kEntryEsp - 4) == before.esi);   // 11070: PUSH ESI
    CHECK(c.ecx == 0);                            // r3's +0x28
    CHECK(c.eax == kVtables + 3 * 0x20);          // 11083: MOV EAX,[ESI] of r3, which its method left
    CHECK(c.edx == before.edx);

    // load_identity, the method; the recursion pushes 11096 with ECX the first child.
    size_t at = 0;
    const auto visit = [&](uint32_t t, uint32_t depth) {
        CAPTURE(t);
        const uint32_t frame = kEntryEsp - 4 - depth * 8;   // each level: its return address and its PUSH ESI
        check_event(at++, Kind::Direct, 0x001BA8A0, 0x00011083);
        CHECK(g_events[at - 1].esi == t);
        CHECK(g_events[at - 1].esp == frame - 4);
        check_event(at++, Kind::Indirect, method((t - kTasks) / 0x100, 4), 0x0001108A);
        CHECK(g_events[at - 1].ecx == t);
        CHECK(g_events[at - 1].esp == frame - 4);
    };
    const auto recurse = [&](uint32_t first) {
        check_event(at++, Kind::Slot, native::task_walk::kUpdateWalk, 0x00011096);
        CHECK(g_events[at - 1].ecx == first);
    };
    visit(r1, 0);
    recurse(c1);
    visit(c1, 1);
    recurse(g1);
    visit(g1, 2);
    visit(c2, 1);
    visit(r3, 0);
    CHECK(at == g_events.size());
}

TEST_CASE("M25-D3: the update walk offers each task it would update to the split, and goes on after a split run") {
    Memory m;
    const uint32_t r1 = Memory::add_task(1, 0);
    const uint32_t r2 = Memory::add_task(2, 0x80000000u);   // killed: never offered
    const uint32_t r3 = Memory::add_task(3, 0);
    const uint32_t r4 = Memory::add_task(4, 0);
    const uint32_t r5 = Memory::add_task(5, 0);
    const uint32_t r6 = Memory::add_task(6, 0);
    Memory::link(0x30, {r1, r2, r3, r4, r5, r6});
    g_split_from = r3;   // the split takes r3 to r5
    g_split_to = r5;
    Cpu c = Memory::entry(r1);
    const Cpu before = c;
    walk_update(c);
    check_saved(c, before, 0);
    CHECK(g_split_offers == std::vector<uint32_t>{r1, r3, r6});
    // r1 and r6 are updated by the walk; r3-r5 are the split's, and the walk read r5's next sibling after it.
    REQUIRE(g_events.size() == 4);
    CHECK(g_events[0].esi == r1);
    CHECK(g_events[2].esi == r6);
    CHECK(g_events[3].target == method(6, 4));
}

TEST_CASE("task update walk: a null list saves and restores ESI only") {
    Memory m;
    Cpu c = Memory::entry(0);
    const Cpu before = c;
    walk_update(c);
    check_saved(c, before, 0);
    CHECK(g_events.empty());
    CHECK(c.eax == before.eax);
    CHECK(load32(kEntryEsp - 4) == before.esi);
}

TEST_CASE("task late update walk: deletes killed tasks, runs the rest and walks their children") {
    Memory m;
    // a: killed before the walk, children a1 (with children x) and a2. b: killed by its own method, child b1.
    // c: runs, child c1 (walked by the recursion). d: killed, no child; the last.
    const uint32_t a = Memory::add_task(1, 0x80000000u);
    const uint32_t b = Memory::add_task(2, 0);
    const uint32_t cc = Memory::add_task(3, 0);
    const uint32_t d = Memory::add_task(4, 0x80000000u);
    const uint32_t a1 = Memory::add_task(5, 0);
    const uint32_t a2 = Memory::add_task(6, 0);
    const uint32_t x = Memory::add_task(7, 0);
    const uint32_t b1 = Memory::add_task(8, 0);
    const uint32_t c1 = Memory::add_task(9, 0);
    Memory::link(0x30, {a, b, cc, d});
    Memory::link(0x30, {a1, a2});
    store32(a + 0x28, a1);
    store32(a1 + 0x28, x);
    store32(b + 0x28, b1);
    store32(cc + 0x28, c1);
    g_kill_in_method = {b};
    Cpu c = Memory::entry(a);
    const Cpu before = c;
    walk_late_update(c);
    check_saved(c, before, 0);
    // 11D00..11D10: ECX (the local), EBP, EDI, EBX, ESI. The local ends as d's next sibling, 0, and POP ECX reads it.
    CHECK(load32(kEntryEsp - 4) == 0);
    CHECK(load32(kEntryEsp - 8) == before.ebp);
    CHECK(load32(kEntryEsp - 0xC) == before.edi);
    CHECK(load32(kEntryEsp - 0x10) == before.ebx);
    CHECK(load32(kEntryEsp - 0x14) == before.esi);
    CHECK(c.ecx == 0);
    // Each deleted task's next sibling was scribbled by its destructor: the walk used the copy it read first.
    CHECK(g_deleted == std::vector<uint32_t>{a1, a2, a, b, d});
    CHECK(g_deleting == 3);   // before a's children, before b's (after its method killed it), before d

    const uint32_t frame = kEntryEsp - 0x14;
    REQUIRE(g_events.size() == 14);
    // a: 0x00011B90 for a1's children (ECX the list's first task, EBP; its argument x), then the destructors.
    check_event(0, Kind::Slot, native::task_walk::kDeleteChildren, 0x00011D42);
    CHECK(g_events[0].ecx == a);
    CHECK(g_events[0].arg == x);
    CHECK(g_events[0].eax == x);
    CHECK(g_events[0].ebx == a2);   // 11D35: a1's next sibling
    CHECK(g_events[0].esi == a1);
    CHECK(g_events[0].edi == a);
    CHECK(g_events[0].esp == frame - 8);
    check_event(1, Kind::Indirect, method(5, 0), 0x00011D4A);
    CHECK(g_events[1].ecx == a1);
    CHECK(g_events[1].arg == 1);
    check_event(2, Kind::Indirect, method(6, 0), 0x00011D4A);
    CHECK(g_events[2].ecx == a2);
    CHECK(g_events[2].ebx == 0);    // a2 is the last child
    check_event(3, Kind::Indirect, method(1, 0), 0x00011D5C);
    CHECK(g_events[3].ecx == a);
    CHECK(g_events[3].ebx == b);    // 11D50: MOV EBX,[ESP+0x10], a's next sibling again
    CHECK(g_events[3].arg == 1);
    // b: load_identity, its late update, which kills it; then its children and b itself.
    check_event(4, Kind::Direct, 0x001BA8A0, 0x00011D63);
    CHECK(g_events[4].esi == 0x80000000u);
    check_event(5, Kind::Indirect, method(2, 8), 0x00011D6A);
    CHECK(g_events[5].ecx == b);
    check_event(6, Kind::Slot, native::task_walk::kDeleteChildren, 0x00011D7A);
    CHECK(g_events[6].ecx == a);    // EBP, the list's first task
    CHECK(g_events[6].arg == b1);
    check_event(7, Kind::Indirect, method(2, 0), 0x00011D82);
    CHECK(g_events[7].ecx == b);
    // c: runs, then its children through the recursion (ECX c1), whose own frame starts at the return address 11D8D.
    check_event(8, Kind::Direct, 0x001BA8A0, 0x00011D63);
    check_event(9, Kind::Indirect, method(3, 8), 0x00011D6A);
    check_event(10, Kind::Slot, native::task_walk::kLateUpdateWalk, 0x00011D8D);
    CHECK(g_events[10].ecx == c1);
    CHECK(g_events[10].ebx == d);
    check_event(11, Kind::Direct, 0x001BA8A0, 0x00011D63);
    CHECK(g_events[11].edi == c1);
    CHECK(g_events[11].ebp == c1);
    CHECK(g_events[11].esp == frame - 4 - 0x14 - 4);
    // c1's late update: nothing more (no child). Then d: killed, no child: its destructor only, at 11D54.
    check_event(12, Kind::Indirect, method(9, 8), 0x00011D6A);
    check_event(13, Kind::Indirect, method(4, 0), 0x00011D5C);
    CHECK(g_events[13].ecx == d);
    CHECK(g_events[13].ebx == 0);
    CHECK(g_events[13].esp == frame - 8);
}

TEST_CASE("task late update walk: a null list pushes ECX, EBP and EDI and pops them back") {
    Memory m;
    Cpu c = Memory::entry(0);
    const Cpu before = c;
    walk_late_update(c);
    check_saved(c, before, 0);
    CHECK(g_events.empty());
    CHECK(c.ecx == 0);
    CHECK(load32(kEntryEsp - 4) == 0);
    CHECK(load32(kEntryEsp - 8) == before.ebp);
    CHECK(load32(kEntryEsp - 0xC) == before.edi);
    CHECK(load32(kEntryEsp - 0x10) == 0xA5A5A5A5u);   // EBX and ESI are saved only for a list
}

TEST_CASE("task late walks: 0x00011DA0 is 0x00011D00 with the method at +0x14, its own recursion, addresses +0xA0") {
    Memory m;
    // a: killed, no child. b: killed by its own method. c: runs, child c1 (walked by 0x00011DA0's recursion).
    const uint32_t a = Memory::add_task(1, 0x80000000u);
    const uint32_t b = Memory::add_task(2, 0);
    const uint32_t cc = Memory::add_task(3, 0);
    const uint32_t c1 = Memory::add_task(9, 0);
    for (uint32_t n : {2u, 3u, 9u}) store32(kVtables + n * 0x20 + 0x14, method(n, 0x14));
    Memory::link(0x30, {a, b, cc});
    store32(cc + 0x28, c1);
    g_kill_in_method = {b};
    Cpu c = Memory::entry(a);
    const Cpu before = c;
    walk_late_update_14(c);
    check_saved(c, before, 0);
    CHECK(g_deleted == std::vector<uint32_t>{a, b});
    CHECK(g_deleting == 2);
    // The return addresses of 0x00011DA0's calls (disassembly: CALL 0x00011B90 at 0x00011E15, CALL [EAX+0x14] at
    // 0x00011E07, CALL 0x00011DA0 at 0x00011E28).
    REQUIRE(g_events.size() == 10);
    check_event(0, Kind::Indirect, method(1, 0), 0x00011DFC);      // a's destructor
    check_event(1, Kind::Direct, 0x001BA8A0, 0x00011E03);          // b: load_identity
    check_event(2, Kind::Indirect, method(2, 0x14), 0x00011E0A);   // b's late method, which kills it
    check_event(3, Kind::Slot, native::task_walk::kDeleteChildren, 0x00011E1A);
    check_event(4, Kind::Indirect, method(2, 0), 0x00011E22);      // b's destructor
    check_event(5, Kind::Direct, 0x001BA8A0, 0x00011E03);          // c
    check_event(6, Kind::Indirect, method(3, 0x14), 0x00011E0A);
    check_event(7, Kind::Slot, 0x00011DA0, 0x00011E2D);            // c's children through its own slot
    CHECK(g_events[7].ecx == c1);
    check_event(8, Kind::Direct, 0x001BA8A0, 0x00011E03);          // c1
    check_event(9, Kind::Indirect, method(9, 0x14), 0x00011E0A);
}
