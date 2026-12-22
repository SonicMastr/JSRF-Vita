// The Vita process's entry: its memory budget, the port's options and folders, and then Jet2's own main.
//
// Options, one "--name value" a line in ux0:data/jsrf/jet2.cfg ('#' starts a comment), then the command line. The
// platform layer reads them (jet2_platform.h Config):
//   --data <folder>      the folder with default.xbe and Media (or --xbe <path to default.xbe>)
//   --userdata <folder>  the saves (and the cache below them); host0: puts them on the PC
//   --cache <folder>     the game's Z: cache
//   --log <file>         this run's log; the platform's platform.log lies beside it
//   --env NAME=VALUE     a variable for Jet2's JSRF_ switches
// and this program's own:
//   --run-for <seconds>  end the process after so long
//   --renderer null|gxm  only "null" (gxm/null_device.cpp) exists
#include <jet2_platform.h>

#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

#include "host.h"

// Read before main (Sony: System_Internals_Guide.md, "Specifying the Stack Size of the User Main Thread", line 6133;
// the example at line 2203). Jet2 runs the whole game on this thread. _newlib_heap_size_user is VitaSDK's: newlib's
// heap, taken whole at start. It is small because host/crt.cpp takes the program's malloc (--wrap) and serves it from
// the platform's game heap, which grows as used; what is left for newlib's is its own stdio and environment
// allocations and VirtualAlloc requests under 64 KB (memalign). Neither value has been measured on the device.
extern "C" {
unsigned int sceUserMainThreadStackSize = 1u << 20;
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

// host/log.cpp's lines (edits.py): every one to the debug console, which psp2run shows (newlib's stdout goes nowhere),
// and to platform.log while Jet2's own log is not open.
void jet2_host_line(const char * line, bool logged) {
	sceClibPrintf("jet2: %s\n", line);
	if (logged) return;
	jet2::log_line("%s", line);
	jet2::log_flush();
}

// HostFatal's reason, in platform.log whatever became of Jet2's log: the process ends right after.
void jet2_host_fatal(const char * format, va_list args) {
	char reason[1000];
	vsnprintf(reason, sizeof reason, format, args);
	sceClibPrintf("jet2: fatal: %s\n", reason);
	jet2::log_line("fatal: %s", reason);
	jet2::log_flush();
}

namespace {

constexpr const char * CONFIG = "ux0:data/jsrf/jet2.cfg";

struct Options {
	jet2::Config folders;
	std::string renderer = "null";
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

int EndAfter(SceSize, void * argument) {
	for (unsigned left = *static_cast<unsigned *>(argument); left; left--) sceKernelDelayThread(1000000);
	HostLog("--run-for is over");
	fflush(nullptr);
	jet2::log_flush();
	sceKernelExitProcess(0);
	return 0;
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
	SetUp(options.folders);
	LogFolders(options.folders);
	// before any constructor of the host or the game: they may start threads
	jet2::register_game_threads();
	jet2::place_current_thread(jet2::Role::Game);
	Run(__start_jet2_host_ctors, __stop_jet2_host_ctors);
	HostLog("jet2 port: base %s, renderer %s", options.folders.base.c_str(), options.renderer.c_str());
	if (options.renderer != "null") HostLog("renderer %s does not exist yet: the null one is used", options.renderer.c_str());
	StartRunLimit(options.runFor);
	Run(__start_jet2_ctors, __stop_jet2_ctors);
	const int result = game_main();
	fflush(nullptr);
	jet2::log_flush();
	sceKernelExitProcess(result);
	return result;
}
