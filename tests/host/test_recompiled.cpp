// Recompiled rows at boot (spec M13-D11, host/patch/recompiled.h): the --recompiled choice, which addresses get a JMP,
// and the JMP itself. The translations here are stand-ins: only their addresses matter.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "game/hybrid/recomp_rows.h"
#include "patch/recompiled.h"

namespace {

void f_a(game::recomp::Cpu&) {}
void f_b(game::recomp::Cpu&) {}
void f_c(game::recomp::Cpu&) {}

const game::recomp::DispatchEntry kTranslations[] = {
    {0x00011000, f_a}, {0x00011010, f_b}, {0x00011020, f_c}};

// An image of 0x100 bytes at 0x11000, and its "XBE file" copy the plan compares with.
struct Image {
    std::vector<uint8_t> file = std::vector<uint8_t>(0x100, 0xCC);
    std::vector<uint8_t> memory;
    Image() {
        for (size_t i = 0; i < 0x40; ++i) file[i] = uint8_t(0x40 + i);   // code up to 0x11040
        memory = file;
    }
    host::loader::VaSpan span() { return {memory.data(), 0x00011000, uint32_t(memory.size())}; }
    std::span<const uint8_t> original(uint32_t va, uint32_t n) const {
        return std::span<const uint8_t>(file.data() + (va - 0x00011000), n);
    }
};

}  // namespace

TEST_CASE("choose_recompiled: all, names in any case, and an unknown name") {
    std::string err;
    auto all = host::patch::choose_recompiled("all", kTranslations, err);
    REQUIRE(all);
    CHECK(all->size() == 3);
    auto some = host::patch::choose_recompiled("F_00011020, f_00011000,f_00011020", kTranslations, err);
    REQUIRE(some);
    REQUIRE(some->size() == 2);   // sorted, without the repeat
    CHECK((*some)[0].address == 0x00011000);
    CHECK((*some)[1].address == 0x00011020);
    CHECK_FALSE(host::patch::choose_recompiled("f_00011004", kTranslations, err));
    CHECK(err == "--recompiled: no translation named f_00011004");
    CHECK_FALSE(host::patch::choose_recompiled("rng_seed", kTranslations, err));
}

TEST_CASE("plan_recompiled: a patched address stays with its owner, and a JMP never cuts into other code") {
    Image image;
    image.memory[0x10] = 0xE9;   // another patch at 0x11010 (a decompiled row, say)
    // 0x11000: a known start at 0x11003 lies inside its 5 bytes. 0x11020: a 2-byte function followed by code.
    const std::vector<uint32_t> starts = {0x00011000, 0x00011003, 0x00011010, 0x00011020};
    const auto size_of = [](uint32_t address) { return address == 0x00011020 ? 2u : 0u; };
    const auto original = [&](uint32_t va, uint32_t n) { return image.original(va, n); };
    host::patch::RecompiledPlan plan =
        host::patch::plan_recompiled(kTranslations, starts, size_of, original, image.span());
    REQUIRE(plan.owned.size() == 1);
    CHECK(plan.owned[0] == 0x00011010);
    REQUIRE(plan.on.size() == 2);   // both run for calls from translations
    CHECK(plan.patched.empty());

    // With padding after the short function and no start inside the first one's bytes, both get a JMP.
    for (size_t i = 0x22; i < 0x30; ++i) image.memory[i] = image.file[i] = 0xCC;
    const std::vector<uint32_t> spaced = {0x00011000, 0x00011010, 0x00011020};
    plan = host::patch::plan_recompiled(kTranslations, spaced, size_of, original, image.span());
    REQUIRE(plan.patched.size() == 2);
    CHECK(plan.patched[0].address == 0x00011000);
    CHECK(plan.patched[1].address == 0x00011020);
}

TEST_CASE("apply_recompiled: a JMP to a stub that stores EAX, loads the translation and jumps to the entry") {
    Image image;
    const std::vector<uint32_t> starts = {0x00011000, 0x00011010, 0x00011020};
    const auto original = [&](uint32_t va, uint32_t n) { return image.original(va, n); };
    const game::recomp::DispatchEntry one[] = {kTranslations[0]};
    const host::patch::RecompiledPlan plan =
        host::patch::plan_recompiled(one, starts, [](uint32_t) { return 0u; }, original, image.span());
    host::patch::ExecArena arena;
    std::vector<host::patch::PatchRecord> log;
    std::string err;
    REQUIRE(host::patch::apply_recompiled(plan, image.span(), arena, err, &log));
    REQUIRE(log.size() == 1);
    CHECK(log[0].address == 0x00011000);
    CHECK(log[0].original == std::vector<uint8_t>{0x40, 0x41, 0x42, 0x43, 0x44});
    REQUIRE(image.memory[0] == 0xE9);
    int32_t rel;
    std::memcpy(&rel, &image.memory[1], 4);
    const uint8_t* stub = image.memory.data() + 5 + rel;
    CHECK(stub[0] == 0xA3);   // MOV [cpu.eax], EAX
    uint32_t slot, function;
    std::memcpy(&slot, stub + 1, 4);
    std::memcpy(&function, stub + 6, 4);
    CHECK(slot == uint32_t(uintptr_t(&game::hybrid::recompiled_cpu().eax)));
    CHECK(stub[5] == 0xB8);   // MOV EAX, translation
    CHECK(function == uint32_t(uintptr_t(&f_a)));
    CHECK(stub[10] == 0xE9);  // JMP the entry
}
