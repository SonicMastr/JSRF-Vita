// game::guest's service on the native host (spec M20-D2, host_native/runtime/guest_service.h): a call of a selected
// decompiled row with the row's shape runs the function directly and leaves the guest stack alone; any other call runs
// what the target's slot holds on the thread's guest stack, with the registers the hybrid host's switch gives a
// routine, and gives ESP and the caller's EBX, ESI, EDI and EBP back. The guest code is the recompiler's fixture
// translation (tests/recomp/fixtures.py).
#include <doctest/doctest.h>
#include <game/guest.h>
#include <game/recomp/runtime.h>
#include <guest_calls.h>
#include <guest_service.h>
#include <overrides.h>
#include <recomp_generated.h>
#include <typed_game_row.h>
#include <xkrnl/adapter.h>

#include <cstdint>
#include <vector>

#include "native_fixture.h"

using namespace xkrnl;

namespace {

constexpr uint32_t kAddArgs = 0x00011000;    // cdecl int(int a, int b)
constexpr uint32_t kSumDwords = 0x00011200;  // stdcall int(int* p, int n), RET 8
constexpr uint32_t kDoubleSum = 0x00011300;  // cdecl int(int a, int b): add_args(a, b) * 2

struct ServiceFixture : NativeFixture {
    ServiceFixture() { game::recomp::fixtures::register_translation(); }
    ~ServiceFixture() { native::uninstall_guest_service(); }
};

// A decompiled stand-in for add_args (cdecl, two dwords): it multiplies instead, so the tests see which ran.
uint32_t g_portable_calls = 0;
uint32_t g_portable_esp = 0;
uint32_t portable_multiply(uint32_t a, uint32_t b) {
    ++g_portable_calls;
    g_portable_esp = native::thread_cpu().esp;
    return a * b;
}

native::GuestServiceRow multiply_row() {
    return native::GuestServiceRow{kAddArgs, &native::run_typed_game_row<&portable_multiply, CallConv::Cdecl>,
                                   portable_word_invoker<&portable_multiply, CallConv::Cdecl>(), CallConv::Cdecl,
                                   portable_call_shape<&portable_multiply, CallConv::Cdecl>().stack_bytes};
}

}  // namespace

TEST_CASE("guest service: a call of a translated function runs it on the guest stack and gives ESP and registers back") {
    ServiceFixture f;
    native::install_guest_service({});
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.ebx = 0x0B;
    cpu.esi = 0x05;
    cpu.edi = 0x0D;
    cpu.ebp = 0x0E;
    CHECK(game::guest::call_cdecl(kAddArgs, {40, 2}) == 42);
    CHECK(cpu.esp == esp);
    auto* values = static_cast<int32_t*>(f.block.bytes(12));
    values[0] = 5;
    values[1] = 6;
    values[2] = 7;
    CHECK(game::guest::call_stdcall(kSumDwords, {test_support::GuestBlock::addr(values), 3}) == 18);
    CHECK(cpu.esp == esp);   // RET 8 popped them; ESP is still back
    CHECK(cpu.ebx == 0x0B);
    CHECK(cpu.esi == 0x05);
    CHECK(cpu.edi == 0x0D);
    CHECK(cpu.ebp == 0x0E);
    CHECK(native::guest_service_counts().translated == 2);
    CHECK(native::guest_service_counts().direct == 0);
}

TEST_CASE("guest service: a selected decompiled row with the call's shape runs directly, with no guest stack") {
    ServiceFixture f;
    const native::GuestServiceRow row = multiply_row();
    REQUIRE(native::override_with_game_row(kAddArgs, portable_adapter<&portable_multiply, CallConv::Cdecl>(),
                                           portable_call_shape<&portable_multiply, CallConv::Cdecl>(), row.bridge));
    native::install_guest_service({row});
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    // A sentinel where a pushed argument or return address would go: the direct call must not write it.
    game::recomp::store32(esp - 4, 0xFEEDFACE);
    game::recomp::store32(esp - 8, 0xFEEDFACE);
    g_portable_calls = 0;
    CHECK(game::guest::call_cdecl(kAddArgs, {6, 7}) == 42);
    CHECK(g_portable_calls == 1);
    CHECK(g_portable_esp == esp);   // the function ran with the caller's ESP: nothing was pushed
    CHECK(game::recomp::load32(esp - 4) == 0xFEEDFACE);
    CHECK(game::recomp::load32(esp - 8) == 0xFEEDFACE);
    CHECK(cpu.esp == esp);
    CHECK(native::guest_service_counts().direct == 1);
    CHECK(native::guest_service_counts().translated == 0);
}

TEST_CASE("guest service: a row whose shape differs from the call's, or that is not selected, runs through the slot") {
    ServiceFixture f;
    const native::GuestServiceRow row = multiply_row();
    native::install_guest_service({row});
    // Not selected: the slot still holds the translation, which adds.
    CHECK(game::guest::call_cdecl(kAddArgs, {6, 7}) == 13);
    CHECK(native::guest_service_counts().translated == 1);
    // Selected, but called as stdcall: the slot's bridge runs, on the guest stack, as translated code would call it.
    REQUIRE(native::override_with_game_row(kAddArgs, portable_adapter<&portable_multiply, CallConv::Cdecl>(),
                                           portable_call_shape<&portable_multiply, CallConv::Cdecl>(), row.bridge));
    native::install_guest_service({row});
    g_portable_calls = 0;
    CHECK(game::guest::call_stdcall(kAddArgs, {6, 7}) == 42);
    CHECK(g_portable_calls == 1);
    CHECK(native::guest_service_counts().translated == 1);
    CHECK(native::guest_service_counts().direct == 0);
    // A caller of the row from translated code still reaches it through its slot: double_sum calls add_args.
    CHECK(game::guest::call_cdecl(kDoubleSum, {6, 7}) == 84);
}

TEST_CASE("guest service: a resolved direct call stops being direct when the row's override goes") {
    ServiceFixture f;
    const native::GuestServiceRow row = multiply_row();
    REQUIRE(native::override_with_game_row(kAddArgs, portable_adapter<&portable_multiply, CallConv::Cdecl>(),
                                           portable_call_shape<&portable_multiply, CallConv::Cdecl>(), row.bridge));
    native::install_guest_service({row});
    CHECK(game::guest::call_cdecl(kAddArgs, {6, 7}) == 42);
    CHECK(game::guest::call_cdecl(kAddArgs, {6, 7}) == 42);
    CHECK(native::guest_service_counts().direct == 2);
    // clear_overrides puts the translation back and changes the slot generation: the call is resolved again.
    native::clear_overrides();
    CHECK(game::guest::call_cdecl(kAddArgs, {6, 7}) == 13);
    CHECK(native::guest_service_counts().direct == 2);
    CHECK(native::guest_service_counts().translated == 1);
}
