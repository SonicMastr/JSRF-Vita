#include "boot.h"

#include <windows.h>
#include <xmem/guest.h>
#include <rhi/frame_census.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "loader/address_space.h"
#include "loader/kernel_thunks.h"
#include "loader/loader.h"
#include "frame_recorder.h"
#include "frame_stats.h"
#include "gxm_identities.h"
#include "gxm_options.h"
#include "game/hybrid/guest_services.h"
#include "game/hybrid/kernel_services.h"
#include "game/hybrid/recomp_rows.h"
#include "game/hybrid/x87_exact.h"
#include "loader/xbe_header.h"
#include "lockstep/cri_glue.h"
#include "lockstep/frame_lockstep.h"
#include "lockstep/game_patches.h"
#include "lockstep/watchdog.h"
#include "lockstep/zcache.h"
#include "log.h"
#include "pacing/draw_tick.h"
#include "pacing/game_tick.h"
#include "patch/ab_harness.h"
#include "patch/fs_rewrite.h"
#include "patch/game_replacements.h"
#include "patch/policy.h"
#include "patch/recompiled.h"
#include "patch/recompiled_ab.h"
#include "patch/redirect.h"
#include "patch/registry.h"
#include "patch/trap.h"
#include "render_loop.h"
#include "render_stall.h"
#include "run_measurements.h"
#include "run_setup.h"
#include "runtime/crash.h"
#include "runtime/fs_tls.h"
#include "runtime/guest_exit.h"
#include "runtime/host_runtime.h"
#include "runtime/stall_watchdog.h"
#include "symbols/csv.h"
#include "util/file.h"
#include "xbe/xbe.h"
#include <rhi/rhi.h>
#include <xapi/input.h>
#include <xapi/time.h>
#include <xapi/xpp.h>
#include <xd3d8/xd3d8.h>
#include <xdsound/xdsound.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

namespace host {
namespace {

constexpr uint32_t kExpectedTitleId = 0x5345000A;  // Jet Set Radio Future (NTSC-U), spec §4
constexpr uint32_t kExpectedVersion = 1;           // certificate version, spec §4
constexpr UINT kTrapExitCode = 0x7A;               // spec §6.3 "a distinct code"; the integration test expects it

// The trap handler is a plain function pointer (it is called from asm), so it reaches the symbol and trap
// tables through this global. boot() sets it before any guest code runs. The runtime is never freed
// (HostRuntime::create), so the pointer stays valid for the life of the process.
const runtime::HostRuntime* g_runtime = nullptr;

// Called by every trap stub (spec §6.3): log the trap, then stop the process. This is not a crash
// context, so it uses the normal logger.
void on_trap(uint32_t id, uint32_t return_address) {
    log::write(log::Level::Error, "%s",
               patch::format_trap(g_runtime->traps().info(id), return_address, &g_runtime->symbols()).c_str());
    log::flush();
    if (IsDebuggerPresent()) __debugbreak();
    ExitProcess(kTrapExitCode);
}

std::string describe_cert(const xbe::Certificate& c) {
    return "title " + symbols::hex8(c.title_id) + " version " + std::to_string(c.version) + " region " +
           std::to_string(c.region);
}

// The kernel's log lines go to the host log at the same level.
void kernel_log(xkrnl::LogLevel level, const char* message) {
    log::Level l = log::Level::Info;
    if (level == xkrnl::LogLevel::Warn) l = log::Level::Warn;
    if (level == xkrnl::LogLevel::Error) l = log::Level::Error;
    log::write(l, "%s", message);
}

// The kernel's deadlock report (spec M4b-D5, amendment A11): it has logged `lockstep: deadlock ...` already.
void on_lockstep_failed(const char*) {
    runtime::end_process(4, "lockstep: stopped (exit code 4)");
}

// game::kernel's fatal service (spec M11-D2, D4): decompiled code reached a path its survey showed was dead, or a
// kernel service was missing. Logs `game: <message>` and ends the run with exit code 6.
[[noreturn]] void game_fatal(const char* message) {
    log::write(log::Level::Error, "game: %s", message);
    runtime::end_process(6, "game: stopped (exit code 6)");
}

// RDTSC in recompiled code (spec M13-D12): the kernel's virtual clock on QueryPerformanceCounter's 733 MHz scale (spec
// M3a-D6), read without moving it. The original's RDTSC reads the processor's counter and leaves the virtual clock
// alone, so a read that moved it (as a guest QueryPerformanceCounter does, M4b amendment A5) would shift every later
// time the game reads. The game's one RDTSC (0x0015FA20, called at 0x00013B33) discards its result (M4b survey §9.3).
uint64_t recompiled_timestamp() {
    return xapi::performance_ticks_from_ns(xkrnl::virtual_clock_now_ns().value_or(xplat_monotonic_ns()));
}

// The frame hook Swap calls (xd3d8::Services::frame_presented is a plain function pointer). Set before the guest
// runs and never freed, like g_runtime.
lockstep::FrameLockstep* g_frame_lockstep = nullptr;
void on_frame_presented(uint64_t frame) {
    g_frame_lockstep->on_frame(frame);
}

// The draw-tick hook's per-tick hashes and dump (--tick-hash-log, --tick-dump; spec M16-D12): the frame hook's regions,
// taken at every pacing-mode-0 tick after the update and before the draw, the "frame" number being the game tick.
lockstep::FrameLockstep* g_tick_lockstep = nullptr;
void on_draw_tick(uint32_t tick) {
    g_tick_lockstep->on_frame(tick);
}

// The game_patches.csv rows the boot's replacements use: the draw_tick row is used only when the hook is installed.
std::vector<symbols::GamePatchSym> rows_used_by(const symbols::SymbolDb& syms,
                                                const std::vector<lockstep::GameReplacement>& replacements) {
    std::vector<symbols::GamePatchSym> rows;
    for (const symbols::GamePatchSym& row : syms.game_patches()) {
        for (const lockstep::GameReplacement& r : replacements)
            if (row.name == r.name) rows.push_back(row);
    }
    return rows;
}

// The kernel takes UTF-8 paths (xplat's convention).
std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

int boot(const Options& o, const GuestArenaReservation& arena, const KernelStateSlot& state_slot,
         const void* reservation_start,
         const void* reservation_end) {
    // Keep timed waits at 1 ms even when the window is hidden or minimised: Windows 11 otherwise ignores SDL's timer
    // request and Swap's vblank waits wake up to 15.6 ms late (docs/superpowers/notes/2026-10-02-m3a-surface.md).
    xplat_request_precise_timers();
    // The thread census (spec M18-D1) names the threads xplat creates; this one, which runs the render loop, it did not.
    xplat_thread_register_current("main (render)");
    // Step 1: log init.
    std::string err;
    if (!log::init(o.log_file, err)) {
        std::fprintf(stderr, "jsrf: %s\n", err.c_str());
        return 1;
    }
    auto fail = [](const std::string& msg) {
        log::write(log::Level::Error, "%s", msg.c_str());
        log::flush();
        return 1;
    };
    if (o.recording_budget || o.recording_arena_mib)
        return fail("--recording-budget and --recording-arena are jsrf-native's options; this host's queue never waits");

    // The guest arena (spec M4b-D2, M14-D1): jsrf.exe's image block, or a reservation anywhere when it is missing.
    if (!arena.base) return fail("arena: cannot reserve 128 MB below 2 GB for the guest");
    if (!arena.fixed) log::write(log::Level::Warn, "arena: fixed base unavailable, lockstep disabled");
    log::write(log::Level::Info, "arena: %zu MB at %s", arena.size >> 20,
               symbols::hex8(uint32_t(uintptr_t(arena.base))).c_str());
    // The kernel-state slot (spec M4b-D12), in the image block right after the arena.
    if (state_slot.fixed) {
        log::write(log::Level::Info, "kernel state slot: %zu KB at %s", state_slot.size >> 10,
                   symbols::hex8(uint32_t(uintptr_t(state_slot.base))).c_str());
    } else {
        log::write(log::Level::Warn,
                   "kernel state slot: 0x%08X unavailable, the kernel state stays on the heap "
                   "(--deterministic is refused)",
                   unsigned(kKernelStateSlotBase));
    }

    // \Device\CdRom0 (the disc, mapped to D: by XAPI's startup) is the --data folder (spec M2 §4.5, §1 criterion 2).
    // The kernel does not check a link's target, so a missing folder would only show up later as failed game opens.
    std::error_code data_error;
    if (!std::filesystem::is_directory(o.data, data_error)) {
        return fail("--data folder " + o.data.string() + " does not exist or is not a folder; it must hold the game's "
                    "files (the disc contents), by default the folder that holds default.xbe");
    }

    // Everything the patched XBE points into lives in one process-lifetime runtime (see HostRuntime::create
    // for why it is never freed), so boot() returning does not pull the stubs out from under guest code.
    runtime::HostRuntime& rt = runtime::HostRuntime::create();
    g_runtime = &rt;

    // Step 2: read and parse the XBE. The runtime keeps the file bytes, the parsed image and a header copy.
    std::vector<uint8_t> file;
    if (!read_file(o.xbe, file, err)) return fail(err);
    if (!rt.load_xbe(std::move(file), err)) return fail("XBE: " + err);
    const xbe::Image& img = rt.image();
    const std::string cert = describe_cert(img.cert);
    log::write(log::Level::Info, "XBE %s: %s, entry %s, kernel thunks %s%s", o.xbe.string().c_str(), cert.c_str(),
               symbols::hex8(img.entry_point).c_str(), symbols::hex8(img.kernel_thunk_address).c_str(),
               img.debug_keys ? " (debug keys)" : "");

    // Step 3: certificate check. Our symbol files and patches are specific to this exact build.
    if (img.cert.title_id != kExpectedTitleId || img.cert.version != kExpectedVersion) {
        return fail("unsupported XBE (" + cert + "); this host targets JSRF NTSC-U, title 0x5345000A version 1");
    }

    // Step 4: load symbols. Step 5: confirm the OS loader reserved the XBE range for us (spec §6.1).
    symbols::SymbolDb& syms = rt.symbols();
    if (!syms.load(o.symbols, err)) return fail("symbols: " + err);
    if (!loader::check_layout(reservation_start, reservation_end, err)) return fail("address-space layout: " + err);

    // Spec M2-D3: native XAPI follows pointers into the XBE header at its original address (the certificate
    // pointer at 0x10118, CreateThread's default stack size at 0x10130), so the header must really be at 0x10000.
    // That is jsrf.exe's own PE header page. Windows still reads it while dispatching exceptions, so the page
    // becomes a hybrid: the XBE header with "MZ", e_lfanew and a copy of the NT headers kept for Windows (spec M2
    // §3.2; the header_overwrite test proves SEH, minidumps, TLS and module queries keep working). It must
    // happen before guest code runs and after the layout check.
    auto* const module_base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    if (uintptr_t(module_base) != img.base) {
        return fail("jsrf.exe is loaded at " + symbols::hex8(uint32_t(uintptr_t(module_base))) +
                    ", not at the XBE base " + symbols::hex8(img.base));
    }
    if (!loader::install_xbe_header(module_base, rt.xbe_header_copy(), rt.pe_header_backup(), err))
        return fail("XBE header: " + err);

    // Step 6: map every XBE section to its original virtual address.
    const loader::VaSpan mem = loader::xbe_span();
    if (!loader::map_sections(img, mem, err)) return fail(err);

    // The kernel (spec M2 §4) is part of the runtime too: guest threads call into it until the process ends.
    // Its log lines go to our log, and its fake KPCRs are installed in the TLS slot the fs: stubs read.
    xkrnl::Config kernel_config;
    // Deterministic mode (spec M4b-D3) needs the fixed arena (M4b-D2): only then does every run lay memory out alike.
    if (o.deterministic) {
        if (const std::optional<std::string> refusal = deterministic_refusal(arena, state_slot)) return fail(*refusal);
        // Spec M4b-D13: without separate guest and host stacks a deterministic run would not be comparable.
        if (!xkrnl::stack_switch_supported())
            return fail("lockstep: --deterministic needs separate guest and host stacks (spec M4b-D13), which are not "
                        "available (no Windows TLS slot below 64)");
    }
    kernel_config.deterministic = o.deterministic;
    kernel_config.paced = !o.unpaced;
    kernel_config.data_dir = utf8(o.data);
    kernel_config.userdata_dir = utf8(o.userdata);
    kernel_config.arena = xkrnl::GuestArenaRange{arena.base, arena.size, arena.committed};
    // Used only when deterministic.
    // The slot lies in jsrf.exe's image block, which is committed memory (spec M14-D1).
    kernel_config.state_slot = xkrnl::GuestArenaRange{state_slot.base, state_slot.size, state_slot.fixed};
    // Spec M4b-D13: a function pointer inside the mapped XBE is guest code, which runs on the guest stack.
    kernel_config.guest_code_begin = img.base;
    kernel_config.guest_code_end = img.base + img.size_of_image;
    if (img.tls) {
        // The span points into the runtime's copy of the XBE file, which lives as long as the kernel.
        kernel_config.tls.raw = img.bytes_at(img.tls->raw_start, img.tls->raw_end - img.tls->raw_start);
        kernel_config.tls.zero_fill = img.tls->zero_fill;
    }
    rt.create_kernel(std::move(kernel_config),
                     xkrnl::HostHooks{&runtime::set_current_fake_kpcr, &kernel_log, &on_lockstep_failed});
    rt.kernel().make_current();

    // All trap stubs are created, and the trap handler is set, before the entry thread starts: trap.h
    // says make_stub / set_trap_handler are not thread-safe against concurrent traps.
    patch::set_trap_handler(&on_trap);

    // The replacement registry (spec M2 §3.3): every kernel function xkrnl implements, then the XDK replacements.
    patch::Registry registry;
    for (const xkrnl::Implementation& impl : xkrnl::implementations()) {
        if (!registry.add_kernel(impl.ordinal, impl.function, impl.conv, err)) return fail("registry: " + err);
    }

    // The XPP replacements (spec M2 §5, M4a-D2). They report errors through the game's own SetLastError, which runs natively.
    // The stubs call SetLastError as stdcall with one argument (0x00146429 ends in `RET 4`), so the row must say
    // stdcall, and it must be the only row of that name.
    const symbols::XdkSym* set_last_error = nullptr;
    size_t set_last_error_rows = 0;
    for (const symbols::XdkSym& x : syms.xdk()) {
        if (x.name == "SetLastError") {
            set_last_error = &x;
            ++set_last_error_rows;
        }
    }
    if (set_last_error_rows != 1)
        return fail("symbols: xdk.csv must have exactly one SetLastError row for the XPP stubs, found " +
                    std::to_string(set_last_error_rows));
    if (set_last_error->callconv != "stdcall")
        return fail("symbols: xdk.csv lists SetLastError as " + set_last_error->callconv +
                    ", but the XPP stubs call it as stdcall");
    xapi::set_services(xapi::Services{set_last_error->address});
    for (const xapi::XdkReplacement& r : xapi::xpp_replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
    // The XPP input functions (spec M4a §4.3). Their input source is set in step 11b, before any guest code runs.
    for (const xkrnl::XdkReplacement& r : xapi::input_replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }
    // QueryPerformanceCounter runs on host time (spec M3a-D6); QueryPerformanceFrequency stays native.
    for (const xkrnl::XdkReplacement& r : xapi::time_replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }

    // Lockstep (spec M4b-D8, D9, D11): the header every hash log and recording carries, and the frame hook.
    // The header (the XBE's SHA-1 and a scan of the Z: cache) is needed only by a deterministic run (every lockstep
    // option requires one) and by --record, which writes it into the recording (amendment A9). A plain normal boot
    // does neither.
    lockstep::LockstepHeader lockstep_header;
    if (o.deterministic || !o.record.empty()) {
        lockstep_header.xbe_sha1 = lockstep::sha1_hex(rt.xbe_file());
        lockstep_header.arena_base = uint32_t(uintptr_t(arena.base));
        lockstep_header.deterministic = o.deterministic;
        std::string build_error;
        lockstep_header.host_sha1 = lockstep::host_build_sha1(build_error);
        if (lockstep_header.host_sha1.empty())
            return fail("lockstep: cannot identify this jsrf.exe build: " + build_error);
        std::string cache_error;
        lockstep_header.zcache_warm = lockstep::zcache_warm(o.userdata, &cache_error);
        if (!cache_error.empty())   // logged once: the scan runs once per boot
            log::write(log::Level::Warn, "lockstep: cannot scan the Z: cache (%s); treating it as cold",
                       cache_error.c_str());
        if (o.deterministic && !lockstep_header.zcache_warm)
            log::write(log::Level::Warn, "lockstep: cold Z: cache, this run is not comparable");
    }
    lockstep::LockstepOptions lockstep_options;
    lockstep_options.hash_log = o.hash_log;
    lockstep_options.hash_compare = o.hash_compare;
    lockstep_options.pokes = o.pokes;
    lockstep_options.dump_frame = o.dump_frame;
    lockstep_options.dump_dir = o.dump_dir;
    const auto lockstep_env = [&rt] {
        lockstep::LockstepEnv env;
        // The XBE and the arena are mapped at their guest addresses (spec §6.1, M4b-D2): guest address = host pointer.
        env.bytes = [](uint32_t address, uint32_t) { return reinterpret_cast<const uint8_t*>(uintptr_t(address)); };
        env.writable_dword = [](uint32_t address) { return reinterpret_cast<uint32_t*>(uintptr_t(address)); };
        env.heap_runs = [&rt] { return rt.kernel().committed_virtual_memory(); };
        env.stack_ranges = [&rt] { return rt.kernel().guest_stack_ranges(); };   // spec M4b-D12
        env.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
        env.stop = [](unsigned code, const std::string& line) { runtime::end_process(code, line.c_str()); };
        return env;
    };
    if (lockstep_options.any()) {
        // Never freed: Swap calls it until the process ends.
        g_frame_lockstep =
            lockstep::FrameLockstep::create(lockstep_options, lockstep_header, lockstep_env(), err).release();
        if (!g_frame_lockstep) return fail(err);
    }
    lockstep::LockstepOptions tick_options;
    tick_options.hash_log = o.tick_hash_log;
    if (o.tick_dump) {
        tick_options.dump_frame = *o.tick_dump;
        tick_options.dump_dir = o.dump_dir;
    }
    if (tick_options.any()) {
        // Never freed: the draw-tick hook calls it until the process ends.
        g_tick_lockstep = lockstep::FrameLockstep::create(tick_options, lockstep_header, lockstep_env(), err).release();
        if (!g_tick_lockstep) return fail(err);
    }

    // Direct3D (spec M3a §4.3). Swap hands frames to the main thread's render loop through the runtime's queue.
    // The XBE is mapped at its original addresses (spec §6.1), so the D3D shadow globals and the default-state tables
    // (spec M3b-D7) are at their guest addresses.
    xd3d8::set_services(xd3d8::Services{&rt.frames(), reinterpret_cast<uint8_t*>(uintptr_t(xd3d8::kD3DGlobalsBase)),
                                        reinterpret_cast<const uint8_t*>(uintptr_t(xd3d8::kD3DTablesBase)),
                                        g_frame_lockstep ? &on_frame_presented : nullptr});
    if (!set_up_measurements(o, err)) return fail(err);   // spec M18-D1, D10: --d3d-discard, --frame-digest-log
    // Spec M18-D5: the kernel's threads by role, before start_services creates the timer/DPC and tick threads and the
    // entry thread starts the guest (no policy, and so no change, with --thread-layout default).
    install_thread_layout(o.thread_layout, o.game_cpu, kGameThreadStartRoutine);
    for (const xkrnl::XdkReplacement& r : xd3d8::replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }

    // DirectSound, silent but keeping time (spec M3a §4.4).
    for (const xkrnl::XdkReplacement& r : xdsound::replacements()) {
        if (!registry.add_xdk(r.name, r.function, r.conv, err)) return fail("registry: " + err);
    }

    // Steps 7-9: patch the code. The policy decides each XDK function first (spec M2 §3.3); then fs: rewrites run,
    // then XDK patches, then kernel thunks.
    //  - The fs: pass skips the functions that get a JMP (registered or trapped): their bodies are replaced, so
    //    rewriting inside them would be pointless. Natively-run XAPI functions (GetLastError, SetLastError, ...)
    //    keep their bodies, so their fs: sites are rewritten.
    //  - The two code passes verify the original bytes at their patch sites before writing. A site that overlaps
    //    a JMP's 5 bytes can only come from a misattributed fs: site (recorded under the wrong function). With
    //    fs: first, the XDK pass then fails its prologue check, so the problem is reported loudly instead of
    //    silently corrupting code.
    //  - The kernel-thunk pass is not order-sensitive: it rewrites entries of the thunk data table
    //    (spec §4: 0x001C3F60), which no code patch overlaps.
    //  - Both code passes record the bytes they overwrite in the runtime's patch log (spec §12.2 item 5).
    // Spec M4b-D13: in deterministic mode every registered host function is reached through a stub that moves the call
    // onto the thread's host stack, so host code never leaves residue on the guest stack. RtlRaiseException (302) and
    // RtlUnwind (312) stay direct: they are tail jumps into ntdll that must see the guest's own stack
    // (libs/xkrnl/src/x86/rtl_seh.cpp). Trap stubs stay direct too: they end the process.
    const bool switch_stacks = o.deterministic && xkrnl::stack_switch_supported();
    const auto guest_entry_stub = [&rt](uint32_t target) {
        uint8_t* code = rt.arena().alloc(xkrnl::kGuestEntryStubBytes);
        xkrnl::write_guest_entry_stub(code, reinterpret_cast<const void*>(uintptr_t(target)));
        patch::flush_icache(code, xkrnl::kGuestEntryStubBytes);
        return uint32_t(uintptr_t(code));
    };
    if (switch_stacks) registry.route_targets(guest_entry_stub, {302, 312});
    const std::vector<patch::XdkDecision> plan = patch::plan_xdk(syms, registry);
    // SetLastError must run natively: the XPP stubs call into it. Registered or Trapped would mean the stubs call a JMP
    // back into the host (a registered replacement or a trap stub) instead of the game's own function; Native and
    // Untouched (redirect=no since its callers are all XAPILIB, spec M11-D5) both run it. plan_xdk is the earliest point
    // at which the policy outcome is known, so the check is here and not next to the lookup above.
    for (const patch::XdkDecision& d : plan) {
        if (d.sym == set_last_error && !patch::runs_original(d.outcome))
            return fail("policy: SetLastError (0x00146429) is not run natively, but the XPP stubs call it");
    }
    size_t fs_sites = 0;
    if (!patch::apply_fs_rewrites(syms.fs_accesses(), patch::patched_functions(plan), mem, rt.arena(),
                                  runtime::fake_kpcr_tls_slot(), fs_sites, err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    // A registration that no plan row uses (misspelled name, or a redirect=no function) would silently do nothing.
    const std::vector<std::string> unused = patch::unused_xdk_registrations(plan, registry);
    if (!unused.empty()) {
        std::string names;
        for (const std::string& name : unused) names += " " + name;
        return fail("registered XDK functions that no redirect=yes xdk.csv row matches:" + names);
    }
    patch::XdkCounts xdk_counts;
    if (!patch::apply_xdk_plan(plan, registry, mem, rt.traps(), xdk_counts, err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    // Whether the draw-tick hook is installed (catch-up or a developer option): the pacing line then adds game ticks/s.
    bool draw_tick_hook = false;
    // Spec M4b-D6: deterministic mode replaces the CRI glue that would spin with the run token held (survey §9.1).
    if (o.deterministic) {
        const std::optional<lockstep::CriGlueServices> glue = lockstep::jsrf_cri_glue_services(syms, err);
        if (!glue) return fail("lockstep: " + err);
        lockstep::set_cri_glue_services(*glue);
        std::vector<lockstep::GameReplacement> game_replacements = lockstep::deterministic_game_replacements();
        // Spec M16-D12: the draw-tick hook only for its developer options (never catch-up: draw_tick_config drops it in a
        // deterministic run), so other deterministic runs stay unchanged.
        const pacing::DrawTickConfig draw_tick = pacing::draw_tick_config(o, g_tick_lockstep ? &on_draw_tick : nullptr);
        pacing::install_draw_tick(draw_tick, game_replacements);
        draw_tick_hook = draw_tick.active();
        if (switch_stacks) {
            for (lockstep::GameReplacement& r : game_replacements) {
                const uint32_t stub = guest_entry_stub(uint32_t(uintptr_t(r.function)));
                r.function = reinterpret_cast<const void*>(uintptr_t(stub));
            }
        }
        if (!lockstep::apply_game_patches(rows_used_by(syms, game_replacements), game_replacements, mem, err,
                                          &rt.patch_log()))
            return fail("lockstep: " + err + " (" + cert + ")");
        log::write(log::Level::Info, "lockstep: deterministic mode, %s", o.unpaced ? "unpaced" : "paced");
    } else {
        // Normal mode: CRI's lock hooks keep their depth and saved priority per thread, since real host threads can be
        // inside them at once (host_common/lockstep/cri_glue.h). Only their two game_patches.csv rows apply.
        const std::optional<lockstep::CriGlueServices> glue = lockstep::jsrf_cri_glue_services(syms, err);
        if (!glue) return fail(err);
        lockstep::set_cri_glue_services(*glue);
        std::vector<lockstep::GameReplacement> hooks = lockstep::normal_game_replacements();
        // Spec M16-D12: logic catch-up (--catch-up above 1) is the one thing that installs the draw-tick hook here.
        const pacing::DrawTickConfig draw_tick = pacing::draw_tick_config(o);
        pacing::install_draw_tick(draw_tick, hooks);
        draw_tick_hook = draw_tick.active();
        if (!lockstep::apply_game_patches(rows_used_by(syms, hooks), hooks, mem, err, &rt.patch_log()))
            return fail(err + " (" + cert + ")");
    }
    // Game-function replacements (spec M7-D2, D6): the decompiled functions that stand in for their originals, each
    // behind a byte-checked JMP. Guest memory (spec M9-D2): the loader maps the XBE at its own addresses and the kernel
    // hands out guest addresses that are host addresses, so the game code's base is 0, the identity mapping.
    xmem::set_base(0);
    // The x87 sequences run the original's instructions here, so A/B compares them bit for bit (spec M10-D2).
    game::hybrid::install_exact_x87();
    // The decompiled XAPI and CRT code reaches the kernel through xkrnl's functions, as the guest's thunks do (spec
    // M11-D2). A dead path it reaches, or a missing service, ends the run with exit code 6 (M11-D4).
    game::hybrid::install_kernel_services(game_fatal);
    // Their virtual calls, callbacks and calls of code not yet decompiled run the x86 code there (spec M20-D2).
    game::hybrid::install_guest_services();
    std::vector<const game::Replacement*> replaced;
    if (o.replacements.empty()) {
        replaced = patch::default_replacements(game::replacements());
    } else if (o.replacements != "none") {
        std::string text;
        if (!read_text_file(o.replacements, text, err)) return fail("replacements: " + err);
        std::optional<std::vector<const game::Replacement*>> chosen =
            patch::choose_replacements(text, game::replacements(), err);
        if (!chosen) return fail(err + " (" + o.replacements + ")");
        replaced = *chosen;
    }
    // A/B mode (spec M7 criterion 3): each --ab name must be a replacement that is on.
    std::vector<const game::Replacement*> compared;
    // Names of recompiled rows (f_0003CA20, or `recompiled` for all of them, spec M13-D11) are A/B'd by the recompiled
    // rows' own harness, below.
    std::vector<std::string> recompiled_ab_names;
    for (const std::string& name : o.ab) {
        if (name == "recompiled" || name.rfind("recompiled:", 0) == 0 || name.rfind("f_", 0) == 0) {
            if (o.recompiled.empty()) return fail("--ab: " + name + " needs --recompiled");
            recompiled_ab_names.push_back(name);
            continue;
        }
        const game::Replacement* found = nullptr;
        for (const game::Replacement* r : replaced) found = name == r->name ? r : found;
        if (!found) return fail("--ab: " + name + " is not a replacement that is on");
        compared.push_back(found);
    }
    // The stack scrub (spec M11-D8): every real row goes through its entry, whether replaced or not, and those not
    // replaced (no chosen row at their address) run their original there.
    std::vector<const game::Replacement*> patched = replaced, entries = compared, originals;
    if (o.stack_scrub) {
        for (const game::Replacement& r : game::replacements()) {
            if (r.planted) continue;
            bool covered = false;
            for (const game::Replacement* chosen : replaced) covered = covered || chosen->address == r.address;
            if (!covered) originals.push_back(&r);
        }
        patched.insert(patched.end(), originals.begin(), originals.end());
        entries = patched;
    }
    const auto route_game = [&](uint32_t target) { return switch_stacks ? guest_entry_stub(target) : target; };
    if (!patch::apply_game_replacements(patched, entries, mem, route_game, rt.arena(), err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    std::string replaced_names;
    for (const game::Replacement* r : replaced) replaced_names += std::string(replaced_names.empty() ? "" : ", ") + r->name;
    log::write(log::Level::Info, "game: %zu functions replaced%s%s", replaced.size(), replaced.empty() ? "" : ": ",
               replaced_names.c_str());
    if (!compared.empty() || o.stack_scrub) {
        patch::AbConfig ab;
        ab.rows = compared;
        if (o.stack_scrub) {
            ab.scrubbed = patched;
            ab.originals = originals;
            ab.scrub_bytes = patch::kStackScrubBytes;
        }
        ab.every = o.ab_every;
        ab.code = mem;
        ab.regions = patch::game_global_regions();
        // A difference ends the run with exit code 5 (spec M7 criterion 3); the line names the function, the call
        // and the first differing register or address.
        ab.stop = [](const std::string& line) { runtime::end_process(5, line.c_str()); };
        // Spec M7-D4: other guest code runs during an original only if the run token changes hands or the virtual
        // clock moves (which runs due DPCs). Both counts only grow, so their sum changes exactly when either does.
        ab.kernel_activity = [] {
            return xkrnl::token_handoffs().value_or(0) + xkrnl::virtual_clock_now_ns().value_or(0);
        };
        if (!patch::start_ab(std::move(ab), err)) return fail(err);
        std::string compared_names;
        for (const game::Replacement* r : compared)
            compared_names += std::string(compared_names.empty() ? "" : ", ") + r->name;
        if (!compared.empty())
            log::write(log::Level::Info, "game: A/B on %s, every %u calls", compared_names.c_str(), o.ab_every);
        if (o.stack_scrub)
            log::write(log::Level::Info, "game: stack scrub on %zu rows, %zu of them running their original",
                       patched.size(), originals.size());
    }
    // Recompiled rows (spec M13-D11), patched last: an address another patch already owns (a decompiled row, the stack
    // scrub's entry, an XDK or fs: patch) stays with it, and the translations call it as x86 code.
    if (!o.recompiled.empty()) {
        size_t count = 0;
        const game::recomp::DispatchEntry* translation_entries = game::recomp::dispatch_entries(&count);
        if (count == 0)
            return fail("--recompiled: this jsrf.exe has no translation of the game (build it with -Xbe, spec M13-D1)");
        if (lockstep_header.xbe_sha1 != game::recomp::translation_xbe_sha1())
            return fail(std::string("--recompiled: this jsrf.exe's translation was made from another XBE (SHA-1 ") +
                        game::recomp::translation_xbe_sha1() + ", loaded " + lockstep_header.xbe_sha1 + ")");
        const std::span<const game::recomp::DispatchEntry> translations(translation_entries, count);
        const std::optional<std::vector<game::recomp::DispatchEntry>> chosen =
            patch::choose_recompiled(o.recompiled, translations, err);
        if (!chosen) return fail(err);
        // Every known start: a JMP's 5 bytes must not reach the next one.
        std::vector<uint32_t> starts;
        std::map<uint32_t, uint32_t> sizes;
        for (const symbols::FunctionSym& f : syms.functions()) {
            starts.push_back(f.address);
            sizes[f.address] = f.size;
        }
        for (const game::recomp::DispatchEntry& e : translations) starts.push_back(e.address);
        std::sort(starts.begin(), starts.end());
        const patch::RecompiledPlan recompiled_plan = patch::plan_recompiled(
            *chosen, translations, starts,
            [&sizes](uint32_t address) {
                const auto it = sizes.find(address);
                return it == sizes.end() ? 0u : it->second;
            },
            [&img](uint32_t va, uint32_t n) { return img.bytes_at(va, n); }, mem);
        // fs: in the game's code is the thread's fake KPCR, whose TLS slot is in TEB.TlsSlots (spec §6.2).
        game::hybrid::install_recompiled(patch::kTebTlsSlotsOffset + 4 * runtime::fake_kpcr_tls_slot(),
                                         &recompiled_timestamp);
        game::hybrid::set_recompiled_rows(recompiled_plan.on);
        if (!patch::apply_recompiled(recompiled_plan, mem, rt.arena(), err, &rt.patch_log()))
            return fail(err + " (" + cert + ")");
        log::write(log::Level::Info,
                   "recomp: %zu translations on, %zu of them patched; %zu addresses left to other patches; %zu inside "
                   "another translation's code",
                   recompiled_plan.on.size(), recompiled_plan.patched.size(), recompiled_plan.owned.size(),
                   recompiled_plan.inside.size());
        if (!recompiled_ab_names.empty()) {
            patch::RecompiledAbConfig ab;
            for (const std::string& name : recompiled_ab_names) {
                if (name == "recompiled") {
                    for (const game::recomp::DispatchEntry& e : recompiled_plan.on) ab.rows.push_back(e.address);
                    continue;
                }
                // recompiled:<lo>-<hi> (hex): the rows that are on at addresses in [lo, hi), for bisecting.
                if (name.rfind("recompiled:", 0) == 0) {
                    const std::string range = name.substr(11);
                    const size_t dash = range.find('-');
                    char* end_lo = nullptr;
                    char* end_hi = nullptr;
                    const unsigned long lo = std::strtoul(range.c_str(), &end_lo, 16);
                    const unsigned long hi =
                        dash == std::string::npos ? 0 : std::strtoul(range.c_str() + dash + 1, &end_hi, 16);
                    if (dash == std::string::npos || end_lo != range.c_str() + dash || !end_hi || *end_hi != 0)
                        return fail("--ab: " + name + " is not recompiled:<lo>-<hi> in hex");
                    for (const game::recomp::DispatchEntry& e : recompiled_plan.on) {
                        if (e.address >= lo && e.address < hi) ab.rows.push_back(e.address);
                    }
                    continue;
                }
                bool on = false;
                for (const game::recomp::DispatchEntry& e : recompiled_plan.on) {
                    if (patch::choose_recompiled(name, std::span(&e, 1), err)) {
                        ab.rows.push_back(e.address);
                        on = true;
                    }
                }
                if (!on) return fail("--ab: " + name + " is not a recompiled row that is on");
            }
            for (const game::recomp::DispatchEntry& e : recompiled_plan.patched) {
                const std::span<const uint8_t> bytes = img.bytes_at(e.address, 5);
                ab.originals[e.address] = std::vector<uint8_t>(bytes.begin(), bytes.end());
            }
            ab.every = o.ab_every;
            ab.code = mem;
            ab.regions = patch::game_global_regions();
            ab.stop = [](const std::string& line) { runtime::end_process(5, line.c_str()); };
            ab.kernel_activity = [] {
                return xkrnl::token_handoffs().value_or(0) + xkrnl::virtual_clock_now_ns().value_or(0);
            };
            log::write(log::Level::Info, "recomp: A/B on %zu rows, every %u calls", ab.rows.size(), o.ab_every);
            patch::start_recompiled_ab(std::move(ab));
        }
    }
    // Data exports point at the kernel's own storage (spec M2 §4.4): ExEventObjectType and
    // PsThreadObjectType are its type objects, the rest are variables in its low pool.
    const loader::DataExportStorage data_storage = [&rt](const xkrnl::KernelExport& e) -> void* {
        return rt.kernel().data_export(e.ordinal);
    };
    loader::KernelThunkCounts kernel_counts;
    if (!loader::patch_kernel_thunks(mem, img.kernel_thunk_address, registry, rt.traps(), data_storage, kernel_counts,
                                     err))
        return fail(err + " (" + cert + ")");
    // The startup counts line (spec M2 §3.3). Data exports count as implemented: they point at real storage.
    log::write(log::Level::Info, "patched %zu fs: sites; XDK: %zu registered, %zu trapped, %zu native; kernel: %zu "
               "implemented, %zu trapped", fs_sites, xdk_counts.registered, xdk_counts.trapped, xdk_counts.native,
               kernel_counts.implemented + kernel_counts.data, kernel_counts.trapped);

    // Step 10: crash handler (spec §6.5), installed once patching is done so it can symbolize guest code.
    runtime::install_crash_handler(&syms, o.log_file.parent_path() / "jsrf-crash.dmp");

    // Looked up before the entry thread starts, so a missing row refuses the boot instead of leaving guest threads
    // running; the call itself is made by the render loop (below).
    const symbols::XdkSym* qpc_row = nullptr;
    for (const symbols::XdkSym& x : syms.xdk())
        if (x.name == "QueryPerformanceCounter") qpc_row = &x;
    if (!qpc_row) return fail("symbols: xdk.csv has no QueryPerformanceCounter row");
    const auto game_qpc = reinterpret_cast<int32_t(XBOXAPI*)(int64_t*)>(uintptr_t(qpc_row->address));

    // Step 11: the window and the GPU device, on this (the main) thread, before any guest code runs, so a machine
    // without a usable GPU is refused at startup (spec M3a §4.5, plan ruling P4). `window` and `backend` stay alive
    // until the process ends: boot() never returns from here, every way out below is a [[noreturn]] end_process*.
    // The GLES2 renderer (--renderer gles2, spec M13 §3) needs a window made for an OpenGL ES 2.0 context.
    // --renderer null makes no window: the null backend takes each frame and draws nothing (headless runs).
    const bool gles2 = o.renderer == Renderer::Gles2;
    const bool null_renderer = o.renderer == Renderer::Null;
    uint32_t window_flags = o.hidden_window ? uint32_t(XPLAT_WINDOW_HIDDEN) : 0u;
    if (gles2) window_flags |= XPLAT_WINDOW_OPENGL_ES;
    xplat_window* window = null_renderer ? nullptr : xplat_window_create_ex("JSRF", 640, 480, window_flags);
    if (!window && !null_renderer) return fail(std::string("window: ") + xplat_last_error());
    // The frame probe (spec M3b §4.7): the backend reports its lines through the host log, in order with the rest.
    rhi::GpuOptions gpu_options;
    gpu_options.probe_frames = o.probe_frames;
    gpu_options.experimental_gpu_vertices = o.gpu_vertices;
    gpu_options.probe_dir = o.probe_dir;
    gpu_options.shader_identity_dir = o.shader_identity_dir;
    apply_gxm_options(o, gpu_options);
    // A probed frame is never dropped, so it is the frame asked for (spec M5-D8); nor is a frame being recorded
    // (M17-D18); with --keep-every-frame no frame is (M17-D16).
    const std::optional<RecordRange> record_range = record_range_of(o);
    keep_frames_for_run(rt.frames(), o, false);   // this queue has no fresh-recording budget
    if (!o.rhi_census.empty() || !o.gxm_identity_dir.empty()) rt.frames().preserve_all();
    gpu_options.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    std::unique_ptr<rhi::Backend> backend;
    if (o.renderer == Renderer::Gxm)
        return fail("rhi: the gxm renderer is PS Vita only");   // unreachable: parse_cli refuses it off the Vita
    if (null_renderer)
        backend = !o.gxm_identity_dir.empty() ? create_gxm_identity_backend(o.gxm_identity_dir, err) :   // M17 Task 22
                  o.rhi_census.empty() ? std::unique_ptr<rhi::Backend>(rhi::create_null_backend())
                                       : rhi::create_census_backend(o.rhi_census, err, o.rhi_census_windows);
    else if (gles2)
        backend = rhi::create_gles2_backend(window, gpu_options, err);
    else
        backend = rhi::create_sdlgpu_backend(window, gpu_options, err);
    if (!backend) return fail("rhi: " + err);
    if (record_range) {
        backend = create_recording_backend(std::move(backend), o.record_dir, *record_range,
                                           [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                                           err);
        if (!backend) return fail(err);
        log::write(log::Level::Info, "frame record: frames %llu-%llu go to %s",
                   static_cast<unsigned long long>(record_range->first), static_cast<unsigned long long>(record_range->last),
                   o.record_dir.string().c_str());
    }
    // The collector reads the NV2A programs, so recording is on from the first frame (M17-D10).
    xd3d8::set_gpu_vertex_recording(backend->supports_nv2a_vertices() || !o.rhi_census.empty() ||
                                    !o.gxm_identity_dir.empty());
    set_up_resident_vertices(o, kernel_config.arena);   // spec M18-D4.11
    if (!o.gxm_identity_dir.empty()) log::write(log::Level::Info,
        "gxm identities: raw snapshots, all frames retained; collecting program keys into %s",
        o.gxm_identity_dir.string().c_str());
    if (!o.rhi_census.empty()) log::write(log::Level::Info,
        "RHI census: raw snapshots, all frames retained; observer run excluded from performance baselines");
    if (o.gpu_vertices)
        log::write(log::Level::Info,"NV2A GPU vertices: experimental driver/domain qualification run");
    log::write(log::Level::Info, null_renderer ? "rhi: null renderer (%s), no window"
                                 : gles2       ? "rhi: GLES2 device %s"
                                               : "rhi: SDL GPU device %s",
               backend->name());

    // Step 11b: input (spec M4a §4.1, M4a-D3): one source for the run, set before any guest code runs. Live input
    // needs the window's thread (SDL pumps gamepad and keyboard events there, M4a-D7). Like `window` and `backend`,
    // the sources live until the process ends.
    RunInput input;
    if (!set_up_input(o, lockstep_header, input, err)) return fail(err);

    // Step 11c: audio outputs (spec M6-D7), set before DirectSoundCreate starts the mix clock. Like the input sources
    // they live until the process ends. A missing device is not an error: the game runs silent.
    std::vector<std::unique_ptr<xdsound::AudioOutput>> audio_outputs;
    if (!set_up_audio(o, audio_outputs, err)) return fail(err);

    // Step 12: run the original entry point on an Xbox thread (spec §6.2 step 7). The tick thread and the timer/DPC
    // thread must run before any guest code reads KeTickCount or sets a timer.
    const xkrnl::EntryPoint entry = img.entry_point;
    rt.kernel().start_services();
    const uint64_t boot_start_ns = xplat_monotonic_ns();
    if (!rt.kernel().start_entry_thread(entry, img.stack_size, err)) return fail("entry thread: " + err);
    if (o.deterministic) lockstep::start_watchdog(rt.kernel(), syms, &runtime::end_process);
    // Spec M8-D4: in normal mode a stretch with no presented frame writes a minidump next to the log. The count is
    // the render loop's, read by the watchdog's thread.
    static std::atomic<uint64_t> presented_frames{0};
    if (!o.deterministic)
        runtime::start_stall_watchdog([] { return presented_frames.load(); }, o.log_file.parent_path());

    // Step 13: the render loop until the guest stops (spec M2 §3.1), the window is closed, --run-for elapses or the
    // renderer fails (spec M3a §4.5). Every way out ends the process with ExitProcess: guest threads may still run.
    // The pacing line's "game QPC drift" (spec M3a criterion 3, plan ruling P5) samples the game's own
    // QueryPerformanceCounter, XAPI 0x00145560: stdcall, `BOOL QueryPerformanceCounter(LARGE_INTEGER*)`, `RET 4`
    // (xapi/time.h). The patch step above has turned its first bytes into a JMP to our replacement; had the patch
    // not been applied, this call would run the original RDTSC and the drift would show it. So the render loop, which
    // starts only after patching, measures what the game's code sees. The address comes from the xdk.csv row.
    FrameStats stats([game_qpc] {
        int64_t ticks = 0;
        game_qpc(&ticks);
        return uint64_t(ticks);
    });
    if (draw_tick_hook) stats.set_tick_counter([] { return pacing::draw_tick_count(); });
    stats.set_game_tick([] { return pacing::read_game_tick(); });   // spec M18-D10: ", tick <k>"
    // M18's instruments (spec M18-D1): the render thread's part, at every presented frame and at the end.
    static RunMeasurements measurements(o, rt.frames());
    RenderLoopHooks hooks;
    // With no window there is nothing to pump (and no window to close).
    hooks.pump_events = [window] { return !window || xplat_pump_events() == 1; };
    hooks.poll_exit = [&rt] { return rt.kernel().wait_for_exit_for(0); };
    hooks.now_ns = [] { return xplat_monotonic_ns(); };
    hooks.counters = measurements.counters();
    hooks.frame_presented = [window, &stats, &o](uint64_t frames, uint64_t now_ns) {
        presented_frames.store(frames);
        measurements.frame_presented(frames, now_ns);
        if (window && frames % 60 == 0) {
            const std::string title = "JSRF - frame " + std::to_string(frames);
            xplat_window_set_title(window, title.c_str());
        }
        if (o.rhi_census.empty()) {
            if (const std::optional<std::string> line = stats.on_frame(frames, now_ns))
                log::write(log::Level::Info, "%s", line->c_str());
        }
    };
    hooks.warn = [](const std::string& line) { log::write(log::Level::Warn, "%s", line.c_str()); };
    hooks.frame_executed = make_frame_executed_hook(
        o.render_stall,
        RenderStallHooks{[](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                         [](uint32_t milliseconds) { xplat_sleep_ns(uint64_t(milliseconds) * 1'000'000); },
                         nullptr});
    // Plan ruling R10: deterministic --run-for counts virtual seconds since the kernel started.
    if (o.deterministic) hooks.deadline_now_ns = [&rt] { return rt.kernel().virtual_time_ns().value_or(0); };
    const uint64_t run_for_ns = uint64_t(o.run_for_seconds) * 1'000'000'000;
    const uint64_t deadline = !o.run_for_seconds ? 0 : o.deterministic ? run_for_ns : boot_start_ns + run_for_ns;
    const LoopResult result = run_render_loop(*backend, rt.frames(), hooks, deadline);
    xd3d8::stop_recorder();   // spec M18-D10: the recorder's lines at exit (this thread does not record: it only logs)
    measurements.run_ended();
    // Spec M17-D16: a probe comparison's queue drops nothing; the line lets the comparison check that it did not.
    if (o.keep_every_frame)
        log::write(log::Level::Info, "render: --keep-every-frame: the frame queue dropped %llu frames",
                   static_cast<unsigned long long>(rt.frames().dropped()));
    switch (result.end) {
        case LoopEnd::GuestStopped: runtime::end_process_after_guest_stop(result.reason);
        case LoopEnd::WindowClosed: runtime::end_process(0, "window closed");
        case LoopEnd::RunForElapsed: runtime::end_process(0, "run-for elapsed");
        case LoopEnd::BackendFailed: runtime::end_process(1, ("rhi: " + result.error).c_str());
    }
    runtime::end_process(1, "render loop ended for an unknown reason");
}

}  // namespace host
