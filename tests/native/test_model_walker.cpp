// The native model walker's body (host_native/runtime/model_walker.h, 0x0005E9B0, M16 native-hierarchy spec), run
// with a fake call policy over hand-built node graphs. The fake records every call the walker makes (target, the
// return address it pushed, ECX, EDX, ESP) and returns as the original helpers do, so the tests check the walker's own
// traversal, its arguments and its stack: the helpers' arithmetic is tested with the helpers.
#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>
#include <math/math.h>
#include <matrix/matrix.h>
#include <model_walker.h>
#include <model_walker_install.h>
#include <overrides.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

// Guest addresses of the fixture (all hand-picked, inside the 3 MB buffer).
constexpr uint32_t kOwner = 0x1000;        // arg 0: +0x20 points at the matrix array the walker stores into
constexpr uint32_t kMatrices = 0x2000;
constexpr uint32_t kCursor = 0x1100;       // arg 2: [0] record pointer, +4/+8 key indices, +0xC weight, +0x10 handler
constexpr uint32_t kRecords = 0x1200;      // 16-byte animation records: flags, translations, rotations, scales
constexpr uint32_t kTranslations = 0x3000;  // 12-byte entries
constexpr uint32_t kRotations = 0x4000;     // 6-byte entries
constexpr uint32_t kScales = 0x5000;        // 12-byte entries
constexpr uint32_t kNodes = 0x6000;        // nodes, 0x100 apart: +0 handler on, +8 matrix index, +0x14 offset,
                                           // +0x64 first child, +0x68 next sibling
constexpr uint32_t kEntryEsp = 0x2F0000;    // ESP at the walker's entry (the return address is there)
constexpr uint32_t kCallerReturn = 0x0BADCAFE;
constexpr uint32_t kHandlerTable = 0x1FA1B0;   // 0x0005EAAE: CALL [ECX*4 + 0x001FA1B0]

enum class Kind { Direct, Indirect, Recurse };
struct Event {
    Kind kind;
    uint32_t target;      // the helper's address or the indirect target; 0 for a recursion
    uint32_t ret;         // the return address on the stack at the call
    uint32_t ecx, edx, esp;
    uint32_t stack[3];    // the three dwords above the return address
};
std::vector<Event> g_events;

Event event(Kind kind, uint32_t target, const Cpu& c) {
    Event e{kind, target, load32(c.esp), c.ecx, c.edx, c.esp, {}};
    for (uint32_t i = 0; i < 3; ++i) e.stack[i] = load32(c.esp + 4 + i * 4);
    return e;
}

// The fake policy. A direct helper returns as the original does: RET, or RET 8 for the fastcall lerp 0x0014C8B0
// (two stack arguments); the cdecl angle helper 0x0005D3B0 leaves its three arguments to the walker (5EA44 ADD ESP,0C).
// The indirect handler is cdecl (5EAB4 ADD ESP,08).
struct FakeCalls {
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        c.esp -= 4;
        store32(c.esp, Return);
        g_events.push_back(event(Kind::Direct, Target, c));
        c.esp += 4 + (Target == 0x14C8B0 ? 8 : 0);
    }
    static void indirect_entry(Cpu& c, uint32_t target) {
        g_events.push_back(event(Kind::Indirect, target, c));
        c.esp += 4;
    }
    static void recurse(Cpu& c, uint32_t ret, game::recomp::Function walker) {
        c.esp -= 4;
        store32(c.esp, ret);
        g_events.push_back(event(Kind::Recurse, 0, c));
        walker(c);
    }
};
void fake_walker(Cpu& c) { native::model_walker::walk<FakeCalls>(c); }

struct Graph {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x300000, 0xA5);
    uintptr_t previous_base = xmem::base();
    Graph() {
        xmem::set_base(reinterpret_cast<uintptr_t>(memory.data()));
        g_events.clear();
        store32(kOwner + 0x20, kMatrices);
        store32(kCursor, kRecords);
        store32(kCursor + 4, 1);
        store32(kCursor + 8, 2);
        store32(kCursor + 12, 0x3F000000);   // 0.5f, the interpolation weight
        store32(kCursor + 16, 3);
        for (uint32_t i = 0; i < 8; ++i) record(i, 0);
        store32(kEntryEsp, kCallerReturn);
        store32(kEntryEsp + 4, kOwner);
        store32(kEntryEsp + 12, kCursor);
    }
    ~Graph() { xmem::set_base(previous_base); }
    static uint32_t node(uint32_t i) { return kNodes + i * 0x100; }
    // A node with no handler, no child and no sibling, storing into matrix `index`.
    static uint32_t add_node(uint32_t i, uint32_t index) {
        const uint32_t n = node(i);
        store32(n, 0);
        store32(n + 8, index);
        store32(n + 0x64, 0);
        store32(n + 0x68, 0);
        return n;
    }
    static void record(uint32_t i, uint32_t flags) {
        const uint32_t r = kRecords + i * 16;
        store32(r, flags);
        store32(r + 4, kTranslations + i * 0x100);
        store32(r + 8, kRotations + i * 0x100);
        store32(r + 12, kScales + i * 0x100);
    }
    static Cpu entry(uint32_t root) {
        store32(kEntryEsp + 8, root);
        Cpu c{};
        c.eax = 0x11; c.ecx = 0x22; c.edx = 0x33;
        c.ebx = 0x44444444; c.ebp = 0x55555555; c.esi = 0x66666666; c.edi = 0x77777777;
        c.esp = kEntryEsp;
        c.returns_float = 1;
        return c;
    }
};

// The five calls every node makes with no flag set, in order, with the walker's frame at `frame` (ESP after its
// prologue's last push, entry - 0x34) and the node at `n`.
void check_plain_node(size_t& at, uint32_t frame, uint32_t n, uint32_t matrix_index) {
    REQUIRE(g_events.size() >= at + 5);
    const Event* e = &g_events[at];
    CHECK(e[0].target == 0x1BA9C0); CHECK(e[0].ret == 0x5E9DB); CHECK(e[0].esp == frame - 4);
    CHECK(e[1].target == 0x1BAAA0); CHECK(e[1].ret == 0x5E9E3); CHECK(e[1].ecx == n + 0x14);
    CHECK(e[2].target == 0x1BAAE0); CHECK(e[2].ret == 0x5EA8E); CHECK(e[2].ecx == n + 0x14);
    CHECK(e[3].target == 0x1BA950); CHECK(e[3].ret == 0x5EAA2);
    CHECK(e[3].ecx == kMatrices + (matrix_index << 6));
    CHECK(e[4].target == 0x1BAA50); CHECK(e[4].ret == 0x5EAD1);
    for (size_t i = 0; i < 5; ++i) CHECK(e[i].kind == Kind::Direct);
    at += 5;
}

void check_return(const Cpu& c, const Cpu& before) {
    CHECK(c.esp == before.esp + 4);   // bare RET: the cdecl caller removes the three arguments
    CHECK(c.ebx == before.ebx);
    CHECK(c.ebp == before.ebp);
    CHECK(c.esi == before.esi);
    CHECK(c.edi == before.edi);
    CHECK(c.returns_float == 0);
}
}  // namespace

TEST_CASE("model walker: a null root saves only EBP and returns") {
    Graph g;
    Cpu c = Graph::entry(0);
    const Cpu before = c;
    const std::vector<uint8_t> initial = g.memory;
    fake_walker(c);
    check_return(c, before);
    CHECK(c.eax == before.eax);
    CHECK(g_events.empty());
    // 5E9B0..5E9B3: SUB ESP,24; PUSH EBP. The only stack write is EBP's, at entry - 0x28.
    std::vector<uint8_t> expected = initial;
    std::memcpy(&expected[kEntryEsp - 0x28], &before.ebp, 4);
    CHECK(g.memory == expected);
}

TEST_CASE("model walker: one node calls the plain helpers in order and advances the cursor") {
    Graph g;
    const uint32_t n = Graph::add_node(0, 5);
    Cpu c = Graph::entry(n);
    const Cpu before = c;
    fake_walker(c);
    check_return(c, before);
    size_t at = 0;
    check_plain_node(at, kEntryEsp - 0x34, n, 5);
    CHECK(at == g_events.size());
    CHECK(load32(kCursor) == kRecords + 16);   // 5EAB7: the 16-byte record cursor
    // 5E9D3 saved the record's scale table over argument 1 (the root), which the walker never restores.
    CHECK(load32(kEntryEsp + 8) == kScales);
    // The prologue's saves on the non-null path: EBP, EBX, ESI, EDI downward from entry - 0x28.
    CHECK(load32(kEntryEsp - 0x28) == before.ebp);
    CHECK(load32(kEntryEsp - 0x2C) == before.ebx);
    CHECK(load32(kEntryEsp - 0x30) == before.esi);
    CHECK(load32(kEntryEsp - 0x34) == before.edi);
}

TEST_CASE("model walker: siblings run in turn, each with its own record") {
    Graph g;
    const uint32_t first = Graph::add_node(0, 1);
    const uint32_t second = Graph::add_node(1, 2);
    const uint32_t third = Graph::add_node(2, 3);
    store32(first + 0x68, second);
    store32(second + 0x68, third);
    Cpu c = Graph::entry(first);
    const Cpu before = c;
    fake_walker(c);
    check_return(c, before);
    size_t at = 0;
    check_plain_node(at, kEntryEsp - 0x34, first, 1);
    check_plain_node(at, kEntryEsp - 0x34, second, 2);
    check_plain_node(at, kEntryEsp - 0x34, third, 3);
    CHECK(at == g_events.size());
    CHECK(load32(kCursor) == kRecords + 48);
    CHECK(load32(kEntryEsp + 8) == kScales + 0x200);   // the third record's scale table
}

TEST_CASE("model walker: a child is walked after the parent's store and before its pop and its sibling") {
    Graph g;
    const uint32_t parent = Graph::add_node(0, 1);
    const uint32_t child = Graph::add_node(1, 2);
    const uint32_t sibling = Graph::add_node(2, 3);
    store32(parent + 0x64, child);
    store32(parent + 0x68, sibling);
    Cpu c = Graph::entry(parent);
    const Cpu before = c;
    fake_walker(c);
    check_return(c, before);
    const uint32_t frame = kEntryEsp - 0x34;
    REQUIRE(g_events.size() == 16);
    // The parent's first four calls, then the recursion: 5EABE pushes ESI (cursor), EAX (child), EDI (owner) and
    // CALLs 5E9B0 with return 5EAC9.
    for (size_t i = 0; i < 4; ++i) CHECK(g_events[i].kind == Kind::Direct);
    const Event& r = g_events[4];
    CHECK(r.kind == Kind::Recurse);
    CHECK(r.ret == 0x5EAC9);
    CHECK(r.esp == frame - 16);
    CHECK(r.stack[0] == kOwner);
    CHECK(r.stack[1] == child);
    CHECK(r.stack[2] == kCursor);
    // The child's own frame is 0x34 + 4 bytes below its return address.
    size_t at = 5;
    check_plain_node(at, frame - 16 - 0x34, child, 2);
    // Back in the parent: its pop (5EACC), then the sibling.
    CHECK(g_events[10].target == 0x1BAA50);
    CHECK(g_events[10].ret == 0x5EAD1);
    CHECK(g_events[10].esp == frame - 4);
    at = 11;
    check_plain_node(at, frame, sibling, 3);
    CHECK(load32(kCursor) == kRecords + 48);
}

TEST_CASE("model walker: animation flags call interpolation, angles and scale with the original arguments") {
    Graph g;
    const uint32_t n = Graph::add_node(0, 0);
    Graph::record(0, 1 | 4 | 0x10);
    // 5EA23 is a signed JG: index 1 > index -1, so the angle helper gets reverse = 1 (an unsigned compare would not).
    store32(kCursor + 8, 0xFFFFFFFF);
    Cpu c = Graph::entry(n);
    const Cpu before = c;
    fake_walker(c);
    check_return(c, before);
    const uint32_t frame = kEntryEsp - 0x34;
    const uint32_t key_a = 1, key_b = 0xFFFFFFFF, weight = 0x3F000000;
    REQUIRE(g_events.size() == 11);
    const Event* e = g_events.data();
    const uint32_t expected[] = {0x1BA9C0, 0x1BAAA0, 0x14C8B0, 0x1BAAA0, 0x5D3B0, 0x1BAC50,
                                 0x14C8B0, 0x1BB270, 0x1BAAE0, 0x1BA950, 0x1BAA50};
    const uint32_t returns[] = {0x5E9DB, 0x5E9E3, 0x5EA0A, 0x5EA13, 0x5EA44, 0x5EA52,
                                0x5EA7D, 0x5EA86, 0x5EA8E, 0x5EAA2, 0x5EAD1};
    for (size_t i = 0; i < 11; ++i) {
        CAPTURE(i);
        CHECK(e[i].target == expected[i]);
        CHECK(e[i].ret == returns[i]);
    }
    // Flag 1, translation: lerp(ECX = frame + 0x1C, EDX = a's entry; stack: b's entry, weight).
    CHECK(e[2].edx == kTranslations + key_a * 12);
    CHECK(e[2].stack[0] == kTranslations + key_b * 12);
    CHECK(e[2].stack[1] == weight);
    CHECK(e[2].ecx == frame + 0x1C);
    CHECK(e[3].ecx == frame + 0x1C);
    // Flag 0x10, rotation: angles(EDX = a's entry, ECX = b's entry; stack: out, weight, reverse), then rotate_xyz
    // (ECX = out, EDX = 0).
    CHECK(e[4].edx == kRotations + key_a * 6);
    CHECK(e[4].ecx == kRotations + key_b * 6);
    CHECK(e[4].stack[0] == frame + 0x10);   // the angle buffer: ESP + 0x18 after the first two pushes
    CHECK(e[4].stack[1] == weight);
    CHECK(e[4].stack[2] == 1);
    CHECK(e[5].ecx == frame + 0x10);
    CHECK(e[5].edx == 0);
    // Flag 4, scale: lerp over the scale table saved in the argument slot.
    CHECK(e[6].edx == kScales + key_a * 12);
    CHECK(e[6].stack[0] == kScales + key_b * 12);
    CHECK(e[6].stack[1] == weight);
    CHECK(e[6].ecx == frame + 0x28);
    CHECK(e[7].ecx == frame + 0x28);
}

TEST_CASE("model walker: the handler's return is pushed before its table slot is read") {
    Graph g;
    const uint32_t n = Graph::add_node(0, 0);
    store32(n, 1);   // the handler is on
    const uint32_t return_slot = kEntryEsp - 0x34 - 12;   // after PUSH EBP, PUSH EDI, PUSH 5EAB4
    SUBCASE("a table entry elsewhere") {
        store32(kHandlerTable + 3 * 4, 0x00123450);
        Cpu c = Graph::entry(n);
        fake_walker(c);
        REQUIRE(g_events.size() == 6);
        const Event& h = g_events[4];
        CHECK(h.kind == Kind::Indirect);
        CHECK(h.target == 0x00123450);
        CHECK(h.ret == 0x5EAB4);
        CHECK(h.esp == return_slot);
        CHECK(h.stack[0] == kOwner);   // cdecl (owner, node)
        CHECK(h.stack[1] == n);
        CHECK(g_events[5].target == 0x1BAA50);
    }
    SUBCASE("a table entry that is the return slot itself") {
        // ECX * 4 + 0x1FA1B0 == the return slot: the target read is the return address the walker just pushed.
        store32(kCursor + 16, (return_slot - kHandlerTable) / 4);
        Cpu c = Graph::entry(n);
        fake_walker(c);
        REQUIRE(g_events.size() == 6);
        CHECK(g_events[4].target == 0x5EAB4);
    }
}

namespace {
void translated(Cpu& c) { c.esp += 4; }
unsigned g_angle_calls = 0;
void replaced_angle(Cpu& c) {
    ++g_angle_calls;
    CHECK(load32(c.esp) == 0x5EA44);
    c.esp += 4;   // cdecl: the walker removes the three arguments
}
}  // namespace

TEST_CASE("model walker: the installed walker reads the angle helper's slot at every call") {
    // The installed walker with the real matrix helpers, over the fixture translation of the walker, the angle helper
    // and the eight helpers. The angle slot is replaced after installation; the walker must call the replacement.
    Graph g;
    std::array<game::recomp::Function, 10> slots{};
    std::array<game::recomp::DispatchEntry, 10> entries{};
    constexpr uint32_t addresses[] = {0x5D3B0,  0x5E9B0,  0x14C8B0, 0x1BA950, 0x1BA9C0,
                                      0x1BAA50, 0x1BAAA0, 0x1BAAE0, 0x1BAC50, 0x1BB270};
    for (size_t i = 0; i < slots.size(); ++i) {
        slots[i] = &translated;
        entries[i] = {addresses[i], &translated, game::recomp::kEntryFunctionStart, &slots[i], 0};
    }
    entries[2].ret_bytes = 8;
    game::recomp::set_dispatch(entries.data(), entries.size(), "walker angle fixture");
    using xkrnl::CallConv;
    auto select = [](uint32_t address, xkrnl::NativeEntry entry, xkrnl::CallShape shape) {
        REQUIRE(native::override_with_game_row(address, entry, shape));
    };
#define WALKER_SELECT(address, function, convention)                                              \
    select(address, xkrnl::portable_adapter<&function, CallConv::convention>(),                \
           xkrnl::portable_call_shape<&function, CallConv::convention>())
    WALKER_SELECT(0x14C8B0, game::math::lerp, Fastcall);
    WALKER_SELECT(0x1BA950, game::matrix::store, Fastcall);
    WALKER_SELECT(0x1BA9C0, game::matrix::push, Cdecl);
    WALKER_SELECT(0x1BAA50, game::matrix::pop, Cdecl);
    WALKER_SELECT(0x1BAAA0, game::matrix::translate_by, Fastcall);
    WALKER_SELECT(0x1BAAE0, game::matrix::translate_back_by, Fastcall);
    WALKER_SELECT(0x1BAC50, game::matrix::rotate_xyz, Fastcall);
    WALKER_SELECT(0x1BB270, game::matrix::scale_by, Fastcall);
#undef WALKER_SELECT
    bool installed = false;
    std::string error;
    REQUIRE(native::install_model_walker(installed, error));
    REQUIRE(installed);
    slots[0] = &replaced_angle;

    // The matrix stack (kCurrentCellPointer -> cell -> identity matrix) and a zero angle table for rotate_xyz.
    store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
    store32(game::matrix::kCurrentCell, 0x100000);
    store32(game::matrix::kAngleTable, 0x110000);
    std::memset(g.memory.data() + 0x100000, 0, 0x20000);
    game::matrix::load_identity();
    std::memset(g.memory.data() + kRotations, 0, 0x100);
    std::memset(g.memory.data() + kNodes + 0x14, 0, 12);
    const uint32_t n = Graph::add_node(0, 0);
    Graph::record(0, 0x10);
    g_angle_calls = 0;
    Cpu c = Graph::entry(n);
    const Cpu before = c;
    game::recomp::find_function(0x5E9B0)(c);
    CHECK(g_angle_calls == 1);
    CHECK(c.esp == before.esp + 4);
    CHECK(load32(game::matrix::kCurrentCell) == 0x100000);   // push and pop balanced

    native::clear_overrides();
    game::recomp::set_dispatch(nullptr, 0, "");
}
