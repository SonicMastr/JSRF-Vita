// The Vita process's entry: its memory budget, the port's options and folders, and then Jet2's own main.
//
// Options, one "--name value" a line in ux0:data/jsrf/jet2.cfg ('#' starts a comment), then the command line. The
// platform layer reads them (jet2_platform.h Config):
//   --data <folder>      the folder with default.xbe and Media (or --xbe <path to default.xbe>)
//   --userdata <folder>  the saves; host0: puts them on the PC (the cache does not move with them)
//   --cache <folder>     the game's Z: cache (default: cache in the port's base folder, on the card)
//   --log <file>         this run's log; the platform's platform.log lies beside it
//   --env NAME=VALUE     a variable for Jet2's JSRF_ switches; JET2_DIGEST=<first>-<last> logs a hash of each
//                        frame of those ticks of the game's logic, and JET2_DIGEST_DETAIL=<draws> the first of them
//                        with at least that many draws draw by draw (digest/digest_device.h)
// and this program's own:
//   --run-for <seconds>  end the process after so long
//   --renderer gxm|null  what draws (host/renderer.cpp); gxm is the default
//   --device-thread inline|thread|check  where Jet2's Direct3D device layer runs (calls/engine.h): thread, the default,
//                        on a thread of its own (it needs the fourth core, and runs as inline without it); inline on
//                        the game thread. --env JET2_DEVICE_THREAD=... stands before this, and
//                        --env JET2_CALL_RING_KB=64..1024 sizes its ring (512), and --env JET2_CALL_TYPES=1
//                        logs the records a frame by type after each line of counts
//   --bank <file>        the GXM renderer's shader bank (default: the package's own, app0:bank.jet2gxm)
//   --razor-gpu <file>   capture one frame for Razor GPU into this file (.sgx; a host0: path reaches the PC)
//   --razor-frame <n>    which frame (default 1200)
//                        --env JET2_GPU_LIVE=0..3|rotate logs Razor's GPU live metrics of each scene every 60
//                        frames (gxm/gpu_live_vita.h); a hud_settings.ini with LIVE = 1 must lie beside the eboot
//   --shot-frames N,M    write these frames' finished pictures as BMP into --shot-dir (GXM renderer); with
//                        --env JET2_GXM_DISCARD=check each is also drawn with every alpha test kept (-rules, -keep)
//                        --env JET2_REFERENCE_BANK=<bank> each is also drawn with that bank's programs (-new,
//                        -reference; build_bank.py --reference)
//                        --env JET2_GXM_ROWS=check each is also drawn with every vertex constant row written (-rows,
//                        -whole), its first drawing with the rows the draw does not read set to NaN
//                        --env JET2_GXM_ROWS=mesh|all: which rows of a vertex program's constants a draw writes
//                        (GXM renderer; mesh, the default: those it reads with its geometry)
//                        --env JET2_GXM_SCANS=worker|inline: the thread that scans new textures and meshes (README.md)
//   --shot-dir <folder>  where (a host0: folder reaches the PC)
//   --console 1          keep echoing the log to the debug console after start-up (slow)
//   --sound-timing 1     the mixer's time a frame, to the log every 5 s (audio/sound_timing.h)
//   --sound-effects engine|direct|auto  the effects processor (audio/effects_path.h); auto is the default
#include <jet2_platform.h>

#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

#include "../calls/engine.h"
#include "../calls/option.h"
#include "../calls/platform.h"
#include "../profile/core_load.h"
#include "../profile/import_targets.h"
#include "host.h"
#include "log_queue.h"

extern "C" void jet2_gxm_log_stats(void);   // gxm/gpu_gxm.cpp
extern "C" void jet2_render_halt(void);      // gxm/render_thread_vita.cpp

// Read before main (Sony: System_Internals_Guide.md, "Specifying the Stack Size of the User Main Thread", line 6133;
// the example at line 2203). Jet2 runs the whole game on this thread. _newlib_heap_size_user is VitaSDK's: newlib's
// heap, taken whole at start. It is small because host/crt.cpp takes the program's malloc (--wrap) and serves it from
// the platform's game heap, which grows as used; what is left for newlib's is its own stdio and environment
// allocations and VirtualAlloc requests under 64 KB (memalign). Neither value has been measured on the device.
extern "C" {
unsigned int sceUserMainThreadStackSize = 2u << 20;   // Jet2's PC build has Windows' default 1 MB; twice that here
unsigned int _newlib_heap_size_user = 32u << 20;
}

// Jet2's host's and the game's C++ constructors, which link.py moves out of .init_array: they read the environment,
// make folders and write the log, and call the host (the settings, the video flags), all of which needs the folders
// below, so they run from main and not before it. The host's first, as its globals are what the game's call.
extern "C" {
extern void (* __start_jet2_host_ctors[])() __attribute__((weak));
extern void (* __stop_jet2_host_ctors[])() __attribute__((weak));
extern void (* __start_jet2_ctors[])() __attribute__((weak));
extern void (* __stop_jet2_ctors[])() __attribute__((weak));
}

int game_main();   // the game's main (include/posix.h renames it)

// Addresses in the log are this run's: the ELF (jet2.elf beside eboot.bin) is linked at 0x81000000.
extern "C" char __executable_start[];

// host/log.cpp's lines (edits.py): to the debug console during start-up (psp2run shows it; newlib's stdout goes
// nowhere), then only with --console 1; to Jet2's own log by the writer thread, and to platform.log while it is not open.
static bool g_console;
static bool g_startedUp;

void jet2_host_line(const char * line, FILE * file) {
	if (g_console || !g_startedUp) sceClibPrintf("jet2: %s\n", line);
	// host/device.cpp says this once the renderer is up: start-up is over
	if (!strcmp(line, "device ready")) g_startedUp = true;
	if (file) {
		jet2_log_queue(file, line);
		return;
	}
	jet2::log_line("%s", line);
	jet2::log_flush();
}

// HostFatal's reason, in platform.log whatever became of Jet2's log: the process ends right after.
void jet2_host_fatal(const char * format, va_list args) {
	char reason[1000];
	vsnprintf(reason, sizeof reason, format, args);
	jet2_log_queue_flush();
	sceClibPrintf("jet2: fatal: %s\n", reason);
	jet2::log_line("fatal: %s", reason);
	jet2::log_flush();
}

namespace {

constexpr const char * CONFIG = "ux0:data/jsrf/jet2.cfg";

struct Options {
	jet2::Config folders;
	std::string renderer = "gxm";
	std::string bank;
	std::string deviceThread;           // --device-thread
	std::string razorGpu, razorFrame;   // --razor-gpu, --razor-frame
	bool console = false;
	unsigned runFor = 0;   // seconds; 0: no limit
};

// The command line's options, in the same form and meaning as the file's (the platform does not give its parser out).
void AddArgument(jet2::Config & folders, const std::string & name, const std::string & value) {
	if (name == "--data") folders.data = value;
	else if (name == "--userdata") folders.userdata = value;
	else if (name == "--cache") folders.cache = value;
	else if (name == "--log") folders.log = value;
	else if (name == "--env" && value.find('=') != std::string::npos)
		folders.environment.emplace_back(value.substr(0, value.find('=')), value.substr(value.find('=') + 1));
	else folders.other.emplace_back(name, value);
}

Options ReadOptions(int argc, char ** argv) {
	Options options;
	jet2::read_config(CONFIG, options.folders);
	// the leading arguments may be the program's own path (newlib's argv[0], and the devkit's loader's)
	for (int i = 1; i + 1 < argc; i++)
		if (!strncmp(argv[i], "--", 2)) AddArgument(options.folders, argv[i], argv[i + 1]), i++;
	for (const auto & [name, value] : options.folders.other) {
		if (name == "--xbe") options.folders.data = value.substr(0, value.find_last_of("/\\"));
		else if (name == "--renderer") options.renderer = value;
		else if (name == "--run-for") options.runFor = static_cast<unsigned>(strtoul(value.c_str(), nullptr, 10));
		else if (name == "--bank") options.bank = value;
		else if (name == "--device-thread") options.deviceThread = value;
		else if (name == "--console") options.console = value != "0";
		else if (name == "--razor-gpu") options.razorGpu = value;
		else if (name == "--razor-frame") options.razorFrame = value;
		else if (name == "--shot-frames") setenv("JET2_SHOT_FRAMES", value.c_str(), 1);   // gxm/render_thread_vita.cpp
		else if (name == "--shot-dir") setenv("JET2_SHOT_DIR", value.c_str(), 1);
		else if (name == "--sound-timing") setenv("JET2_SOUND_TIMING", value.c_str(), 1);  // audio/sound_glue.cpp
		else if (name == "--sound-effects") setenv("JET2_SOUND_EFFECTS", value.c_str(), 1);
		else printf("options: %s is not one of this port's\n", name.c_str());
	}
	return options;
}

// Jet2 takes its folders from the environment (host/files.cpp:36 and 73, host/window.cpp HostIniPath) and writes
// relative paths (host/log.cpp); the platform resolves those against its base folder. Both are made the same.
void SetUp(const jet2::Config & folders) {
	sceIoMkdir(folders.base.c_str(), 0777);
	if (!folders.userdata.empty()) sceIoMkdir(folders.userdata.c_str(), 0777);
	jet2::apply_config(folders);
	const std::string log = folders.log.empty() ? folders.base + "/jet2.log" : folders.log;
	setenv("JET2_LOG", log.c_str(), 1);
	setenv("JSRF_INI", (folders.base + "/jsrf.ini").c_str(), 0);   // unless --env names another
	// the folder of the log, which may be on the PC (host0:), up to and with its last '/' or ':'
	jet2::log_open((log.substr(0, log.find_last_of("/:") + 1) + "platform.log").c_str());
	jet2::install_fatal_handlers();
	if (chdir(folders.base.c_str()))
		HostLog("cannot enter %s: files with relative paths will not be found there", folders.base.c_str());
}

// The orderly part of ending a run: the last counters and the queued log. It runs on a thread of its own because
// any of it can block on a lock that a thread in the middle of a frame holds; the run ends whether it returns or not.
int FinishLogs(SceSize, void *) {
	jet2_gxm_log_stats();
	jet2_render_halt();
	jet2::log_memory_use();
	jet2_log_queue_flush();
	jet2::log_flush();
	return 0;
}

int EndAfter(SceSize, void * argument) {
	for (unsigned left = *static_cast<unsigned *>(argument); left; left--) sceKernelDelayThread(1000000);
	HostLog("--run-for is over");
	const SceUID flush = sceKernelCreateThread("jet2_run_end", FinishLogs, 0x40, 0x4000, 0, 0, nullptr);
	if (flush >= 0 && sceKernelStartThread(flush, 0, nullptr) >= 0) {
		SceUInt patience = 4000000;   // microseconds
		int status = 0;
		sceKernelWaitThreadEnd(flush, &status, &patience);
	}
	sceClibPrintf("jet2: --run-for: ending the process\n");
	sceKernelExitProcess(0);
	return 0;
}

// The clocks a homebrew may ask for; a new process starts at lower ones (333 MHz ARM, 111 MHz GPU).
void SetClocks() {
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	jet2::log_line("clocks: ARM %d MHz, bus %d MHz, GPU %d MHz, GPU crossbar %d MHz", scePowerGetArmClockFrequency(),
	               scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
	               scePowerGetGpuXbarClockFrequency());
}

void StartRunLimit(unsigned seconds) {
	if (!seconds) return;
	const SceUID thread = sceKernelCreateThread("jet2_run_for", EndAfter, 0x40, 0x4000, 0, 0, nullptr);
	if (thread >= 0) sceKernelStartThread(thread, sizeof seconds, &seconds);
}

void Run(void (** first)(), void (** end)()) {
	for (void (** constructor)() = first; constructor < end; ++constructor) (*constructor)();
}

// What the port resolved, for a run that ends early: the folders the Xbox drive letters name, the log and the
// current folder.
void LogFolders(const jet2::Config & folders) {
	char current[256] = "?";
	getcwd(current, sizeof current);
	const char * log = getenv("JET2_LOG");
	jet2::log_line("jet2 port: base %s, data %s, userdata %s, cache %s, log %s, current folder %s", folders.base.c_str(),
	               HostNativePath(L"D:").c_str(), HostNativePath(L"U:").c_str(), HostNativePath(L"Z:").c_str(),
	               log ? log : "?", current);
	jet2::log_line("image base %p (jet2.elf is linked at 0x81000000)", static_cast<void *>(__executable_start));
	jet2::log_flush();
}

SceUID g_mainThread;

}  // namespace

// The watchdog's report of a run that stopped presenting (host/log.cpp's HostDumpThread, edits.py): what the system
// says of the main thread, and its last calls into the platform layer.
void jet2_report_main_thread() {
	SceKernelThreadInfo info{};
	info.size = sizeof info;
	if (sceKernelGetThreadInfo(g_mainThread, &info) >= 0)
		HostLog("  main thread: status %d, wait type %d, ran %llu us in all", (int)info.status, (int)info.waitType,
		        (unsigned long long)info.runClocks);
	HostLog("  image base %p (the ELF is linked at 0x81000000)", static_cast<void *>(__executable_start));
	jet2::trace_report([](const char * line) { HostLog("%s", line); });
}

int main(int argc, char ** argv) {
	char top = 0;   // near the top of this thread's stack, which the platform tells it apart by
	jet2::trace_main_stack(&top, sceUserMainThreadStackSize);
	g_mainThread = sceKernelGetThreadId();
	const Options options = ReadOptions(argc, argv);
	g_console = options.console;
	SetUp(options.folders);
	// what the port's other files read (host/renderer.cpp, gxm/gpu_gxm_vita.cpp)
	setenv("JET2_RENDERER", options.renderer.c_str(), 1);
	if (!options.bank.empty()) setenv("JET2_BANK", options.bank.c_str(), 1);
	if (!options.razorGpu.empty()) setenv("JET2_RAZOR_GPU", options.razorGpu.c_str(), 1);
	if (!options.razorFrame.empty()) setenv("JET2_RAZOR_FRAME", options.razorFrame.c_str(), 1);
	const std::string userdata = options.folders.userdata.empty() ? options.folders.base + "/save" : options.folders.userdata;
	setenv("JET2_MISS_FILE", (userdata + "/shader_misses.txt").c_str(), 0);
	LogFolders(options.folders);
	SetClocks();
	jet2::log_line("cpu3 (CapUnlocker): %s", jet2::cpu3_usable() ? "usable" : "not usable: its threads share CPU2");
	// before any constructor of the host or the game: they may start threads
	jet2::register_game_threads();
	jet2::place_current_thread(jet2::Role::Game);
	// The Direct3D device thread (spec M30): its cores are set before the threads they move are made, and the engine
	// starts below, once the host can log, before the game's first Direct3D call.
	const jet2::calls::Options device = jet2::calls::read_options(
	    options.deviceThread.c_str(), getenv("JET2_DEVICE_THREAD"), getenv("JET2_CALL_RING_KB"),
	    [](const char * line) { jet2::log_line("%s", line); });
	jet2::set_device_thread(device.mode == jet2::calls::Mode::Thread && jet2::cpu3_usable());
	jet2::log_line("start-up: running the host's constructors");
	Run(__start_jet2_host_ctors, __stop_jet2_host_ctors);
	HostLog("jet2 port: base %s, renderer %s", options.folders.base.c_str(), options.renderer.c_str());
	jet2::profile::core_load_thread(g_mainThread, "game");
	jet2::profile::core_load_start();   // with JET2_CORE_LOAD=1
	jet2_log_import_targets();   // with JET2_IMPORT_TARGETS=1, for reading a profile (profile/import_targets.h)
	jet2::log_copy_self_check();   // the program's own small memcpy and memset: no PC test runs the Vita's code
	if (options.renderer != "null" && options.renderer != "gxm")
		HostLog("there is no renderer %s: the null one is used", options.renderer.c_str());
	jet2::calls::start(device, &jet2::calls::vita_platform());
	StartRunLimit(options.runFor);
	jet2::log_line("start-up: running the game's constructors");
	Run(__start_jet2_ctors, __stop_jet2_ctors);
	jet2::log_line("start-up: the game's main");
	const int result = game_main();
	jet2::calls::stop();   // plays what is left and ends the device thread
	jet2_render_halt();
	jet2_log_queue_flush();
	fflush(nullptr);
	jet2::log_flush();
	sceKernelExitProcess(result);
	return result;
}
