#include <doctest/doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <xkrnl/callconv.h>

#include "patch/exec_arena.h"
#include "patch/policy.h"
#include "patch/redirect.h"
#include "patch/registry.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

using namespace host;
using xkrnl::CallConv;

namespace {

int XBOXAPI replacement_function() { return 0x5EED; }
// C++ has no implicit conversion from a function pointer to const void*, so the tests convert once here.
const void* const kReplacement = reinterpret_cast<const void*>(&replacement_function);

symbols::XdkSym row(uint32_t address, const char* name, const char* library, const char* callconv, bool redirect) {
    return {address, name, library, callconv, redirect, {0x55, 0x8B, 0xEC, 0x83, 0xEC}};
}

}  // namespace

TEST_CASE("Registry checks kernel ordinals and calling conventions against the export table") {
    patch::Registry reg;
    std::string err;
    CHECK(reg.add_kernel(187, kReplacement, CallConv::Stdcall, err));        // NtClose
    CHECK_FALSE(reg.add_kernel(187, kReplacement, CallConv::Stdcall, err));  // twice
    CHECK(err.find("already") != std::string::npos);
    CHECK_FALSE(reg.add_kernel(156, kReplacement, CallConv::None, err));     // KeTickCount is data
    CHECK_FALSE(reg.add_kernel(5, kReplacement, CallConv::Stdcall, err));    // not imported by JSRF
    CHECK_FALSE(reg.add_kernel(160, kReplacement, CallConv::Stdcall, err));  // KfRaiseIrql is fastcall
    CHECK(err.find("fastcall") != std::string::npos);
    REQUIRE(reg.kernel(187) != nullptr);
    CHECK(reg.kernel(187)->name == "NtClose");
    CHECK(reg.kernel(187)->target == uint32_t(uintptr_t(kReplacement)));
    CHECK(reg.kernel(160) == nullptr);

    CHECK(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    CHECK_FALSE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    REQUIRE(reg.xdk("XInitDevices") != nullptr);
    CHECK(reg.xdk("XGetDevices") == nullptr);
    CHECK(reg.kernel_size() == 1);
    CHECK(reg.xdk_size() == 1);
    CHECK(std::string(patch::callconv_name(CallConv::Fastcall)) == "fastcall");
}

TEST_CASE("decide_xdk: registered, native XAPI, trapped hardware libraries, untouched internals (spec M2 §3.3)") {
    patch::Registry reg;
    std::string err;
    REQUIRE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    REQUIRE(reg.add_xdk("D3DDevice_Swap", kReplacement, CallConv::Stdcall, err));
    using patch::XdkOutcome;
    CHECK(patch::decide_xdk(row(1, "Internal", "XAPILIB", "unknown", false), ".text", reg) == XdkOutcome::Untouched);
    CHECK(patch::decide_xdk(row(1, "XInitDevices", "XAPILIB", "stdcall", true), "XPP", reg) == XdkOutcome::Registered);
    CHECK(patch::decide_xdk(row(1, "CreateThread", "XAPILIB", "unknown", true), ".text", reg) == XdkOutcome::Native);
    CHECK(patch::decide_xdk(row(1, "XInputOpen", "XAPILIB", "unknown", true), "XPP", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "Direct3D_CreateDevice", "D3D8", "unknown", true), "D3D", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "DirectSoundCreate", "DSOUND", "unknown", true), "DSOUND", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "XGWriteSurfaceOrTextureToXPR", "XGRAPHC", "unknown", true), ".text", reg) == XdkOutcome::Trapped);
    CHECK(patch::decide_xdk(row(1, "D3DDevice_Swap", "D3D8", "stdcall", true), "D3D", reg) == XdkOutcome::Registered);
}

TEST_CASE("runs_original: the game's own code runs when the row is untouched or native, not behind a JMP") {
    using patch::XdkOutcome;
    CHECK(patch::runs_original(XdkOutcome::Untouched));
    CHECK(patch::runs_original(XdkOutcome::Native));
    CHECK_FALSE(patch::runs_original(XdkOutcome::Registered));
    CHECK_FALSE(patch::runs_original(XdkOutcome::Trapped));
}

TEST_CASE("plan_xdk takes each row's section from functions.csv, and patched_functions lists what gets a JMP") {
    const auto dir = std::filesystem::temp_directory_path() / "jsrf_policy_test";
    std::filesystem::create_directories(dir);
    auto write = [&](const char* name, const std::string& text) { std::ofstream(dir / name, std::ios::binary) << text; };
    write("functions.csv",
          "address,size,name,section,origin\n"
          "0x00147F53,82,CreateThread,.text,xdk\n"
          "0x001BD5FA,5,XInitDevices,XPP,xdk\n"
          "0x0018E460,64,Direct3D_CreateDevice,D3D,xdk\n");
    write("xdk.csv",
          "address,name,library,callconv,redirect,prologue\n"
          "0x00147F53,CreateThread,XAPILIB,unknown,yes,558BEC8B45\n"
          "0x001BD5FA,XInitDevices,XAPILIB,unknown,yes,558BEC83EC\n"
          "0x0018E460,Direct3D_CreateDevice,D3D8,unknown,yes,558BEC83EC\n");
    write("fs_accesses.csv", "address,length,bytes,disasm,fs_offset,function_address,function,class\n");
    write("kernel_imports.csv", "slot,thunk_address,ordinal,name\n");
    symbols::SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(dir, err), err);

    const auto plan = patch::plan_xdk(db, patch::Registry{});
    REQUIRE(plan.size() == 3);
    CHECK(plan[0].outcome == patch::XdkOutcome::Native);    // CreateThread: XAPILIB in .text
    CHECK(plan[1].outcome == patch::XdkOutcome::Trapped);   // XInitDevices: XPP, not registered
    CHECK(plan[2].outcome == patch::XdkOutcome::Trapped);   // D3D8
    CHECK(patch::patched_functions(plan) == std::set<uint32_t>{0x001BD5FA, 0x0018E460});
    std::filesystem::remove_all(dir);
}

TEST_CASE("apply_xdk_plan leaves native code alone, traps or jumps to the replacement, and checks callconv") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    uint8_t* code = arena.alloc(0x30);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t prologue[5] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
    for (uint32_t off : {0x00u, 0x10u, 0x20u}) std::memcpy(code + off, prologue, 5);
    const loader::VaSpan span{code, va, 0x30};
    std::vector<symbols::XdkSym> rows = {
        row(va, "CreateThread", "XAPILIB", "unknown", true),
        row(va + 0x10, "XInputOpen", "XAPILIB", "unknown", true),
        row(va + 0x20, "XInitDevices", "XAPILIB", "stdcall", true),
    };
    patch::Registry reg;
    std::string err;
    REQUIRE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    const std::vector<patch::XdkDecision> plan = {
        {&rows[0], patch::XdkOutcome::Native},
        {&rows[1], patch::XdkOutcome::Trapped},
        {&rows[2], patch::XdkOutcome::Registered},
    };
    patch::XdkCounts counts;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(patch::apply_xdk_plan(plan, reg, span, traps, counts, err, &log), err);
    CHECK(counts.native == 1);
    CHECK(counts.trapped == 1);
    CHECK(counts.registered == 1);
    CHECK(std::memcmp(code, prologue, 5) == 0);   // native: untouched
    CHECK(code[0x10] == 0xE9);
    CHECK(code[0x20] == 0xE9);
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).name == "XInputOpen");
    REQUIRE(log.size() == 2);
    // The registered JMP lands on the replacement: calling the patched function runs it.
    CHECK(reinterpret_cast<int(XBOXAPI*)()>(code + 0x20)() == 0x5EED);

    // A registered function whose xdk.csv callconv was never checked in Ghidra is refused.
    std::memcpy(code + 0x20, prologue, 5);
    rows[2].callconv = "unknown";
    CHECK_FALSE(patch::apply_xdk_plan({{&rows[2], patch::XdkOutcome::Registered}}, reg, span, traps, counts, err));
    CHECK(err.find("callconv") != std::string::npos);
}

TEST_CASE("unused_xdk_registrations names registered functions the plan never replaces") {
    patch::Registry reg;
    std::string err;
    REQUIRE(reg.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    REQUIRE(reg.add_xdk("XInitDevicez", kReplacement, CallConv::Stdcall, err));     // misspelled: matches no row
    REQUIRE(reg.add_xdk("Internal", kReplacement, CallConv::Stdcall, err));         // redirect=no: Untouched

    const symbols::XdkSym rows[] = {
        row(1, "XInitDevices", "XAPILIB", "stdcall", true),
        row(2, "Internal", "XAPILIB", "stdcall", false),
    };
    const std::vector<patch::XdkDecision> plan = {
        {&rows[0], patch::decide_xdk(rows[0], "XPP", reg)},
        {&rows[1], patch::decide_xdk(rows[1], ".text", reg)},
    };
    CHECK(patch::unused_xdk_registrations(plan, reg) == std::vector<std::string>{"Internal", "XInitDevicez"});

    patch::Registry used;
    REQUIRE(used.add_xdk("XInitDevices", kReplacement, CallConv::Stdcall, err));
    const std::vector<patch::XdkDecision> used_plan = {{&rows[0], patch::XdkOutcome::Registered}};
    CHECK(patch::unused_xdk_registrations(used_plan, used).empty());
}
