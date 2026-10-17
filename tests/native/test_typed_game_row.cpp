#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <overrides.h>
#include <typed_game_row.h>

#include <array>
#include <cstring>

#include "native_fixture.h"

namespace {
uint32_t sum_arguments(uint32_t a, uint32_t b, uint32_t c) { return a + b + c; }
uint64_t wide_result(uint32_t a) { return (uint64_t(a) << 32) | (a ^ 0x12345678u); }
float float_result(uint32_t a) { return static_cast<float>(a) * 0.25f; }

template <auto Function, xkrnl::CallConv Convention>
void compare_bridge(uint8_t* memory, uint32_t address) {
    using game::recomp::Cpu;
    std::array<uint8_t, 256> initial{};
    for (size_t i = 0; i < initial.size(); ++i) initial[i] = uint8_t(i * 17u + 3u);
    std::memcpy(memory, initial.data(), initial.size());
    const uint32_t arguments[] = {13, 17, 19};
    std::memcpy(memory + 132, arguments, sizeof arguments);
    std::memcpy(initial.data(), memory, initial.size());
    Cpu input{};
    input.eax = 0xAABBCCDD; input.ecx = 23; input.edx = 29;
    input.ebx = 31; input.ebp = 37; input.esi = 41; input.edi = 43;
    input.esp = address + 128;
    input.x87_status = 0x20; input.st0 = 1.25;
    input.xmm[3].lane[1] = 0x87654321;
    Cpu expected = input;
    native::run_game_row(expected, xkrnl::portable_adapter<Function, Convention>(),
                         xkrnl::portable_call_shape<Function, Convention>());
    std::array<uint8_t, 256> expected_memory{};
    std::memcpy(expected_memory.data(), memory, expected_memory.size());
    std::memcpy(memory, initial.data(), initial.size());
    Cpu actual = input;
    native::run_typed_game_row<Function, Convention>(actual);
    CHECK(std::memcmp(&actual, &expected, sizeof actual) == 0);
    CHECK(std::memcmp(memory, expected_memory.data(), expected_memory.size()) == 0);
}
}

TEST_CASE("typed native game rows preserve generic bridge results and guest stack residue") {
    NativeFixture fixture;
    auto* memory = static_cast<uint8_t*>(fixture.block.bytes(260));
    const auto address = test_support::GuestBlock::addr(memory);
    for (uint32_t skew = 0; skew < 4; ++skew) {
        CAPTURE(skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Cdecl>(memory + skew, address + skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Stdcall>(memory + skew, address + skew);
        compare_bridge<&sum_arguments, xkrnl::CallConv::Fastcall>(memory + skew, address + skew);
        compare_bridge<&wide_result, xkrnl::CallConv::Fastcall>(memory + skew, address + skew);
        compare_bridge<&float_result, xkrnl::CallConv::Cdecl>(memory + skew, address + skew);
    }
}
