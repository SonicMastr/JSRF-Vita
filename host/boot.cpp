#include "boot.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <span>
#include <utility>
#include <vector>

#include "loader/address_space.h"
#include "loader/kernel_thunks.h"
#include "loader/loader.h"
#include "log.h"
#include "patch/redirect.h"
#include "patch/trap.h"
#include "runtime/crash.h"
#include "runtime/fs_tls.h"
#include "runtime/host_runtime.h"
#include "runtime/xthread.h"
#include "symbols/csv.h"
#include "util/file.h"
#include "xbe/xbe.h"

namespace host {
namespace {

constexpr uint32_t kExpectedTitleId = 0x5345000A;  // Jet Set Radio Future (NTSC-U), spec §4
constexpr uint32_t kExpectedVersion = 1;           // certificate version, spec §4
constexpr UINT kTrapExitCode = 0x7A;               // spec §6.3 "a distinct code"; the integration test expects it
// The XBE header asks for a 64 KB stack, but on Windows the same stack also runs host code (logging, the
// trap handler, the crash filter), which needs more room. Spec §6.2 step 7 allows raising the size.
constexpr uint32_t kMinEntryStack = 0x40000;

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

// Everything the entry thread needs. Lives on boot()'s stack, which is enough: boot() waits for the thread
// to finish. The runtime it points into is process-lifetime.
struct EntryContext {
    const xbe::Image* img = nullptr;
    runtime::XboxThread* thread = nullptr;
    std::string err;
};

// Runs on the new thread: gives it a fake KPCR/KTHREAD/TLS (spec §6.2 step 6), then calls the XBE entry point.
DWORD WINAPI entry_thread(LPVOID param) {
    auto* ctx = static_cast<EntryContext*>(param);
    const xbe::Image& img = *ctx->img;
    std::span<const uint8_t> tls_template;
    if (img.tls) tls_template = img.bytes_at(img.tls->raw_start, img.tls->raw_end - img.tls->raw_start);
    if (!runtime::init_xbox_thread(*ctx->thread, img.tls ? &*img.tls : nullptr, tls_template, ctx->err)) return 1;
    log::write(log::Level::Info, "calling XBE entry point %s", symbols::hex8(img.entry_point).c_str());
    // The entry (0x148023 in this XBE) is a plain function ending in RET, so __cdecl with no arguments works.
    reinterpret_cast<void(__cdecl*)()>(uintptr_t(img.entry_point))();
    // Returning here is only terminal while CreateThread is still a trap. The XBE entry creates the main
    // game thread with CreateThread and then returns (spec §4), so once CreateThread is implemented (M2) the
    // host must keep the process alive after this point (wait for the game thread) instead of exiting.
    log::write(log::Level::Info, "XBE entry point returned");
    return 0;
}

}  // namespace

int boot(const Options& o, const void* reservation_start, const void* reservation_end) {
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

    // Step 6: map every XBE section to its original virtual address.
    const loader::VaSpan mem = loader::xbe_span();
    if (!loader::map_sections(img, mem, err)) return fail(err);

    // All trap stubs are created, and the trap handler is set, before the entry thread starts: trap.h
    // says make_stub / set_trap_handler are not thread-safe against concurrent traps.
    patch::set_trap_handler(&on_trap);

    // Steps 7-9: patch the code. fs: rewrites run first, then XDK redirects, then kernel thunks.
    //  - The fs: pass must know the redirect set: fs: sites inside functions that are about to be redirected
    //    are skipped (the whole function body is replaced, so rewriting inside it would be pointless).
    //    That is why the redirected set is computed first and passed to the fs: pass.
    //  - The two code passes verify the original bytes at their patch sites before writing. A site that
    //    overlaps a redirect's 5-byte JMP prologue can only come from a misattributed site (an fs:
    //    instruction recorded under the wrong function, since the fs: pass already skips sites in redirected
    //    functions). With fs: first, the redirect pass then fails its prologue check, so the problem is
    //    reported loudly instead of silently corrupting code.
    //  - The kernel-thunk pass is not order-sensitive: it rewrites entries of the thunk data table
    //    (spec §4: 0x001C3F60), which no code patch overlaps.
    //  - Both code passes record the bytes they overwrite in the runtime's patch log (spec §12.2 item 5).
    const auto redirected = patch::redirect_targets(syms.xdk());
    size_t fs_sites = 0;
    if (!patch::apply_fs_rewrites(syms.fs_accesses(), redirected, mem, rt.arena(), runtime::fake_kpcr_tls_slot(),
                                  fs_sites, err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    if (!patch::apply_xdk_redirects(syms.xdk(), mem, rt.traps(), err, &rt.patch_log()))
        return fail(err + " (" + cert + ")");
    size_t kernel_imports = 0;
    if (!loader::patch_kernel_thunks(mem, img.kernel_thunk_address, rt.traps(), rt.kernel_data(), kernel_imports, err))
        return fail(err + " (" + cert + ")");
    log::write(log::Level::Info, "patched %zu fs: sites, %zu XDK functions, %zu kernel imports", fs_sites,
               redirected.size(), kernel_imports);

    // Step 10: crash handler (spec §6.5), installed once patching is done so it can symbolize guest code.
    runtime::install_crash_handler(&syms, o.log_file.parent_path() / "jsrf-crash.dmp");

    // Step 11: run the original entry point on its own thread (spec §6.2 step 7). The XboxThread is
    // self-referential and must keep a fixed address; it lives in the runtime, which is never moved.
    EntryContext ctx{&img, &rt.entry_thread(), {}};
    const uint32_t stack = std::max(img.stack_size, kMinEntryStack);
    HANDLE h = CreateThread(nullptr, stack, &entry_thread, &ctx, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) return fail("CreateThread for the XBE entry point failed");
    WaitForSingleObject(h, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(h, &code);
    CloseHandle(h);
    if (code != 0) return fail("XBE entry thread failed: " + ctx.err);
    log::flush();
    return 0;
}

}  // namespace host
