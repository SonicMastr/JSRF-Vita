// The native attachment simulation's installer (host_native/runtime/attachment_install.h) and its installed body. The
// installer must require all nineteen selected helper rows exactly, keep other owners and a write observer's
// translation, reject a dispatch it cannot own, and be idempotent across clear_overrides. The installed body, which
// calls the helpers through run_unobserved_typed_game_row, must leave exactly what the same body leaves when every
// helper goes through the generic run_game_row bridge.
#include <doctest/doctest.h>
#include <attachment_install.h>
#include <attachment_simulation.h>
#include <game/recomp/runtime.h>
#include <math/math.h>
#include <matrix/matrix.h>
#include <overrides.h>
#include <rng.h>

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
using game::recomp::store32;
using game::recomp::store_f32;
using xkrnl::CallConv;

void translated(Cpu& c) { c.esp += 4; }
void custom(Cpu& c) {
    c.eax = 0x12345678;
    c.esp += 4;
}
void observer(uint32_t, uint32_t) {}
void unrelated() {}

struct Row {
    uint32_t address;
    xkrnl::NativeEntry entry;
    xkrnl::CallShape shape;
};
template <auto F, CallConv C>
Row row(uint32_t address) {
    return {address, xkrnl::portable_adapter<F, C>(), xkrnl::portable_call_shape<F, C>()};
}
// The nineteen helpers, written out independently of the installer's table (game/overrides/*.inc).
const std::array<Row, 19> kRows = {{
    row<&game::rng_next_unit, CallConv::Cdecl>(0x14C2D0),
    row<&game::math::add, CallConv::Fastcall>(0x14C300),
    row<&game::math::normalize, CallConv::Fastcall>(0x14C410),
    row<&game::math::normalize_and_length, CallConv::Fastcall>(0x14C460),
    row<&game::math::subtract, CallConv::Fastcall>(0x14C4C0),
    row<&game::math::distance, CallConv::Fastcall>(0x14C530),
    row<&game::math::normalize_to, CallConv::Fastcall>(0x14C5C0),
    row<&game::math::sin_of, CallConv::Fastcall>(0x14C620),
    row<&game::math::round_float, CallConv::Cdecl>(0x14C690),
    row<&game::math::length, CallConv::Fastcall>(0x14C6B0),
    row<&game::math::add_scaled_in_place, CallConv::Fastcall>(0x14C730),
    row<&game::matrix::store, CallConv::Fastcall>(0x1BA950),
    row<&game::matrix::push, CallConv::Cdecl>(0x1BA9C0),
    row<&game::matrix::push_identity, CallConv::Cdecl>(0x1BAA00),
    row<&game::matrix::pop, CallConv::Cdecl>(0x1BAA50),
    row<&game::matrix::translate_by, CallConv::Fastcall>(0x1BAAA0),
    row<&game::matrix::transform_point, CallConv::Fastcall>(0x1BAB20),
    row<&game::matrix::transform_vector, CallConv::Fastcall>(0x1BAC00),
    row<&game::matrix::rotate_axis, CallConv::Fastcall>(0x1BAC70),
}};

// The translation: 0x15520 between two neighbours, then the nineteen helpers, sorted by address. Index 1 is 0x15520.
struct Translation {
    std::array<Function, 22> slots{};
    std::array<DispatchEntry, 22> entries{};
    Translation() {
        const uint32_t neighbours[] = {0x1551F, 0x15520, 0x15530};
        for (size_t i = 0; i < entries.size(); ++i) {
            slots[i] = &translated;
            entries[i] = {i < 3 ? neighbours[i] : kRows[i - 3].address, &translated,
                          game::recomp::kEntryFunctionStart, &slots[i], i < 3 ? 0 : kRows[i - 3].shape.popped()};
        }
        game::recomp::set_dispatch(entries.data(), entries.size(), "attachment install fixture");
    }
    ~Translation() {
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
    }
    void select(int omitted = -1) {
        for (size_t i = 0; i < kRows.size(); ++i) {
            if (int(i) == omitted) continue;
            REQUIRE(native::override_with_game_row(kRows[i].address, kRows[i].entry, kRows[i].shape));
        }
    }
    // The installer leaves everything as it was and reports a skip.
    void expect_skip() {
        const auto before = slots;
        bool installed = true;
        std::string error = "stale";
        REQUIRE(native::install_attachment(installed, error));
        CHECK_FALSE(installed);
        CHECK(error.empty());
        CHECK(slots == before);
    }
    Function expect_install() {
        const auto before = slots;
        bool installed = false;
        std::string error = "stale";
        REQUIRE(native::install_attachment(installed, error));
        CHECK(installed);
        CHECK(error.empty());
        CHECK(slots[1] != &translated);
        for (size_t i = 0; i < slots.size(); ++i)
            if (i != 1) CHECK(slots[i] == before[i]);
        return slots[1];
    }
    void expect_error() {
        const auto before = slots;
        bool installed = true;
        std::string error;
        CHECK_FALSE(native::install_attachment(installed, error));
        CHECK_FALSE(installed);
        CHECK_FALSE(error.empty());
        CHECK(slots == before);
    }
};
}  // namespace

TEST_CASE("native attachment install: every one of the nineteen helpers must be selected") {
    {
        Translation t;
        t.expect_skip();
    }
    for (int omitted = 0; omitted < 19; ++omitted) {
        CAPTURE(omitted);
        Translation t;
        t.select(omitted);
        t.expect_skip();
        const Row& r = kRows[size_t(omitted)];
        REQUIRE(native::override_with_game_row(r.address, r.entry, r.shape));
        t.expect_install();
    }
}

TEST_CASE("native attachment install: a helper of another function, shape, kind or owner keeps the translation") {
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
                t.slots[i + 3] = &custom;   // the slot changed behind the registry's back
            }
            t.expect_skip();
        }
    }
}

TEST_CASE("native attachment install: a write observer keeps the translation and leaves an owned body alone") {
    Translation t;
    t.select();
    game::recomp::g_write_hook = &observer;
    t.expect_skip();
    game::recomp::g_write_hook = nullptr;
    const Function owned = t.expect_install();
    game::recomp::g_write_hook = &observer;
    t.expect_skip();
    CHECK(t.slots[1] == owned);
    // The observer check comes before the dispatch is validated.
    t.entries[1].slot = nullptr;
    t.expect_skip();
}

TEST_CASE("native attachment install: another owner keeps 0x15520") {
    for (bool registered : {false, true}) {
        CAPTURE(registered);
        Translation t;
        t.select();
        if (registered)
            REQUIRE(native::override_with_function(0x15520, &custom));
        else
            t.slots[1] = &custom;
        t.expect_skip();
        Cpu c{};
        t.slots[1](c);
        CHECK(c.eax == 0x12345678);
        CHECK(c.esp == 4);
    }
}

TEST_CASE("native attachment install: a dispatch it cannot own is an error") {
    for (unsigned kind = 0; kind < 6; ++kind) {
        CAPTURE(kind);
        Translation t;
        t.select();
        if (kind == 0) t.entries[1].address = 0x15521;   // no 0x15520 entry
        if (kind == 1) t.entries[1].slot = nullptr;
        if (kind == 2) t.slots[1] = nullptr;
        if (kind == 3) t.entries[1].ret_bytes = 4;
        if (kind == 4) t.entries[1].ret_bytes = game::recomp::kRetUnknown;
        if (kind == 5) t.entries[1].function = nullptr;
        t.expect_error();
    }
}

TEST_CASE("native attachment install: installing twice, clearing and reinstalling") {
    Translation t;
    t.select();
    const Function owned = t.expect_install();
    CHECK(t.expect_install() == owned);
    native::clear_overrides();
    for (Function slot : t.slots) CHECK(slot == &translated);
    t.expect_skip();   // the helper rows went with clear_overrides
    t.select();
    CHECK(t.expect_install() == owned);
    REQUIRE(native::override_with_function(0x15520, &custom));   // a later owner
    t.expect_skip();
    native::clear_overrides();
    CHECK(t.slots[1] == &translated);
}

namespace {
// The reference: the same body with every helper through the generic bridge of its selected row.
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
};

// An attachment owner with `groups` groups of three records each, as 0x15520 reads it: ECX the owner (+0x38 the
// descriptor header, +0x84 the record states (0x5C each), +0x88 and +0x8C the spheres, +0x10C records per group,
// +0x110 groups, +0x114 the reset flag), descriptors of 0x6C bytes, the matrix stack, the angle table, the RNG state
// and the float constants the original reads. All values are hand-picked.
struct Scene {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x300000, 0xA5);
    Cpu cpu{};
    Scene(unsigned groups, bool reset) {
        const uintptr_t previous = xmem::base();
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        cpu.ecx = 0x1000;
        cpu.esp = 0x280014;
        cpu.eax = 0x1111; cpu.ebp = 0x2222; cpu.ebx = 0x3333; cpu.esi = 0x4444; cpu.edi = 0x5555;
        cpu.returns_float = 7;
        cpu.st0 = -1.25;
        cpu.x87_status = 0x4300;
        for (uint32_t i = 0; i < 0x120; i += 4) store32(0x1000 + i, 0);
        for (uint32_t i = 0; i < 5; ++i) store_f32(0x1004 + 4 * i, float(i + 1) / 32);
        for (uint32_t i = 0; i < 3; ++i) {
            store_f32(0x1018 + 4 * i, float(i + 1) / 8);
            store_f32(0x1028 + 4 * i, -float(i + 1) / 16);
        }
        store32(0x1038, 0x2000);
        store32(0x103C, 0x811);
        store32(0x1084, 0x8000);
        store32(0x1088, 1);
        store32(0x110C, 3);
        store32(0x1110, groups);
        store32(0x1114, reset ? 0xA5 : 0xA4);
        const uint32_t count = 1 + groups * 4;
        store32(0x2008, 0x3000);
        store32(0x201C, count);
        for (uint32_t i = 0; i < count + 2; ++i) {
            for (uint32_t j = 0; j < 0x6C; j += 4) store_f32(0x3000 + i * 0x6C + j, float(1 + (i + j) % 17) / 8);
            for (uint32_t j = 0; j < 0x5C; j += 4) store_f32(0x8000 + i * 0x5C + j, float(1 + (i + j) % 13) / 8);
            store_f32(0x3000 + i * 0x6C + 0x60, 0.5f);
            store_f32(0x8000 + i * 0x5C + 0x48, 0.5f);
            store_f32(0x8000 + i * 0x5C + 0x4C, 0.25f);
        }
        for (uint32_t i = 0; i < 3; ++i) store_f32(0x108C + i * 4, float(i + 1) / 16);
        store_f32(0x1098, 0.125f);
        store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
        store32(game::matrix::kCurrentCell, 0x100000);
        store32(game::matrix::kScratchMatrix, 0xFFFC0);
        store32(game::matrix::kAngleTable, 0x110000);
        store32(0x22E5B0, 0x120000);   // rotate_axis's K vector pointer
        for (uint32_t i = 0; i < 4; ++i) store_f32(0x120000 + i * 4, 1.0f);
        for (uint32_t i = 0; i < 16; ++i) store_f32(0x100000 + i * 4, i % 5 == 0 ? 1.0f : 0.0f);
        for (uint32_t i = 0; i < 4096; ++i) {
            store_f32(0x110000 + i * 8, float(int(i % 31) - 15) / 16);
            store_f32(0x110004 + i * 8, float(int(i % 29) - 14) / 16);
        }
        // The constants 0x15520 reads: 0, 0.5, 32768, 2^32, 16384, the RNG scale and state.
        store_f32(0x1C43D0, 0.0f);
        store_f32(0x1C4550, 0.5f);
        store_f32(0x1C4554, 32768.0f);
        store_f32(0x1C4558, 4294967296.0f);
        store_f32(0x1C455C, 16384.0f);
        store_f32(0x1E0E9C, 1.0f / 65536);
        store32(0x22E58C, 123);
        store32(cpu.esp, 0x1234ABCD);
        xmem::set_base(previous);
    }
};
}  // namespace

TEST_CASE("native attachment: the installed body leaves what the generic helper bridges leave") {
    Translation t;
    t.select();
    const Function installed = t.expect_install();
    const uintptr_t previous = xmem::base();
    g_exercised.clear();
    for (unsigned groups : {1u, 2u})
        for (bool reset : {true, false}) {
            CAPTURE(groups);
            CAPTURE(reset);
            Scene expected(groups, reset);
            Scene actual = expected;
            xmem::set_base(reinterpret_cast<uintptr_t>(expected.bytes.data()));
            native::attachment::run<ReferenceCalls>(expected.cpu);
            xmem::set_base(reinterpret_cast<uintptr_t>(actual.bytes.data()));
            installed(actual.cpu);
            CHECK(actual.cpu.esp == 0x280018);   // the bare RET
            CHECK(std::memcmp(&expected.cpu, &actual.cpu, sizeof(Cpu)) == 0);
            CHECK(actual.bytes == expected.bytes);
            // Not vacuous: the body wrote the record states.
            CHECK(std::memcmp(actual.bytes.data() + 0x8000, Scene(groups, reset).bytes.data() + 0x8000, 0x5C * 4) != 0);
        }
    xmem::set_base(previous);
    CHECK(g_exercised.size() == 19);
}
