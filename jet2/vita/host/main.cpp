// The program built from the decompiled game (spec M28): the options, the log, the kernel and the libraries' services,
// then the renderer and the game (renderer.cpp). The order is host_native/boot.cpp's, without what belongs to the
// static translation of the XBE: nothing is translated, patched or overridden here.
//
// Options come from ux0:data/jsrf/jet2.cfg and the command line, with the recompiled build's names and defaults
// (host_common/cli.h); the game's disc files are read from ux0:data/jsrf/game and the hard disk's partitions from
// ux0:data/jsrf/userdata, so both builds share the saves.
#include <psp2/kernel/processmgr.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

#include <xapi/input.h>
#include <xapi/xpp.h>
#include <xdsound/xdsound.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include "host.h"
#include "kernel_data.h"
#include "log.h"
#include "thread_layout.h"
#include "vita/budget.h"

extern "C" void SetLastError(unsigned long error);   // the decompiled XAPI's, XDK/Xapi/error.c
// The XPP device types the game passes to the input functions (jet2/vita/platform/device_types.cpp).
extern "C" uint32_t XDEVICE_TYPE_GAMEPAD_TABLE[];
extern "C" uint32_t XDEVICE_TYPE_MEMORY_UNIT_TABLE[];

namespace jet2::host {
namespace {

using ::host::Options;
namespace log = ::host::log;

constexpr const char* kConfigPath = "ux0:data/jsrf/jet2.cfg";
// The recompiled build's default log, and this build's in its place.
constexpr const char* kSharedLogPath = "ux0:data/jsrf/jsrf.log";
constexpr const char* kLogPath = "ux0:data/jsrf/jet2.log";

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

void kernel_log(xkrnl::LogLevel level, const char* message) {
    log::Level out = log::Level::Info;
    if (level == xkrnl::LogLevel::Warn) out = log::Level::Warn;
    if (level == xkrnl::LogLevel::Error) out = log::Level::Error;
    log::write(out, "%s", message);
}

// Reserves the arena, reads the XBE header and creates the kernel. The kernel lives until the process ends.
xkrnl::Kernel& create_kernel(const Options& o, xkrnl::GuestArenaRange& arena) {
    std::string err;
    xkrnl::Config config;
    config.data_dir = utf8(o.data);
    config.userdata_dir = utf8(o.userdata);
    ::host::native_host::vita::log_free_memory("before the guest arena");
    if (!reserve_arena(config.arena, err)) end_process(1, "guest memory: " + err);
    arena = config.arena;
    log::write(log::Level::Info, "guest arena: %u MiB at 0x%08X", unsigned(config.arena.size >> 20),
               unsigned(reinterpret_cast<uintptr_t>(config.arena.base)));
    if (!load_xbe_header(o.xbe, err)) end_process(1, err);
    // Native code runs on its host stack, so there are no guest stack blocks.
    config.host_thread_stack_bytes = kGuestThreadStackBytes;
    // XAPI's TLS directory (xapitls.c): no initialised data and 0xC bytes of zero fill, so the entry thread's block
    // has the size CreateThread asks for on the others.
    config.tls.zero_fill = 0xC;
    static xkrnl::Kernel kernel(std::move(config), xkrnl::HostHooks{nullptr, &kernel_log, nullptr});
    kernel.make_current();
    return kernel;
}

[[noreturn]] void boot(const Options& o) {
    xplat_request_precise_timers();
    xplat_thread_register_current("main (render)");
    std::string err;
    if (!log::init(o.log_file, err)) {
        std::fprintf(stderr, "jsrf: %s\n", err.c_str());
        sceKernelExitProcess(1);
        std::abort();
    }
    install_allocation_failure_handler();
    log::write(log::Level::Info, "JSRF built from source");
    if (o.deterministic) end_process(2, "--deterministic is not available in the source build");
    std::error_code data_error;
    if (!std::filesystem::is_directory(o.data, data_error))
        end_process(1, "--data folder " + o.data.string() + " does not exist or is not a folder");

    xkrnl::GuestArenaRange arena;
    xkrnl::Kernel& kernel = create_kernel(o, arena);
    // Before any game code: the XAPI reads kernel variables through pointers (platform/kernel_data.cpp).
    jet2_bind_kernel_data(kernel);
    install_native_guest_caller();
    // The XPP replacements report errors through the game's own SetLastError.
    xapi::set_services(xapi::Services{xmem::guest(reinterpret_cast<const void*>(&SetLastError))});
    // They tell the device types apart by address, and here those are wherever the linker put them.
    xapi::set_device_type_addresses(xmem::guest(XDEVICE_TYPE_GAMEPAD_TABLE),
                                    xmem::guest(XDEVICE_TYPE_MEMORY_UNIT_TABLE));
    run_game(o, kernel, arena);
}

}  // namespace

void end_process(uint32_t code, const std::string& line) {
    log::write(code == 0 ? log::Level::Info : log::Level::Error, "%s", line.c_str());
    xdsound::flush_outputs();
    log::flush();
    std::fflush(nullptr);
    sceKernelExitProcess(int(code));   // returning through the C runtime would free memory the GPU still maps (M15-D9)
    std::abort();
}

// The render thread's routine: boot never returns.
int render_main(void* options) { boot(*static_cast<const ::host::Options*>(options)); }

}  // namespace jet2::host

int main(int argc, char** argv) {
    std::string err;
    std::optional<::host::Options> options = ::host::parse_vita_cli(argc, argv, jet2::host::kConfigPath, err);
    if (!options) {
        std::string log_error;
        ::host::log::init(jet2::host::kLogPath, log_error);
        jet2::host::end_process(2, "jsrf: " + err);
    }
    if (options->log_file == jet2::host::kSharedLogPath) options->log_file = jet2::host::kLogPath;
    // Spec M18-D5, the CPU3 amendment: --cpu3 asks the kernel before any thread is placed.
    if (!::host::resolve_cpu3(*options, xplat_cpu_usable(3) != 0, err)) {
        std::string log_error;
        ::host::log::init(jet2::host::kLogPath, log_error);
        jet2::host::end_process(2, "jsrf: " + err);
    }
    // Spec M18-D5: the render loop runs on a thread made with the layout's render placement, not on this one, whose
    // CPUs were fixed when the program was linked (host_native/vita/render_thread.cpp). This thread waits for it.
    xplat_thread_register_current("main");
    xplat_thread* const render = xplat_thread_create_placed(
        &jet2::host::render_main, &*options, ::host::native_host::vita::kMainStackBytes, "render",
        ::host::render_start_placement(options->thread_layout, options->game_cpu));
    if (!render) {
        std::string log_error;
        ::host::log::init(jet2::host::kLogPath, log_error);
        jet2::host::end_process(1, "jsrf: cannot create the render thread (spec M18-D5)");
    }
    // The stall watch. A game that stops presenting leaves nothing to read on a device with no debugger: after
    // kStallNs without a frame this thread stops the process with a fault, and the core dump holds every thread's
    // registers. The render thread ends the process itself, so this loop never ends.
    constexpr uint64_t kStallNs = 30'000'000'000;
    const uint64_t start_ns = xplat_monotonic_ns();
    for (;;) {
        xplat_sleep_ns(1'000'000'000);
        const uint64_t last_ns = jet2::host::last_present_ns();
        if (xplat_monotonic_ns() - (last_ns ? last_ns : start_ns) > kStallNs) {
            ::host::log::write(::host::log::Level::Error, "no frame for 30 s: stopping with a fault for the core dump");
            ::host::log::flush();
            __builtin_trap();
        }
    }
}
