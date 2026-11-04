// The native task-tree walks' installer (host_native/runtime/task_walk_install.h, plan M18 T6.5) and its installed
// bodies. Each walk installs on its own: it needs its own selected helper rows, keeps another owner and a write
// observer's translation, and rejects a dispatch it cannot own (an entry, a slot or a RET n that differs from the
// original's). The installed bodies, which call their helpers through the compile-time bridges, must leave exactly what
// the same bodies leave with every helper through the generic run_game_row bridge.
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <matrix/matrix.h>
#include <overrides.h>
#include <task/task.h>
#include <task_walk.h>
#include <task_walk_install.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;
using game::recomp::load32;
using game::recomp::store32;
using xkrnl::CallConv;

void translated(Cpu& c) { c.esp += 4; }
void custom(Cpu& c) {
    c.eax = 0x12345678;
    c.esp += 4;
}
void observer(uint32_t, uint32_t) {}
void unrelated() {}

// What the task methods and 0x00011B90 did, in order: (what, ECX, the stack argument).
struct Call {
    uint32_t what, ecx, arg;
    bool operator==(const Call& o) const { return what == o.what && ecx == o.ecx && arg == o.arg; }
};
std::vector<Call> g_calls;
// Stand-ins for translated code the walks reach: the methods (thiscall: the draw and the deleting destructor pop
// their argument), and 0x00011B90 (RET 4). The late update method kills the tasks in g_kill.
std::vector<uint32_t> g_kill;
void draw_method(Cpu& c) {
    g_calls.push_back({0xC, c.ecx, load32(c.esp + 4)});
    c.eax = 0x0BAD0000u | (c.ecx & 0xFFFF);
    c.esp += 8;
}
void update_method(Cpu& c) {
    g_calls.push_back({4, c.ecx, 0});
    c.esp += 4;
}
void late_update_method(Cpu& c) {
    g_calls.push_back({8, c.ecx, 0});
    if (std::find(g_kill.begin(), g_kill.end(), c.ecx) != g_kill.end())
        store32(c.ecx + 4, load32(c.ecx + 4) | 0x80000000u);
    c.esp += 4;
}
void deleting_destructor(Cpu& c) {
    g_calls.push_back({0, c.ecx, load32(c.esp + 4)});
    c.esp += 8;
}
void delete_children(Cpu& c) {
    g_calls.push_back({0x11B90, c.ecx, load32(c.esp + 4)});
    c.esp += 8;
}
constexpr uint32_t kDrawMethod = 0x00150000, kUpdateMethod = 0x00150010, kLateUpdateMethod = 0x00150020,
                   kDestructor = 0x00150030;

struct Row {
    uint32_t address;
    xkrnl::NativeEntry entry;
    xkrnl::CallShape shape;
};
template <auto F, CallConv C>
Row row(uint32_t address) {
    return {address, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>()};
}
// The eight helpers, written out independently of the installer's table (game/overrides/{matrix,task}.inc). The first
// is the update walks' one; the other seven are the draw walk's.
const std::array<Row, 8> kRows = {{
    row<&game::matrix::load_identity, CallConv::Cdecl>(0x1BA8A0),
    row<&game::matrix::push, CallConv::Cdecl>(0x1BA9C0),
    row<&game::matrix::pop, CallConv::Cdecl>(0x1BAA50),
    row<&game::matrix::translate_by, CallConv::Fastcall>(0x1BAAA0),
    row<&game::task::clear_sort_list, CallConv::Fastcall>(0x129D0),
    row<&game::task::first_sorted, CallConv::Fastcall>(0x129F0),
    row<&game::task::append_sorted, CallConv::Thiscall>(0x12A00),
    row<&game::task::sort_descending, CallConv::Fastcall>(0x131A0),
}};

// The translation's entries, sorted by address: the four functions the walks call by address, the helpers' and the
// methods'. The indexes of the first four:
constexpr size_t kUpdate = 0, kDraw = 1, kDelete = 2, kLate = 3;
constexpr size_t kEntries = 4 + 8 + 4;
struct Translation {
    std::array<Function, kEntries> slots{};
    std::array<DispatchEntry, kEntries> entries{};
    Translation() {
        struct Plain {
            uint32_t address;
            Function function;
            uint32_t ret_bytes;
        };
        std::vector<Plain> plain = {{0x11070, &translated, 0},
                                    {0x110A0, &translated, 0x1C},
                                    {0x11B90, &delete_children, 4},
                                    {0x11D00, &translated, 0},
                                    {kDrawMethod, &draw_method, 4},
                                    {kUpdateMethod, &update_method, 0},
                                    {kLateUpdateMethod, &late_update_method, 0},
                                    {kDestructor, &deleting_destructor, 4}};
        for (const Row& r : kRows) plain.push_back({r.address, &translated, r.shape.popped()});
        std::sort(plain.begin(), plain.end(), [](const Plain& a, const Plain& b) { return a.address < b.address; });
        for (size_t i = 0; i < entries.size(); ++i) {
            slots[i] = plain[i].function;
            entries[i] = {plain[i].address, plain[i].function, game::recomp::kEntryFunctionStart, &slots[i],
                          plain[i].ret_bytes};
        }
        game::recomp::set_dispatch(entries.data(), entries.size(), "task walk install fixture");
    }
    ~Translation() {
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
    }
    // Selects the rows whose bit is set in `mask` (bit i: kRows[i]).
    void select(uint32_t mask = 0xFF) {
        for (size_t i = 0; i < kRows.size(); ++i)
            if (mask & (1u << i))
                REQUIRE(native::override_with_game_row(kRows[i].address, kRows[i].entry, kRows[i].shape));
    }
    native::TaskWalks install() {
        native::TaskWalks installed;
        installed.draw = installed.update = installed.late_update = true;
        std::string error = "stale";
        REQUIRE(native::install_task_walks(installed, error));
        CHECK(error.empty());
        return installed;
    }
    void expect_error() {
        const auto before = slots;
        native::TaskWalks installed;
        std::string error;
        CHECK_FALSE(native::install_task_walks(installed, error));
        CHECK_FALSE(error.empty());
        CHECK(slots == before);
    }
    bool owned(size_t index) const { return slots[index] != entries[index].function; }
};

bool same(const native::TaskWalks& a, bool draw, bool update, bool late_update) {
    return a.draw == draw && a.update == update && a.late_update == late_update;
}
}  // namespace

TEST_CASE("native task walks install: each walk needs its own selected rows") {
    {
        Translation t;
        CHECK(same(t.install(), false, false, false));
        CHECK_FALSE(t.owned(kUpdate));
        CHECK_FALSE(t.owned(kDraw));
        CHECK_FALSE(t.owned(kLate));
    }
    {
        Translation t;
        t.select(0x01);   // load_identity: the two update walks
        CHECK(same(t.install(), false, true, true));
        CHECK(t.owned(kUpdate));
        CHECK(t.owned(kLate));
        CHECK_FALSE(t.owned(kDraw));
        CHECK_FALSE(t.owned(kDelete));   // 0x00011B90 stays a translation, called through its slot
    }
    {
        Translation t;
        t.select(0xFE);   // the draw walk's seven
        CHECK(same(t.install(), true, false, false));
    }
    for (uint32_t omitted = 1; omitted < 8; ++omitted) {
        CAPTURE(omitted);
        Translation t;
        t.select(0xFFu & ~(1u << omitted));
        CHECK(same(t.install(), false, true, true));
        REQUIRE(native::override_with_game_row(kRows[omitted].address, kRows[omitted].entry, kRows[omitted].shape));
        CHECK(same(t.install(), true, true, true));
    }
}

TEST_CASE("native task walks install: a helper of another function, shape or kind keeps that walk's translation") {
    for (size_t i = 0; i < kRows.size(); ++i) {
        for (unsigned kind = 0; kind < 4; ++kind) {
            CAPTURE(i);
            CAPTURE(kind);
            Translation t;
            t.select();
            const Row& r = kRows[i];
            xkrnl::CallShape shape = r.shape;
            if (kind == 0) {
                const xkrnl::NativeEntry wrong = xkrnl::portable_adapter<&unrelated, CallConv::Cdecl>();
                REQUIRE(native::override_with_game_row(r.address, wrong, shape));
            } else if (kind == 1) {
                shape.stack_bytes += 4;
                REQUIRE(native::override_with_game_row(r.address, r.entry, shape));
            } else if (kind == 2) {
                shape.result_in_eax = !shape.result_in_eax;
                REQUIRE(native::override_with_game_row(r.address, r.entry, shape));
            } else {
                REQUIRE(native::override_with_adapter(r.address, r.entry));   // a plain adapter, not a game row
            }
            const native::TaskWalks w = t.install();
            if (i == 0) CHECK(same(w, true, false, false));
            else CHECK(same(w, false, true, true));
        }
    }
}

TEST_CASE("native task walks install: a write observer keeps every translation") {
    Translation t;
    t.select();
    game::recomp::g_write_hook = &observer;
    CHECK(same(t.install(), false, false, false));
    CHECK_FALSE(t.owned(kUpdate));
    // The observer check comes before the dispatch is validated.
    t.entries[kDraw].slot = nullptr;
    CHECK(same(t.install(), false, false, false));
}

TEST_CASE("native task walks install: another owner keeps its walk, the others install") {
    for (size_t index : {kUpdate, kDraw, kLate}) {
        CAPTURE(index);
        Translation t;
        t.select();
        REQUIRE(native::override_with_function(t.entries[index].address, &custom));
        const native::TaskWalks w = t.install();
        CHECK(w.update == (index != kUpdate));
        CHECK(w.draw == (index != kDraw));
        CHECK(w.late_update == (index != kLate));
        CHECK(t.slots[index] == &custom);
    }
}

TEST_CASE("native task walks install: a dispatch it cannot own is an error") {
    // Each function's RET n: 0x1C at 0x110A0, none at 0x11070 and 0x11D00, 4 at 0x11B90.
    for (size_t index : {kUpdate, kDraw, kDelete, kLate}) {
        for (unsigned kind = 0; kind < 3; ++kind) {
            CAPTURE(index);
            CAPTURE(kind);
            Translation t;
            t.select();
            if (kind == 0) t.entries[index].slot = nullptr;
            if (kind == 1) t.slots[index] = nullptr;
            if (kind == 2) t.entries[index].ret_bytes += 4;
            t.expect_error();
        }
    }
    Translation t;
    t.select();
    t.entries[kDraw].address = 0x110A1;   // no 0x110A0 entry (still sorted)
    t.expect_error();
}

TEST_CASE("native task walks install: installing twice, clearing and reinstalling") {
    Translation t;
    t.select();
    CHECK(same(t.install(), true, true, true));
    const auto owned = t.slots;
    CHECK(same(t.install(), true, true, true));
    CHECK(t.slots == owned);
    native::clear_overrides();
    for (size_t i = 0; i < kEntries; ++i) CHECK(t.slots[i] == t.entries[i].function);
    CHECK(same(t.install(), false, false, false));   // the helper rows went with clear_overrides
    t.select();
    CHECK(same(t.install(), true, true, true));
    CHECK(t.slots == owned);
}

namespace {
// The reference: the same bodies with every helper through the generic bridge of its selected row.
std::set<uint32_t> g_exercised;
struct ReferenceCalls {
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        c.esp -= 4;
        store32(c.esp, Return);
        const auto it = std::find_if(kRows.begin(), kRows.end(), [](const Row& r) { return r.address == Target; });
        REQUIRE(it != kRows.end());
        g_exercised.insert(Target);
        native::run_game_row(c, it->entry, it->shape);
    }
    // The walks' recursion runs the reference bodies too; 0x00011B90 is its stand-in.
    template <uint32_t Target, uint32_t Return>
    static void slot(Cpu& c) {
        c.esp -= 4;
        store32(c.esp, Return);
        if constexpr (Target == native::task_walk::kUpdateWalk) native::task_walk::update_walk<ReferenceCalls>(c);
        else if constexpr (Target == native::task_walk::kLateUpdateWalk)
            native::task_walk::late_update_walk<ReferenceCalls>(c);
        else game::recomp::find_function(Target)(c);
    }
    static void indirect(Cpu& c, uint32_t ret, uint32_t cell) {
        c.esp -= 4;
        store32(c.esp, ret);
        game::recomp::call_indirect(c, load32(cell));
    }
    static void deleting(Cpu&) {}
    static bool split(Cpu&) { return false; }
};

// Guest memory for a walk: the matrix stack, the task manager and its pointer, 0.0f at 0x001C43D0, and tasks (0x100
// apart from 0x00200000) whose vtable holds the four stand-in methods. All values are hand-picked.
constexpr uint32_t kVtable = 0x00010000;
uint32_t task(uint32_t n) { return 0x00200000 + n * 0x100; }
struct Scene {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x300000, 0xA5);
    Cpu cpu{};
    Scene() {
        const uintptr_t previous = xmem::base();
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
        store32(game::matrix::kCurrentCell, 0x00100000);
        for (uint32_t i = 0; i < 16; ++i) game::recomp::store_f32(0x00100000 + i * 4, float(i + 1) / 4);
        store32(0x0022FCE0, 0x00110000);   // the manager
        store32(0x001C43D0, 0);
        store32(kVtable, kDestructor);
        store32(kVtable + 4, kUpdateMethod);
        store32(kVtable + 8, kLateUpdateMethod);
        store32(kVtable + 0xC, kDrawMethod);
        for (uint32_t n = 0; n < 12; ++n) {
            const uint32_t t = task(n);
            store32(t, kVtable);
            store32(t + 4, 0x45);   // drawn, moved, in the masks below
            store32(t + 0xC, 0x100);
            game::recomp::store_f32(t + 0x10, float(int(n * 7 % 5) - 2));
            for (uint32_t k = 0; k < 3; ++k) game::recomp::store_f32(t + 0x18 + 4 * k, float(n + k) / 8);
            store32(t + 0x28, 0);
            store32(t + 0x30, n + 1 < 6 ? task(n + 1) : 0);   // siblings 0-5
            store32(t + 0x34, n + 1 < 12 ? task(n + 1) : 0);  // the run list 0-11
        }
        store32(task(3) + 4, 0x25);          // the skip flag
        store32(task(4) + 4, 0x80000005u);   // killed
        store32(task(1) + 0x28, task(8));    // children of 1: 8, 9
        store32(task(8) + 0x30, task(9));
        store32(task(9) + 0x30, 0);
        store32(task(2) + 0x28, task(10));   // a child of the killed-by-its-method 2
        store32(task(10) + 0x30, 0);
        store32(task(4) + 0x28, task(11));   // a child of the killed 4
        store32(task(11) + 0x30, 0);
        cpu.eax = 0x1111;
        cpu.ecx = task(0);
        cpu.edx = 0x3333;
        cpu.ebx = 0x4444;
        cpu.ebp = 0x5555;
        cpu.esi = 0x6666;
        cpu.edi = 0x7777;
        cpu.esp = 0x002F0000;
        cpu.returns_float = 3;
        cpu.x87_status = 0x0100;
        store32(cpu.esp, 0x1234ABCD);
        xmem::set_base(previous);
    }
    void arguments(std::initializer_list<uint32_t> values) {
        const uintptr_t previous = xmem::base();
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        uint32_t at = cpu.esp + 4;
        for (uint32_t v : values) {
            store32(at, v);
            at += 4;
        }
        xmem::set_base(previous);
    }
};

template <class Run>
void compare(Scene expected, Run reference, Function installed, uint32_t popped) {
    Scene actual = expected;
    const uintptr_t previous = xmem::base();
    g_calls.clear();
    xmem::set_base(reinterpret_cast<uintptr_t>(expected.bytes.data()));
    reference(expected.cpu);
    const std::vector<Call> reference_calls = g_calls;
    g_calls.clear();
    xmem::set_base(reinterpret_cast<uintptr_t>(actual.bytes.data()));
    installed(actual.cpu);
    xmem::set_base(previous);
    CHECK(actual.cpu.esp == 0x002F0004 + popped);
    CHECK(std::memcmp(&expected.cpu, &actual.cpu, sizeof(Cpu)) == 0);
    CHECK(actual.bytes == expected.bytes);
    CHECK(g_calls == reference_calls);
    CHECK_FALSE(g_calls.empty());   // not vacuous
}
}  // namespace

TEST_CASE("native task walks: the installed bodies leave what the generic helper bridges leave") {
    Translation t;
    t.select();
    CHECK(same(t.install(), true, true, true));
    g_exercised.clear();
    // The draw walk, sorted ([0] 0x10) and not ([0] 1): [1] and [2] the draw arguments, [3] 0x4, [4] 0xF00, [5] the
    // skip flag 0x20, [6] the moved draw's 0x40.
    for (const uint32_t first : {0x11u, 0x01u}) {
        CAPTURE(first);
        Scene scene;
        scene.arguments({first, 0xB1B1, 0xB2B2, 0x4, 0xF00, 0x20, 0x40});
        compare(scene, [](Cpu& c) { native::task_walk::draw_walk<ReferenceCalls>(c); }, t.slots[kDraw], 0x1C);
    }
    {
        Scene scene;
        compare(scene, [](Cpu& c) { native::task_walk::update_walk<ReferenceCalls>(c); }, t.slots[kUpdate], 0);
    }
    {
        Scene scene;
        g_kill = {task(2)};
        compare(scene, [](Cpu& c) { native::task_walk::late_update_walk<ReferenceCalls>(c); }, t.slots[kLate], 0);
        g_kill.clear();
    }
    CHECK(g_exercised.size() == 8);
}

TEST_CASE("native task walks: the installed update walk visits the tree depth first") {
    Translation t;
    t.select();
    CHECK(same(t.install(), true, true, true));
    Scene scene;
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(scene.bytes.data()));
    g_calls.clear();
    t.slots[kUpdate](scene.cpu);
    xmem::set_base(previous);
    // Siblings 0-5, children 8 and 9 after 1 and before 2, 10 after 2; 4 (killed) and its child 11 skipped.
    const std::vector<uint32_t> order = {task(0), task(1), task(8), task(9), task(2), task(10), task(3), task(5)};
    REQUIRE(g_calls.size() == order.size());
    for (size_t i = 0; i < order.size(); ++i) CHECK(g_calls[i] == Call{4, order[i], 0});
}

TEST_CASE("M19-D4: the installed late walk calls the delete hook once before each killed task's deletion") {
    Translation t;
    t.select();
    const native::TaskWalks installed = t.install();
    CHECK(same(installed, true, true, true));
    CHECK(installed.late_update_others == 0);   // the fixture translation has no 0x00011DA0..0x00011F80
    static int hooked = 0;
    hooked = 0;
    native::set_task_delete_hook([] { ++hooked; });
    Scene scene;
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(scene.bytes.data()));
    g_calls.clear();
    g_kill = {task(2)};
    t.slots[kLate](scene.cpu);
    g_kill.clear();
    xmem::set_base(previous);
    native::set_task_delete_hook(nullptr);
    // Task 4 was killed before the walk and task 2 kills itself in its late method: two joins.
    CHECK(hooked == 2);
    CHECK(std::count_if(g_calls.begin(), g_calls.end(), [](const Call& k) { return k.what == 0; }) >= 2);
}
