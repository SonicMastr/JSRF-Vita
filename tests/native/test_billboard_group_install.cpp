// The native billboard group's installer (host_native/runtime/billboard_group_install.h; spec M18-D8, plan Task T6.2)
// and its installed bodies. The installer must require all six selected helper rows exactly, keep the translations
// for a write observer or another owner of any of the three entries, reject a dispatch it cannot own (an entry
// missing, without a slot, or with another RET n than the original's 4, 0 and 4), and be idempotent across
// clear_overrides. The installed bodies, which bind the helpers through run_unobserved_typed_game_row, call 0x000C29C0
// through its slot and predict 0x000C2FE0 for the children's +0x30 method, must leave exactly what the same bodies
// leave with every helper through the generic run_game_row bridge and every other call through call_indirect, and
// must follow a later owner of either slot.
#include <doctest/doctest.h>
#include <billboard_group.h>
#include <billboard_group_install.h>
#include <game/recomp/runtime.h>
#include <math/math.h>
#include <matrix/matrix.h>
#include <overrides.h>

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
using namespace native::billboard_group;

void translated(Cpu& c) { c.esp += 4; }
void custom(Cpu& c) {
    c.eax = 0x12345678;
    c.esp += 4;
}
void observer(uint32_t, uint32_t) {}
void unrelated() {}

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
float as_float(uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

struct Row {
    uint32_t address;
    xkrnl::NativeEntry entry;
    xkrnl::CallShape shape;
};
template <auto F, CallConv C>
Row row(uint32_t address) {
    return {address, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>()};
}
// The six helpers, written out independently of the installer's table (game/overrides/{math,matrix}.inc).
const std::array<Row, 6> kRows = {{
    row<&game::math::absolute, CallConv::Cdecl>(0x0014C7F0),
    row<&game::matrix::push, CallConv::Cdecl>(0x001BA9C0),
    row<&game::matrix::pop, CallConv::Cdecl>(0x001BAA50),
    row<&game::matrix::translate_by, CallConv::Fastcall>(0x001BAAA0),
    row<&game::matrix::transform_point, CallConv::Fastcall>(0x001BAB20),
    row<&game::matrix::rotate_y, CallConv::Fastcall>(0x001BB330),
}};

// Guest code the bodies call indirectly, as dispatch entries (the scene's renderer, models and children).
constexpr uint32_t kModelDraw = 0x00047690;     // a model's +0x14: thiscall, two values (RET 8)
constexpr uint32_t kOtherDraw = 0x000C2560;     // a child's +0x30 of another class, and +0x38: thiscall (RET)
constexpr uint32_t kNearDraw = 0x000C25D0;      // a child's +0x3C: thiscall (RET)
constexpr uint32_t kRenderState = 0x001508B0;   // the renderer's +0x128: stdcall, this and two values (RET 0Ch)
constexpr uint32_t kSphereTest = 0x00153C50;    // the renderer's +0x9C: stdcall, this and the centre (RET 8)

// Each writes what it was called with into the guest memory the scene compares, so a call missed, added or made with
// other registers changes the bytes.
uint32_t g_log = 0x00280100;   // the next log dword (guest)
void log_call(uint32_t tag, const Cpu& c) {
    store32(g_log, tag);
    store32(g_log + 4, c.ecx);
    store32(g_log + 8, load32(c.esp + 4));
    g_log += 12;
}
void model_draw(Cpu& c) {
    log_call(1, c);
    c.eax = 0xD0000000u | load32(c.esp + 4);
    c.esp += 12;
}
void other_draw(Cpu& c) {
    log_call(2, c);
    c.edx = 0x2222;
    c.esp += 4;
}
void near_draw(Cpu& c) {
    log_call(3, c);
    c.esp += 4;
}
void render_state(Cpu& c) {
    log_call(4, c);
    store32(g_log - 4, load32(c.esp + 8) + load32(c.esp + 12));
    c.eax = 0;
    c.esp += 16;
}
void sphere_test(Cpu& c) {
    // Visible when the transformed centre's x is not negative.
    log_call(5, c);
    c.eax = as_float(load32(load32(c.esp + 8))) >= 0 ? 1u : 0u;
    c.ecx = 0x5555;
    c.esp += 12;
}

// The translation: the three bodies' entries, the five guest callees and the six helpers, sorted by address.
struct Translation {
    static constexpr size_t kCount = 14;
    std::array<Function, kCount> slots{};
    std::array<DispatchEntry, kCount> entries{};
    Translation() {
        struct Entry { uint32_t address; Function function; uint32_t ret; };
        const Entry list[kCount] = {
            {kModelDraw, &model_draw, 8},  {kOtherDraw, &other_draw, 0}, {kNearDraw, &near_draw, 0},
            {kLevel, &translated, 4},      {kDrawChild, &translated, 0}, {kDrawGroup, &translated, 4},
            {0x0014C7F0, &translated, 0},  {kRenderState, &render_state, 12}, {kSphereTest, &sphere_test, 8},
            {0x001BA9C0, &translated, 0},  {0x001BAA50, &translated, 0}, {0x001BAAA0, &translated, 0},
            {0x001BAB20, &translated, 0},  {0x001BB330, &translated, 0},
        };
        for (size_t i = 0; i < kCount; ++i) {
            slots[i] = list[i].function;
            entries[i] = {list[i].address, list[i].function, game::recomp::kEntryFunctionStart, &slots[i],
                          list[i].ret};
        }
        game::recomp::set_dispatch(entries.data(), entries.size(), "billboard group install fixture");
    }
    ~Translation() {
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
    }
    size_t index(uint32_t address) const {
        for (size_t i = 0; i < kCount; ++i)
            if (entries[i].address == address) return i;
        FAIL("no entry");
        return 0;
    }
    void select(int omitted = -1) {
        for (size_t i = 0; i < kRows.size(); ++i) {
            if (int(i) == omitted) continue;
            REQUIRE(native::override_with_game_row(kRows[i].address, kRows[i].entry, kRows[i].shape));
        }
    }
    bool owns_none() const {
        return slots[index(kLevel)] == &translated && slots[index(kDrawChild)] == &translated &&
               slots[index(kDrawGroup)] == &translated;
    }
    void expect_skip() {
        const auto before = slots;
        bool installed = true;
        std::string error = "stale";
        REQUIRE(native::install_billboard_group(installed, error));
        CHECK_FALSE(installed);
        CHECK(error.empty());
        CHECK(slots == before);
    }
    // Installs, checks that exactly the three slots changed, and returns them (level, child, group).
    std::array<Function, 3> expect_install() {
        const auto before = slots;
        bool installed = false;
        std::string error = "stale";
        REQUIRE(native::install_billboard_group(installed, error));
        CHECK(installed);
        CHECK(error.empty());
        const size_t mine[] = {index(kLevel), index(kDrawChild), index(kDrawGroup)};
        for (size_t i = 0; i < kCount; ++i) {
            if (std::find(std::begin(mine), std::end(mine), i) != std::end(mine))
                CHECK(slots[i] != &translated);
            else
                CHECK(slots[i] == before[i]);
        }
        return {slots[mine[0]], slots[mine[1]], slots[mine[2]]};
    }
    void expect_error() {
        const auto before = slots;
        bool installed = true;
        std::string error;
        CHECK_FALSE(native::install_billboard_group(installed, error));
        CHECK_FALSE(installed);
        CHECK_FALSE(error.empty());
        CHECK(slots == before);
    }
};
}  // namespace

TEST_CASE("native billboard group install: every one of the six helpers must be selected") {
    {
        Translation t;
        t.expect_skip();
    }
    for (int omitted = 0; omitted < 6; ++omitted) {
        CAPTURE(omitted);
        Translation t;
        t.select(omitted);
        t.expect_skip();
        const Row& r = kRows[size_t(omitted)];
        REQUIRE(native::override_with_game_row(r.address, r.entry, r.shape));
        const auto owned = t.expect_install();
        CHECK(owned[0] != owned[1]);
        CHECK(owned[1] != owned[2]);
    }
}

TEST_CASE("native billboard group install: a helper of another function, shape, kind or owner keeps the translations") {
    for (size_t i = 0; i < kRows.size(); ++i) {
        for (unsigned kind = 0; kind < 7; ++kind) {
            CAPTURE(i);
            CAPTURE(kind);
            Translation t;
            t.select();
            const Row& r = kRows[i];
            xkrnl::CallShape shape = r.shape;
            if (kind == 0) {
                const xkrnl::NativeEntry wrong = xkrnl::portable_adapter<&unrelated, CallConv::Cdecl>();
                REQUIRE(native::override_with_game_row(r.address, wrong, shape));
            } else if (kind <= 4) {
                if (kind == 1) shape.stack_bytes += 4;
                if (kind == 2) shape.callee_pops = !shape.callee_pops;
                if (kind == 3) shape.result_in_eax = !shape.result_in_eax;
                if (kind == 4) shape.result_in_edx = !shape.result_in_edx;
                REQUIRE(native::override_with_game_row(r.address, r.entry, shape));
            } else if (kind == 5) {
                REQUIRE(native::override_with_adapter(r.address, r.entry));   // a plain adapter, not a game row
            } else {
                t.slots[t.index(r.address)] = &custom;   // the slot changed behind the registry's back
            }
            t.expect_skip();
            CHECK(t.owns_none());
        }
    }
}

TEST_CASE("native billboard group install: a write observer keeps the translations and leaves owned bodies alone") {
    Translation t;
    t.select();
    game::recomp::g_write_hook = &observer;
    t.expect_skip();
    game::recomp::g_write_hook = nullptr;
    const auto owned = t.expect_install();
    game::recomp::g_write_hook = &observer;
    t.expect_skip();
    CHECK(t.slots[t.index(kDrawGroup)] == owned[2]);
    // The observer check comes before the dispatch is validated.
    t.entries[t.index(kDrawGroup)].slot = nullptr;
    t.expect_skip();
}

TEST_CASE("native billboard group install: another owner of any of the three keeps all three translations") {
    for (uint32_t address : {kLevel, kDrawChild, kDrawGroup}) {
        for (bool registered : {false, true}) {
            CAPTURE(address);
            CAPTURE(registered);
            Translation t;
            t.select();
            if (registered)
                REQUIRE(native::override_with_function(address, &custom));
            else
                t.slots[t.index(address)] = &custom;
            t.expect_skip();
            CHECK(t.slots[t.index(address)] == &custom);
            for (uint32_t other : {kLevel, kDrawChild, kDrawGroup})
                if (other != address) CHECK(t.slots[t.index(other)] == &translated);
        }
    }
}

TEST_CASE("native billboard group install: a dispatch it cannot own is an error") {
    // The originals' RET n: 0x000C29C0 RET 4, 0x000C2FE0 RET, 0x000C3A60 RET 4.
    for (uint32_t address : {kLevel, kDrawChild, kDrawGroup}) {
        for (unsigned kind = 0; kind < 6; ++kind) {
            CAPTURE(address);
            CAPTURE(kind);
            Translation t;
            t.select();
            DispatchEntry& e = t.entries[t.index(address)];
            if (kind == 0) e.address += 1;   // no entry there (the table stays sorted)
            if (kind == 1) e.slot = nullptr;
            if (kind == 2) t.slots[t.index(address)] = nullptr;
            if (kind == 3) e.ret_bytes = address == kDrawChild ? 4 : 0;
            if (kind == 4) e.ret_bytes = game::recomp::kRetUnknown;
            if (kind == 5) e.function = nullptr;
            if (kind == 0) game::recomp::set_dispatch(t.entries.data(), t.entries.size(), "moved entry");
            t.expect_error();
        }
    }
}

TEST_CASE("native billboard group install: installing twice, clearing and reinstalling") {
    Translation t;
    t.select();
    const auto owned = t.expect_install();
    CHECK(t.expect_install() == owned);
    native::clear_overrides();
    CHECK(t.owns_none());
    t.expect_skip();   // the helper rows went with clear_overrides
    t.select();
    CHECK(t.expect_install() == owned);
    REQUIRE(native::override_with_function(kDrawChild, &custom));   // a later owner of one of them
    t.expect_skip();   // reported as a skip; the bodies installed before stay in the other two slots (the header)
    native::clear_overrides();
    CHECK(t.owns_none());
}

namespace {
// The reference: the same bodies with every helper through the generic bridge of its selected row, 0x000C29C0 and the
// predicted 0x000C2FE0 as the bodies themselves, every other indirect call through call_indirect.
std::set<uint32_t> g_exercised;
struct ReferenceCalls {
    template <uint32_t Target, class Registers>
    static void helper(Registers& r, Cpu& c) {
        c.eax = r.eax; c.ecx = r.ecx; c.edx = r.edx; c.ebx = r.ebx; c.esp = r.esp; c.ebp = r.ebp; c.esi = r.esi;
        c.edi = r.edi;
        call<Target>(c);
        r.eax = c.eax; r.ecx = c.ecx; r.edx = c.edx; r.ebx = c.ebx; r.esp = c.esp; r.ebp = c.ebp; r.esi = c.esi;
        r.edi = c.edi;
    }
    template <uint32_t Target>
    static void call(Cpu& c) {
        g_exercised.insert(Target);
        if (Target == kLevel) {
            level<ReferenceCalls>(c);
            return;
        }
        const auto it = std::find_if(kRows.begin(), kRows.end(), [](const Row& r) { return r.address == Target; });
        REQUIRE(it != kRows.end());
        native::run_game_row(c, it->entry, it->shape);
    }
    static void indirect(Cpu& c, uint32_t target) {
        g_exercised.insert(target);
        if (target == kDrawChild) {
            draw_child<ReferenceCalls>(c);
            return;
        }
        game::recomp::call_indirect(c, target);
    }
};

constexpr uint32_t kGroup = 0x1000;
constexpr uint32_t kChildren = 0x2000;      // 0x100 apart
constexpr uint32_t kVtables = 0x6000;       // 0x40 apart
constexpr uint32_t kModels = 0x8000;        // 0x100 apart
constexpr uint32_t kRecords = 0xA000;       // 0x100 apart
constexpr uint32_t kModelVtable = 0xC000;
constexpr uint32_t kModelTable = 0xC100;
constexpr uint32_t kTableHolder = 0xC200;
constexpr uint32_t kRenderer = 0xC300;
constexpr uint32_t kRendererVtable = 0xC400;
constexpr uint32_t kEntryEsp = 0x00280014;

// A group of children at increasing distances along z, as 0x000C3A60 reads it, over a real matrix stack and angle
// table: every level (0 beyond 400.0, outside the sphere test, 1, 2, 3), hidden ones, one of another class (its +0x30
// is not 0x000C2FE0), and depths around the third pass's 50.0. The camera's matrix translates by (0, 0, -40) and turns
// a little about Y, so the depth is the transformed point's. All values are hand-picked.
struct Scene {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x300000, 0xA5);
    Cpu cpu{};
    Scene() {
        const uintptr_t previous = xmem::base();
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        struct Child { float x, z; uint32_t flags; bool other; };
        const Child children[] = {
            {1.0f, 10.0f, 0, false},     {2.0f, 30.0f, 0, false},   {-30.0f, 60.0f, 0, false},  // outside the sphere
            {4.0f, 89.0f, 0, false},     {5.0f, 90.5f, 2, false},   {6.0f, 200.0f, 0, false},
            {7.0f, 360.0f, 0, false},    {8.0f, 380.0f, 0x10, false}, {9.0f, 500.0f, 0, false},
            {10.0f, 20.0f, 0, true},     {11.0f, 50.0f, 0x13, false}, {12.0f, 45.0f, 0, false},
        };
        const uint32_t count = sizeof children / sizeof children[0];
        store32(kGroup + 0x44, kChildren);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t ch = kChildren + i * 0x100, vtable = kVtables + i * 0x40;
            store32(ch, vtable);
            store32(vtable + 0x30, children[i].other ? kOtherDraw : kDrawChild);
            store32(vtable + 0x38, kOtherDraw);
            store32(vtable + 0x3C, kNearDraw);
            store32(ch + 0x04, bits(0.25f * float(i)));   // the position translate_by adds
            store32(ch + 0x08, bits(0.0f));
            store32(ch + 0x0C, bits(1.0f));
            store32(ch + 0x30, children[i].flags);
            store32(ch + 0x40, 0x1234 * i);                // the angle
            store32(ch + 0x48, bits(42.0f));
            store32(ch + 0x4C, children[i].other ? 2u : 0u);
            store32(ch + 0x60, i);
            store32(ch + 0x6C, 0x6C000000u + i);
            store32(ch + 0x7C, 0x7C000000u + i);
            store32(ch + 0x80, 0x80000000u + i);
            store32(ch + 0xC8, i + 1 < count ? ch + 0x100 : 0);
            const uint32_t model = kModels + i * 0x100, record = kRecords + i * 0x100;
            store32(kModelTable + 4 * i, model);
            store32(model, kModelVtable);
            store32(model + 0x0C, record);
            store32(record + 0x54, bits(children[i].x));
            store32(record + 0x58, bits(0.5f));
            store32(record + 0x5C, bits(children[i].z));
            store32(record + 0x60, 0x0F0F0F0Fu);
        }
        store32(kModelVtable + 0x14, kModelDraw);
        store32(0x00257CEC, kTableHolder);
        store32(kTableHolder + 0xC0, kModelTable);
        store32(0x00251D6C, kRenderer);
        store32(kRenderer, kRendererVtable);
        store32(kRendererVtable + 0x128, kRenderState);
        store32(kRendererVtable + 0x9C, kSphereTest);
        store32(0x001CCA24, bits(50.0f));
        store32(0x001CA43C, bits(400.0f));
        store32(0x001C4BA4, bits(15.0f));
        store32(0x001CA438, bits(300.0f));
        store32(0x001CA434, bits(0.01f));
        // The matrix stack: the current matrix at 0x100000, translating by (0, 0, -40) after a small turn about Y.
        store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
        store32(game::matrix::kCurrentCell, 0x100000);
        store32(game::matrix::kAngleTable, 0x110000);
        const float camera[16] = {0.96f, 0, -0.28f, 0, 0, 1, 0, 0, 0.28f, 0, 0.96f, 0, 0, 0, -40.0f, 1};
        for (uint32_t i = 0; i < 16; ++i) store32(0x100000 + 4 * i, bits(camera[i]));
        for (uint32_t i = 0; i < 4096; ++i) {
            store32(0x110000 + i * 8, bits(float(int(i % 31) - 15) / 16));
            store32(0x110004 + i * 8, bits(float(int(i % 29) - 14) / 16));
        }
        cpu.ecx = kGroup;
        cpu.esp = kEntryEsp;
        cpu.eax = 0x1111; cpu.edx = 0x3333; cpu.ebx = 0x4444; cpu.ebp = 0x2222; cpu.esi = 0x6666; cpu.edi = 0x7777;
        cpu.returns_float = 1;
        cpu.st0 = -1.25;
        cpu.x87_status = 0x4300;
        store32(kEntryEsp, 0x1234ABCD);
        store32(kEntryEsp + 4, 0);
        xmem::set_base(previous);
    }
};

void run_scene(Scene& s, Function f) {
    const uintptr_t previous = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(s.bytes.data()));
    g_log = 0x00280100;
    f(s.cpu);
    xmem::set_base(previous);
}
void reference_group(Cpu& c) { draw_group<ReferenceCalls>(c); }
}  // namespace

TEST_CASE("native billboard group: the installed bodies leave what the generic helper bridges leave") {
    Translation t;
    t.select();
    const auto owned = t.expect_install();
    g_exercised.clear();
    Scene expected, actual;
    run_scene(expected, &reference_group);
    run_scene(actual, game::recomp::find_function(kDrawGroup));
    CHECK(owned[2] == game::recomp::find_function(kDrawGroup));
    CHECK(actual.cpu.esp == kEntryEsp + 8);   // RET 4
    CHECK(std::memcmp(&expected.cpu, &actual.cpu, sizeof(Cpu)) == 0);
    CHECK(actual.bytes == expected.bytes);
    // Not vacuous: every helper and callee ran, the levels were written, and each level occurs.
    for (uint32_t target : {0x0014C7F0u, 0x001BA9C0u, 0x001BAA50u, 0x001BAAA0u, 0x001BAB20u, 0x001BB330u, kLevel,
                            kDrawChild, kModelDraw, kOtherDraw, kNearDraw, kRenderState, kSphereTest}) {
        CAPTURE(target);
        CHECK(g_exercised.count(target) == 1);
    }
    std::set<uint32_t> levels;
    for (uint32_t i = 0; i < 12; ++i) {
        uint32_t level_value;
        std::memcpy(&level_value, actual.bytes.data() + kChildren + i * 0x100 + 0x4C, 4);
        levels.insert(level_value);
    }
    CHECK(levels == std::set<uint32_t>{0, 1, 2, 3});
}

TEST_CASE("native billboard group: the installed bodies follow a later owner of 0x000C2FE0 or 0x000C29C0") {
    // The bodies read both slots at each call: a function installed there afterwards runs in place of the body.
    for (uint32_t address : {kDrawChild, kLevel}) {
        CAPTURE(address);
        Translation t;
        t.select();
        t.expect_install();
        // The custom function stands for 0x000C2FE0 (bare RET) or 0x000C29C0 (RET 4) and counts its calls.
        static uint32_t calls;
        calls = 0;
        const Function stand_in = address == kDrawChild ? Function([](Cpu& c) { ++calls; c.esp += 4; })
                                                        : Function([](Cpu& c) { ++calls; c.eax = 0; c.esp += 8; });
        t.slots[t.index(address)] = stand_in;
        Scene s;
        run_scene(s, game::recomp::find_function(kDrawGroup));
        CHECK(s.cpu.esp == kEntryEsp + 8);
        CHECK(calls == 11);   // every child but the one of another class
    }
}
