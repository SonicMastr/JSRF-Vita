#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <matrix/matrix.h>
#include <math/math.h>
#include <model_walker_install.h>
#include <overrides.h>

#include <array>
#include <cstring>
#include <string>

#include "native_fixture.h"

namespace {
void translated(game::recomp::Cpu& c) { c.esp += 4; }
void different_owner(game::recomp::Cpu& c) { c.eax = 123; c.esp += 4; }
void observer(uint32_t, uint32_t) {}

struct WalkerTranslation : NativeFixture {
    // M16 native-hierarchy: walker, dynamic angle helper, eight owned math rows.
    std::array<game::recomp::Function, 10> slots{};
    std::array<game::recomp::DispatchEntry, 10> entries{};
    WalkerTranslation() {
        constexpr uint32_t addresses[] = {
            0x5D3B0, 0x5E9B0, 0x14C8B0, 0x1BA950, 0x1BA9C0,
            0x1BAA50, 0x1BAAA0, 0x1BAAE0, 0x1BAC50, 0x1BB270};
        for (size_t i = 0; i < slots.size(); ++i) {
            slots[i] = &translated;
            entries[i] = {addresses[i], &translated, game::recomp::kEntryFunctionStart, &slots[i], 0};
        }
        entries[2].ret_bytes = 8;
        game::recomp::set_dispatch(entries.data(), entries.size(), "walker install fixture");
    }
    ~WalkerTranslation() {
        // Dispatch entries must remain alive while reset restores their slots.
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
    }
    template<auto F, xkrnl::CallConv C> void helper(uint32_t address) {
        REQUIRE(native::override_with_game_row(address, xkrnl::portable_adapter<F, C>(),
                                               xkrnl::portable_call_shape<F, C>()));
    }
    void helpers(bool include_pop = true) {
        using xkrnl::CallConv;
        helper<&game::math::lerp, CallConv::Fastcall>(0x14C8B0);
        helper<&game::matrix::store, CallConv::Fastcall>(0x1BA950);
        helper<&game::matrix::push, CallConv::Cdecl>(0x1BA9C0);
        if (include_pop) helper<&game::matrix::pop, CallConv::Cdecl>(0x1BAA50);
        helper<&game::matrix::translate_by, CallConv::Fastcall>(0x1BAAA0);
        helper<&game::matrix::translate_back_by, CallConv::Fastcall>(0x1BAAE0);
        helper<&game::matrix::rotate_xyz, CallConv::Fastcall>(0x1BAC50);
        helper<&game::matrix::scale_by, CallConv::Fastcall>(0x1BB270);
    }
};
}

TEST_CASE("native model walker requires the selected owned helper mappings") {
    WalkerTranslation fixture;
    std::string error;
    bool installed = true;
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    fixture.helpers(false);
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    fixture.helper<&game::matrix::pop, xkrnl::CallConv::Cdecl>(0x1BAA50);
    REQUIRE(native::install_model_walker(installed, error));
    CHECK(installed);
    CHECK(game::recomp::find_function(0x5E9B0) != &translated);
    REQUIRE(native::install_model_walker(installed, error));
    CHECK(installed);
    // Execute the installed null-root path, including its deliberately smaller
    // save area. The full recursive/real-helper oracle is retained privately.
    auto* stack = static_cast<uint8_t*>(fixture.block.bytes(256));
    std::array<uint8_t, 256> expected_stack{};
    std::memset(stack, 0xA5, 256);
    const uint32_t zero = 0;
    // 5E9B4 loads [saved ESP+0x30], i.e. entry ESP+8, for the root.
    std::memcpy(stack + 136, &zero, sizeof zero);
    std::memcpy(expected_stack.data(), stack, 256);
    game::recomp::Cpu cpu{};
    cpu.esp = test_support::GuestBlock::addr(stack) + 128;
    cpu.ebp = 0x12345678;
    cpu.returns_float = 1;
    auto expected = cpu;
    expected.esp += 4;
    expected.returns_float = 0;
    std::memcpy(expected_stack.data() + 88, &cpu.ebp, sizeof cpu.ebp);
    game::recomp::find_function(0x5E9B0)(cpu);
    CHECK(std::memcmp(&cpu, &expected, sizeof cpu) == 0);
    CHECK(std::memcmp(stack, expected_stack.data(), 256) == 0);
    native::clear_overrides();
    CHECK(game::recomp::find_function(0x5E9B0) == &translated);
}

TEST_CASE("native model walker preserves another owner and rejects observers or wrong ABI") {
    WalkerTranslation fixture;
    fixture.helpers();
    std::string error;
    bool installed = true;
    REQUIRE(native::override_with_function(0x5E9B0, &different_owner));
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    CHECK(game::recomp::find_function(0x5E9B0) == &different_owner);
    native::clear_overrides();
    fixture.helpers();
    game::recomp::g_write_hook = &observer;
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    game::recomp::g_write_hook = nullptr;
    fixture.entries[1].ret_bytes = 4;
    CHECK_FALSE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    CHECK_FALSE(error.empty());
    CHECK(game::recomp::find_function(0x5E9B0) == &translated);
}

TEST_CASE("native model walker detects replaced helper slots and missing dynamic angle slots") {
    WalkerTranslation fixture;
    fixture.helpers();
    std::string error;
    bool installed = true;
    REQUIRE(native::override_with_function(0x1BAA50, &different_owner));
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    native::clear_overrides();
    fixture.helpers();
    fixture.entries[0].slot = nullptr;
    CHECK_FALSE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    CHECK_FALSE(error.empty());
}

TEST_CASE("native model walker checks helper call shape and tracks direct override resets") {
    WalkerTranslation fixture;
    fixture.helpers();
    fixture.helper<&game::matrix::pop, xkrnl::CallConv::Stdcall>(0x1BAA50);
    bool installed = true;
    std::string error;
    REQUIRE(native::install_model_walker(installed, error));
    CHECK_FALSE(installed);
    CHECK_FALSE(native::override_with_function(0x5E9B0, nullptr));
    CHECK_FALSE(native::override_with_function(0xABCDE, &different_owner));
    REQUIRE(native::override_with_function(0x5E9B0, &different_owner));
    game::recomp::Cpu cpu{};
    game::recomp::find_function(0x5E9B0)(cpu);
    CHECK(cpu.eax == 123);
    CHECK(cpu.esp == 4);
    native::clear_overrides();
    CHECK(game::recomp::find_function(0x5E9B0) == &translated);
}
