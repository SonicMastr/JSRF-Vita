#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <material_record_install.h>
#include <matrix/matrix.h>
#include <overrides.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;
using xkrnl::CallConv;
void translated_record(Cpu& c) { c.esp += 4; }
void other_record(Cpu& c) { c.eax = 123; c.esp += 4; }
void record_observer(uint32_t, uint32_t) {}

struct RecordTranslation {
    // Own low guest globals as well as scratch: 5C840 reads 251D40..251D6C
    // and the real matrix helpers read 264C04. No kernel is needed here.
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x300000);
    uintptr_t previous_base = xmem::base();
    std::array<game::recomp::Function, 9> slots{};
    std::array<game::recomp::DispatchEntry, 9> entries{};
    static constexpr uint32_t helpers[] = {0x1BA9C0, 0x1BAA50, 0x1BAAA0, 0x1BAB20};
    RecordTranslation() {
        xmem::set_base(reinterpret_cast<uintptr_t>(memory.data()));
        constexpr uint32_t addresses[] = {
            0x200, 0x300, 0x400, 0x476C0, 0x5C840, 0x1BA9C0, 0x1BAA50, 0x1BAAA0, 0x1BAB20};
        for (size_t i = 0; i < slots.size(); ++i) {
            slots[i] = &translated_record;
            entries[i] = {addresses[i], &translated_record, game::recomp::kEntryFunctionStart, &slots[i], 0};
        }
        game::recomp::set_dispatch(entries.data(), entries.size(), "material record install fixture");
    }
    ~RecordTranslation() {
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
        xmem::set_base(previous_base);
    }
    static xkrnl::NativeEntry adapter(size_t index) {
        switch (index) {
        case 0: return xkrnl::portable_adapter<&game::matrix::push, CallConv::Cdecl>();
        case 1: return xkrnl::portable_adapter<&game::matrix::pop, CallConv::Cdecl>();
        case 2: return xkrnl::portable_adapter<&game::matrix::translate_by, CallConv::Fastcall>();
        default: return xkrnl::portable_adapter<&game::matrix::transform_point, CallConv::Fastcall>();
        }
    }
    static xkrnl::CallShape shape(size_t index) {
        switch (index) {
        case 0: return xkrnl::portable_call_shape<&game::matrix::push, CallConv::Cdecl>();
        case 1: return xkrnl::portable_call_shape<&game::matrix::pop, CallConv::Cdecl>();
        case 2: return xkrnl::portable_call_shape<&game::matrix::translate_by, CallConv::Fastcall>();
        default: return xkrnl::portable_call_shape<&game::matrix::transform_point, CallConv::Fastcall>();
        }
    }
    void select(int omitted = -1) {
        for (size_t i = 0; i < 4; ++i)
            if (int(i) != omitted)
                REQUIRE(native::override_with_game_row(helpers[i], adapter(i), shape(i)));
    }
    Cpu setup(uint32_t count = 0) {
        store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
        store32(game::matrix::kCurrentCell, 0x280000);
        game::matrix::load_identity();
        // Record arguments and live object tables, as in the 5C840 oracle.
        store32(0x251D6C, 0x1100); store32(0x1100, 0x1200);
        store32(0x1200 + 0x9C, 0x200); store32(0x1200 + 0x144, 0x300);
        store32(0x1300 + 4, 0x1400); store32(0x1400, 0x1500); store32(0x1500 + 0x58, 0x400);
        store32(0x1000 + 0xC, 0x1600); store32(0x1000 + 0x10, count);
        store32(0x1600 + 0xC, 17);
        auto* position = xmem::host<game::matrix::Vector3>(0x1000 + 0x54);
        *position = {2.0f, 3.0f, 4.0f};
        *xmem::host<game::matrix::Vector3>(0x1000 + 0x14) = {5.0f, 6.0f, 7.0f};
        Cpu c{};
        c.esp = 0x20000; c.eax = 11; c.ecx = 12; c.edx = 13;
        c.ebx = 14; c.ebp = 15; c.esi = 16; c.edi = 18;
        store32(c.esp, 0xBADCAFE); store32(c.esp + 8, 0x1000); store32(c.esp + 4, 0x1300);
        return c;
    }
};

bool accepted = false;
unsigned queries = 0, material_callbacks = 0, draw_callbacks = 0;
game::recomp::Function* mutable_query_slot = nullptr;
void clip_record(Cpu& c) {
    CHECK(load32(c.esp) == 0x5C884);
    CHECK(load32(c.esp + 4) == 0x1100);
    const auto* point = xmem::host<game::matrix::Vector3>(load32(c.esp + 8));
    CHECK(point->x == 2.0f); CHECK(point->y == 3.0f); CHECK(point->z == 4.0f);
    c.eax = accepted ? 1 : 0;
    c.esp += 12;
}
void query_current(Cpu& c) {
    ++queries;
    CHECK(load32(c.esp) == (queries == 2 ? 0x5C920 : 0x5C938));
    CHECK(load32(c.esp + 4) == 17);
    CHECK(c.ecx == 0x1300);
    c.eax = 20 + queries;
    c.esp += 8;
}
void query_first(Cpu& c) {
    ++queries;
    CHECK(load32(c.esp) == 0x5C90D);
    CHECK(load32(c.esp + 4) == 17);
    CHECK(c.ecx == 0x1300);
    *mutable_query_slot = &query_current;
    c.eax = 21;
    c.esp += 8;
}
void material_callback(Cpu& c) {
    ++material_callbacks;
    CHECK(load32(c.esp) == 0x5C948);
    CHECK(load32(c.esp + 4) == 0x1100);
    CHECK(load32(c.esp + 8) == 0);
    CHECK(load32(c.esp + 12) == 23);
    c.esp += 16;
}
void draw_callback(Cpu& c) {
    ++draw_callbacks;
    CHECK(load32(c.esp) == 0x5C95B);
    CHECK(load32(c.esp + 4) == 0x1400);
    CHECK(game::matrix::current().m[3][0] == 5.0f);
    CHECK(game::matrix::current().m[3][1] == 6.0f);
    CHECK(game::matrix::current().m[3][2] == 7.0f);
    c.esp += 20;
}
}

TEST_CASE("native material record requires every selected helper") {
    for (int omitted = 0; omitted < 4; ++omitted) {
        RecordTranslation fixture;
        fixture.select(omitted);
        bool installed = true; std::string error = "stale";
        REQUIRE(native::install_material_record(installed, error));
        CHECK_FALSE(installed); CHECK(error.empty());
        CHECK(game::recomp::find_function(0x5C840) == &translated_record);
        REQUIRE(native::override_with_game_row(RecordTranslation::helpers[omitted],
            RecordTranslation::adapter(size_t(omitted)), RecordTranslation::shape(size_t(omitted))));
        REQUIRE(native::install_material_record(installed, error));
        CHECK(installed); CHECK(error.empty());
        const auto entry = game::recomp::find_function(0x5C840);
        CHECK(entry != &translated_record);
        REQUIRE(native::install_material_record(installed, error));
        CHECK(installed); CHECK(game::recomp::find_function(0x5C840) == entry);
        native::clear_overrides();
        CHECK(game::recomp::find_function(0x5C840) == &translated_record);
        fixture.select();
        REQUIRE(native::install_material_record(installed, error));
        CHECK(installed);
    }
}

TEST_CASE("native material record checks all helper adapters shapes and live slots") {
    for (size_t helper = 0; helper < 4; ++helper) {
        for (int mismatch = 0; mismatch < 6; ++mismatch) {
            RecordTranslation fixture; fixture.select();
            const uint32_t address = RecordTranslation::helpers[helper];
            auto shape = RecordTranslation::shape(helper);
            if (mismatch == 0) ++shape.stack_bytes;
            if (mismatch == 1) shape.callee_pops = !shape.callee_pops;
            if (mismatch == 2) shape.result_in_eax = !shape.result_in_eax;
            if (mismatch == 3) shape.result_in_edx = !shape.result_in_edx;
            const auto adapter = RecordTranslation::adapter(mismatch == 4 ? (helper + 1) % 4 : helper);
            REQUIRE(native::override_with_game_row(address, adapter, shape));
            if (mismatch == 5) REQUIRE(native::override_with_function(address, &other_record));
            bool installed = true; std::string error;
            REQUIRE(native::install_material_record(installed, error));
            CHECK_FALSE(installed); CHECK(error.empty());
            CHECK(game::recomp::find_function(0x5C840) == &translated_record);
        }
    }
}

TEST_CASE("native material record preserves competing ownership and skips write observers") {
    RecordTranslation fixture; fixture.select();
    bool installed = true; std::string error = "stale";
    REQUIRE(native::override_with_function(0x5C840, &other_record));
    REQUIRE(native::install_material_record(installed, error));
    CHECK_FALSE(installed); CHECK(error.empty());
    CHECK(game::recomp::find_function(0x5C840) == &other_record);
    native::clear_overrides(); fixture.select();
    game::recomp::g_write_hook = &record_observer;
    REQUIRE(native::install_material_record(installed, error));
    CHECK_FALSE(installed); CHECK(error.empty());
    CHECK(game::recomp::find_function(0x5C840) == &translated_record);
}

TEST_CASE("native material record rejects incompatible entry and query slots") {
    for (int invalid = 0; invalid < 7; ++invalid) {
        RecordTranslation fixture; fixture.select();
        if (invalid == 0) fixture.entries[4].address = 0x5C841;
        if (invalid == 1) fixture.entries[4].slot = nullptr;
        if (invalid == 2) fixture.entries[4].ret_bytes = 4;
        if (invalid == 3) fixture.entries[3].address = 0x476C1;
        if (invalid == 4) fixture.entries[3].slot = nullptr;
        if (invalid == 5) fixture.slots[3] = nullptr;
        if (invalid == 6) fixture.entries[4].ret_bytes = game::recomp::kRetUnknown;
        bool installed = true; std::string error;
        CHECK_FALSE(native::install_material_record(installed, error));
        CHECK_FALSE(installed); CHECK_FALSE(error.empty());
        CHECK(fixture.slots[4] == &translated_record);
    }
}

TEST_CASE("native material record executes real helpers callbacks current query and tail return") {
    for (int path = 0; path < 3; ++path) {
        RecordTranslation fixture; fixture.select();
        fixture.slots[0] = &clip_record; fixture.slots[1] = &material_callback;
        fixture.slots[2] = &draw_callback; fixture.slots[3] = &query_first;
        mutable_query_slot = &fixture.slots[3];
        queries = material_callbacks = draw_callbacks = 0;
        accepted = path != 0;
        Cpu c = fixture.setup(path == 2 ? 1 : 0);
        const auto before = c;
        bool installed = false; std::string error;
        REQUIRE(native::install_material_record(installed, error)); REQUIRE(installed);
        game::recomp::find_function(0x5C840)(c);
        CHECK(c.esp == before.esp + 4);
        CHECK(c.ebx == before.ebx); CHECK(c.ebp == before.ebp);
        CHECK(c.esi == before.esi); CHECK(c.edi == before.edi);
        CHECK(c.returns_float == 0);
        CHECK(load32(before.esp) == 0xBADCAFE);
        CHECK(load32(game::matrix::kCurrentCell) == 0x280000);
        CHECK(game::matrix::current().m[3][0] == 0.0f);
        CHECK(queries == (path == 2 ? 3 : 0));
        CHECK(material_callbacks == (path == 2 ? 1 : 0));
        CHECK(draw_callbacks == (path == 2 ? 1 : 0));
        if (path == 2) { CHECK(load32(0x251D54) == 22); CHECK(load32(0x251D40) == 1); }
    }
}
