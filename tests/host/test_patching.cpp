#include <doctest/doctest.h>

#include <cstring>
#include <memory>
#include <vector>

#include <xkrnl/callconv.h>

#include "loader/kernel_thunks.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"
#include "patch/registry.h"
#include "patch/trap.h"
#include "runtime/fs_tls.h"

using namespace host;

namespace {
uint32_t g_id = 0xFFFFFFFF;
void record(uint32_t id, uint32_t) {
    g_id = id;
}
uint32_t rd(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}
void wr(uint8_t* p, uint32_t v) {
    std::memcpy(p, &v, 4);
}
long XBOXAPI registered_close(void*) { return 0; }
}  // namespace

TEST_CASE("patch_kernel_thunks swaps ordinals for trap stubs and data storage") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    std::vector<uint8_t> mem(0x100, 0);
    const loader::VaSpan span{mem.data(), 0x11000, 0x100};
    wr(&mem[0x40], 0x800000BB);   // NtClose (function)
    wr(&mem[0x44], 0x8000009C);   // KeTickCount (data)
    wr(&mem[0x48], 0);
    std::vector<std::unique_ptr<uint8_t[]>> blocks;   // the test's own storage for data exports
    const loader::DataExportStorage storage = [&blocks](const xkrnl::KernelExport& e) -> void* {
        blocks.push_back(std::make_unique<uint8_t[]>(e.data_size));
        return blocks.back().get();
    };
    patch::Registry registry;
    loader::KernelThunkCounts counts;
    std::string err;
    REQUIRE_MESSAGE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err), err);
    CHECK(counts.trapped == 1);
    CHECK(counts.data == 1);
    CHECK(counts.implemented == 0);
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).kind == patch::TrapKind::Kernel);
    CHECK(traps.info(0).name == "NtClose");
    CHECK(traps.info(0).value == 187);
    CHECK((rd(&mem[0x40]) & 0x80000000u) == 0);   // now a stub address, not an ordinal
    const auto* tick = reinterpret_cast<const uint8_t*>(uintptr_t(rd(&mem[0x44])));
    REQUIRE(blocks.size() == 1);
    CHECK(tick == blocks[0].get());
    CHECK(rd(tick) == 0);

    wr(&mem[0x40], 0x80000005);   // ordinal 5 is not imported by JSRF
    CHECK_FALSE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err));
    CHECK(err.find("unknown kernel ordinal 5") != std::string::npos);
    wr(&mem[0x40], 0x00401000);   // no high bit: already patched / not a thunk
    CHECK_FALSE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err));

    // A registered ordinal points straight at the implementation instead of a trap stub.
    REQUIRE(registry.add_kernel(187, reinterpret_cast<const void*>(&registered_close), xkrnl::CallConv::Stdcall, err));
    wr(&mem[0x40], 0x800000BB);
    wr(&mem[0x44], 0x8000009C);
    REQUIRE_MESSAGE(loader::patch_kernel_thunks(span, 0x11040, registry, traps, storage, counts, err), err);
    CHECK(counts.implemented == 1);
    CHECK(counts.trapped == 0);
    CHECK(rd(&mem[0x40]) == uint32_t(uintptr_t(&registered_close)));
}

TEST_CASE("apply_xdk_plan verifies prologues and jumps into traps") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    uint8_t* code = arena.alloc(0x20);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t prologue[5] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
    std::memcpy(code, prologue, 5);
    const loader::VaSpan span{code, va, 0x20};
    std::vector<symbols::XdkSym> xdk = {
        {va, "D3DDevice_Swap", "D3D8", "stdcall", true, {0x55, 0x8B, 0xEC, 0x83, 0xEC}},
        {va + 0x10, "Internal", "D3D8", "unknown", false, {0x90, 0x90, 0x90, 0x90, 0x90}},
    };
    const std::vector<patch::XdkDecision> plan = {{&xdk[0], patch::XdkOutcome::Trapped},
                                                  {&xdk[1], patch::XdkOutcome::Untouched}};
    patch::XdkCounts counts;
    std::string err;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(patch::apply_xdk_plan(plan, patch::Registry{}, span, traps, counts, err, &log), err);
    CHECK(code[0] == 0xE9);
    // The patch log keeps the 5 bytes the JMP overwrote (spec §12.2 item 5), so the patch could be undone.
    REQUIRE(log.size() == 1);
    CHECK(log[0].address == va);
    CHECK(log[0].original == std::vector<uint8_t>(prologue, prologue + 5));
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).name == "D3DDevice_Swap");
    CHECK(traps.info(0).value == va);

    patch::set_trap_handler(&record);
    g_id = 0xFFFFFFFF;
    reinterpret_cast<void(__cdecl*)()>(code)();   // jmp -> stub -> handler -> back here
    CHECK(g_id == 0);
    patch::set_trap_handler(nullptr);

    // A second pass sees E9 instead of the prologue and must refuse.
    CHECK_FALSE(patch::apply_xdk_plan(plan, patch::Registry{}, span, traps, counts, err, &log));
    CHECK(err.find("prologue mismatch") != std::string::npos);
    CHECK(log.size() == 1);   // the refused pass logged nothing new
}

TEST_CASE("apply_fs_rewrites rewrites kpcr sites, skips tib and patched, rejects stray dynamic") {
    patch::ExecArena arena;
    uint8_t* code = arena.alloc(0x40);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t load28[7] = {0x64, 0xA1, 0x28, 0, 0, 0, 0xC3};   // mov eax, fs:[0x28]; ret
    const uint8_t push0[7] = {0x64, 0xFF, 0x35, 0, 0, 0, 0};       // push fs:[0] (tib)
    std::memcpy(code, load28, 7);
    std::memcpy(code + 0x10, push0, 7);
    std::memcpy(code + 0x20, load28, 7);                           // inside a "patched" function
    const loader::VaSpan span{code, va, 0x40};
    auto site = [&](uint32_t off, const uint8_t* b, uint32_t len, int64_t disp, uint32_t func, const char* cls) {
        symbols::FsAccess a;
        a.address = va + off;
        a.length = len;
        a.bytes.assign(b, b + len);
        a.fs_offset = disp;
        a.function_address = func;
        a.cls = cls;
        return a;
    };
    std::vector<symbols::FsAccess> sites = {
        site(0x00, load28, 6, 0x28, va, "kpcr"),
        site(0x10, push0, 7, 0, va + 0x10, "tib"),
        site(0x20, load28, 6, 0x28, va + 0x20, "kpcr"),
    };
    const std::set<uint32_t> patched = {va + 0x20};
    size_t n = 0;
    std::string err;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(
        patch::apply_fs_rewrites(sites, patched, span, arena, runtime::fake_kpcr_tls_slot(), n, err, &log), err);
    CHECK(n == 1);
    // Only the rewritten site is logged, with its original 6 instruction bytes (spec §12.2 item 5).
    REQUIRE(log.size() == 1);
    CHECK(log[0].address == va);
    CHECK(log[0].original == std::vector<uint8_t>(load28, load28 + 6));
    CHECK(code[0x00] == 0xE8);                          // rewritten
    CHECK(std::memcmp(code + 0x10, push0, 7) == 0);     // tib: untouched
    CHECK(std::memcmp(code + 0x20, load28, 7) == 0);    // patched function: untouched

    alignas(16) static uint8_t kpcr[0x100] = {};
    wr(kpcr + 0x28, 0x600DF00D);
    runtime::set_current_fake_kpcr(kpcr);
    CHECK(reinterpret_cast<uint32_t(__cdecl*)()>(code)() == 0x600DF00D);

    std::vector<symbols::FsAccess> stray = {site(0x30, push0, 7, -1, 0, "dynamic")};
    CHECK_FALSE(patch::apply_fs_rewrites(stray, {}, span, arena, runtime::fake_kpcr_tls_slot(), n, err));
    CHECK(err.find("dynamic") != std::string::npos);
}
