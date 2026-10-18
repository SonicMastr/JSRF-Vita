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

void f_d(game::recomp::Cpu&) {}
void f_e(game::recomp::Cpu&) {}

constexpr uint32_t kCallOnlyStart = game::recomp::kEntryFunctionStart | game::recomp::kEntryCallOnly;
const game::recomp::DispatchEntry kTranslations[] = {
    {0x00011000, f_a, kCallOnlyStart}, {0x00011010, f_b, kCallOnlyStart}, {0x00011020, f_c, kCallOnlyStart}};
// A start that code jumps or falls into (0x0007DAEE is one), and an entry inside a function.
const game::recomp::DispatchEntry kOnlyFromTranslations[] = {
    {0x00011030, f_d, game::recomp::kEntryFunctionStart}, {0x00011038, f_e, 0}};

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
        host::patch::plan_recompiled(kTranslations, kTranslations, starts, size_of, original, image.span());
    REQUIRE(plan.owned.size() == 1);
    CHECK(plan.owned[0] == 0x00011010);
    REQUIRE(plan.on.size() == 2);   // both run for calls from translations
    CHECK(plan.patched.empty());

    // With padding after the short function and no start inside the first one's bytes, both get a JMP.
    for (size_t i = 0x22; i < 0x30; ++i) image.memory[i] = image.file[i] = 0xCC;
    const std::vector<uint32_t> spaced = {0x00011000, 0x00011010, 0x00011020};
    plan = host::patch::plan_recompiled(kTranslations, kTranslations, spaced, size_of, original, image.span());
    REQUIRE(plan.patched.size() == 2);
    CHECK(plan.patched[0].address == 0x00011000);
    CHECK(plan.patched[1].address == 0x00011020);
}

TEST_CASE("plan_recompiled: an entry code jumps into is never patched, and always on whether chosen or not") {
    Image image;
    const std::vector<uint32_t> starts = {0x00011000, 0x00011010, 0x00011020, 0x00011030, 0x00011038};
    const auto original = [&](uint32_t va, uint32_t n) { return image.original(va, n); };
    std::vector<game::recomp::DispatchEntry> all(std::begin(kTranslations), std::end(kTranslations));
    all.insert(all.end(), std::begin(kOnlyFromTranslations), std::end(kOnlyFromTranslations));
    const game::recomp::DispatchEntry chosen[] = {kTranslations[0], kOnlyFromTranslations[0]};
    const host::patch::RecompiledPlan plan =
        host::patch::plan_recompiled(chosen, all, starts, [](uint32_t) { return 0u; }, original, image.span());
    REQUIRE(plan.on.size() == 3);   // the chosen call-only start, and both entries only translations reach
    CHECK(plan.on[0].address == 0x00011000);
    CHECK(plan.on[1].address == 0x00011030);
    CHECK(plan.on[2].address == 0x00011038);
    REQUIRE(plan.patched.size() == 1);
    CHECK(plan.patched[0].address == 0x00011000);
}

TEST_CASE("plan_recompiled: a call-only start inside another translation's code is never patched") {
    // As Ghidra's FUN_00100000 lies inside 0x000FFFD0's MOVZX at 0x000FFFFF: the translation of 0x11000 decoded 0x14
    // bytes of code from its entry with no gap, which covers 0x11010, so a JMP there would cut into its instructions
    // (a stale translation could still call 0x11010 a call-only start). It runs for calls from translations only.
    Image image;
    for (size_t i = 0x22; i < 0x30; ++i) image.memory[i] = image.file[i] = 0xCC;
    const game::recomp::DispatchEntry translations[] = {
        {0x00011000, f_a, kCallOnlyStart, nullptr, 0, 0x14}, {0x00011010, f_b, kCallOnlyStart, nullptr, 0, 0x10},
        {0x00011020, f_c, kCallOnlyStart, nullptr, 0, 2}};
    const std::vector<uint32_t> starts = {0x00011000, 0x00011010, 0x00011020};
    const auto original = [&](uint32_t va, uint32_t n) { return image.original(va, n); };
    const host::patch::RecompiledPlan plan = host::patch::plan_recompiled(
        translations, translations, starts, [](uint32_t a) { return a == 0x00011020 ? 2u : 0u; }, original,
        image.span());
    REQUIRE(plan.on.size() == 3);
    REQUIRE(plan.patched.size() == 2);
    CHECK(plan.patched[0].address == 0x00011000);
    CHECK(plan.patched[1].address == 0x00011020);   // 0x11010's code ends at 0x11020: no start lies inside it
    REQUIRE(plan.inside.size() == 1);
    CHECK(plan.inside[0] == 0x00011010);
}

TEST_CASE("apply_recompiled: a JMP to a stub that stores EAX, loads the row's address and jumps to the entry") {
    Image image;
    const std::vector<uint32_t> starts = {0x00011000, 0x00011010, 0x00011020};
    const auto original = [&](uint32_t va, uint32_t n) { return image.original(va, n); };
    const game::recomp::DispatchEntry one[] = {kTranslations[0]};
    const host::patch::RecompiledPlan plan =
        host::patch::plan_recompiled(one, one, starts, [](uint32_t) { return 0u; }, original, image.span());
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
    CHECK(stub[5] == 0xB8);   // MOV EAX, the row's address
    CHECK(function == 0x00011000u);
    CHECK(stub[10] == 0xE9);  // JMP the entry
}
