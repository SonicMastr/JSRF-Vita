#include <doctest/doctest.h>
#include <overrides.h>
#include <game/recomp/cpu.h>
#include <array>
#include <cstring>
#include <vector>
#include "native_fixture.h"

namespace {
using game::recomp::Cpu;
std::vector<uint32_t> writes;
std::vector<uint32_t> before;
uint32_t entry_pop = 0;
void observe(uint32_t address, uint32_t size) {
    CHECK(size == 4);
    writes.push_back(address);
    before.push_back(game::recomp::load32(address));
}
void result_entry(xkrnl::GuestFrame& frame) {
    frame.eax = 0x91827364; frame.edx = 0x81928374;
    frame.ecx = 0xFFFFFFFF; frame.esp += 4 + entry_pop;
    frame.st0 = 1.25; frame.returns_float = 1;
}
struct HookScope {
    game::recomp::WriteHook prior = game::recomp::g_write_hook;
    ~HookScope() { game::recomp::g_write_hook = prior; }
};
Cpu registers(uint32_t esp) {
    Cpu c;
    c.esp = esp; c.eax = 0xA0A0A0A0; c.ecx = 0xC0C0C0C0; c.edx = 0xD0D0D0D0;
    c.ebp = 0xB0B0B0B0; c.esi = 0x51515151; c.edi = 0x71717171;
    return c;
}
}

TEST_CASE("native stack residue batching preserves unaligned bytes and tracking order") {
    NativeFixture fixture;
    auto* storage = static_cast<uint8_t*>(fixture.block.bytes(256));
    const auto base = test_support::GuestBlock::addr(storage);
    HookScope hook;
    for (uint32_t alignment = 0; alignment < 4; ++alignment)
    for (uint32_t args : {0u, 4u, 8u, 24u})
    for (bool result_eax : {false, true}) for (bool pops : {false, true}) {
        CAPTURE(alignment); CAPTURE(args); CAPTURE(result_eax); CAPTURE(pops);
        const uint32_t e = base + 128 + alignment;
        xkrnl::CallShape shape;
        shape.stack_bytes = args; shape.result_in_eax = result_eax;
        shape.result_in_edx = true; shape.callee_pops = pops;
        entry_pop = pops ? args : 0;
        std::memset(storage, 0xCC, 256);
        auto fast = registers(e);
        game::recomp::g_write_hook = nullptr;
        native::run_game_row(fast, result_entry, shape);
        std::array<uint8_t, 256> expected;
        std::memcpy(expected.data(), storage, 256);
        std::memset(storage, 0xCC, 256);
        auto tracked = registers(e);
        writes.clear(); before.clear(); game::recomp::g_write_hook = observe;
        native::run_game_row(tracked, result_entry, shape);
        CHECK(std::memcmp(expected.data(), storage, 256) == 0);
        CHECK(tracked.eax == fast.eax); CHECK(tracked.edx == fast.edx);
        CHECK(tracked.ecx == 0xC0C0C0C0);
        CHECK(tracked.esp == e + 4 + entry_pop); CHECK(tracked.st0 == 1.25);
        CHECK(tracked.returns_float == 1);
        // M14-D10 register keeper: saves descend, copied arguments ascend,
        // switch saves descend, then the callee-popped final copy is zeroed.
        std::vector<uint32_t> order;
        uint32_t p = e;
        if (!result_eax) order.push_back(p -= 4);
        order.push_back(p -= 4); order.push_back(p -= 4);
        for (uint32_t i = 0; i < args; i += 4) order.push_back(p - args + i);
        const uint32_t keeper = p - args - 4;
        for (uint32_t i = 0; i < 32; i += 4) order.push_back(keeper - i);
        if (pops && args) order.push_back(keeper + args);
        CHECK(writes == order);
        REQUIRE(before.size() == order.size());
        // Every first write observes the old bytes; the final overwrite
        // observes the copied argument, proving the hook precedes mutation.
        for (auto value : before) CHECK(value == 0xCCCCCCCC);
        // The switch's save area keeps ECX, and 0 where EDX and EAX were (spec M14-D10).
        CHECK(game::recomp::load32(keeper - 28) == 0);
        CHECK(game::recomp::load32(keeper - 24) == 0xC0C0C0C0);
        CHECK(game::recomp::load32(keeper - 20) == 0);
        CHECK(game::recomp::load32(keeper - 16) == 0x71717171);
        CHECK(game::recomp::load32(keeper - 12) == 0x51515151);
        CHECK(game::recomp::load32(keeper - 8) == 0xB0B0B0B0);
        CHECK(game::recomp::load32(keeper - 4) == 0);
        CHECK(game::recomp::load32(keeper) == 0);
    }
    game::recomp::g_write_hook = nullptr;
    for (uint32_t alignment = 0; alignment < 4; ++alignment) for (uint32_t args : {0u, 4u, 24u}) {
        const uint32_t e = base + 128 + alignment;
        entry_pop = args;
        std::memset(storage, 0xCC, 256);
        auto fast = registers(e);
        native::run_adapter(fast, result_entry);
        std::array<uint8_t, 256> expected; std::memcpy(expected.data(), storage, 256);
        std::memset(storage, 0xCC, 256);
        auto tracked = registers(e);
        writes.clear(); before.clear(); game::recomp::g_write_hook = observe;
        native::run_adapter(tracked, result_entry);
        CHECK(std::memcmp(expected.data(), storage, 256) == 0);
        CHECK(tracked.esp == e + 4 + args); CHECK(tracked.ecx == e + args);
        CHECK(tracked.eax == 0x91827364); CHECK(tracked.edx == 0x81928374);
        std::vector<uint32_t> order;
        for (uint32_t i = 4; i <= 28; i += 4) order.push_back(e - i);
        order.push_back(e + args);
        CHECK(writes == order);
        for (auto value : before) CHECK(value == 0xCCCCCCCC);
        game::recomp::g_write_hook = nullptr;
    }
}
