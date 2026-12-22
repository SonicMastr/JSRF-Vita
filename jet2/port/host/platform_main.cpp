// The Vita process's entry: its memory budget, the port's options, and then Jet2's own main.
//
// Options, one "--name value" a line in ux0:data/jsrf/jet2.cfg ('#' starts a comment), then the command line:
//   --data <folder>      the folder with default.xbe and Media (or --xbe <path to default.xbe>)
//   --userdata <folder>  saves, cache, jsrf.ini and logs; host0: puts them on the PC
//   --log <file>         this run's log
//   --run-for <seconds>  end the process after so long
//   --renderer null|gxm  only "null" (gxm/null_device.cpp) exists
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#if __has_include(<jet2_platform.h>)
#include <jet2_platform.h>
#endif

#include "host.h"

// Read before main (Sony: System_Internals_Guide.md, "Specifying the Stack Size of the User Main Thread", line 6133;
// the example at line 2203). Jet2 runs the whole game on this thread. _newlib_heap_size_user is VitaSDK's: the C
// heap, which holds the game's operator new and the host's caches. Neither value has been measured on the device.
extern "C" {
unsigned int sceUserMainThreadStackSize = 1u << 20;
unsigned int _newlib_heap_size_user = 128u << 20;
}

// The game's C++ constructors, which link.py moves out of .init_array: they call the host (the settings, the video
// flags), which needs the paths below, so they run from main and not before it.
extern "C" {
extern void (* __start_jet2_ctors[])() __attribute__((weak));
extern void (* __stop_jet2_ctors[])() __attribute__((weak));
}

int game_main();   // the game's main (include/posix.h renames it)

namespace {

constexpr const char * CONFIG = "ux0:data/jsrf/jet2.cfg";

struct Options {
	std::string data = "ux0:data/jsrf/game";
	std::string userdata = "ux0:data/jsrf/userdata";
	std::string log = "ux0:data/jsrf/jet2.log";
	std::string renderer = "null";
	unsigned runFor = 0;   // seconds; 0: no limit
};

void Apply(Options & options, const std::string & name, const std::string & value) {
	if (name == "--data") options.data = value;
	else if (name == "--xbe") options.data = value.substr(0, value.find_last_of("/\\"));
	else if (name == "--userdata") options.userdata = value;
	else if (name == "--log") options.log = value;
	else if (name == "--renderer") options.renderer = value;
	else if (name == "--run-for") options.runFor = static_cast<unsigned>(strtoul(value.c_str(), nullptr, 10));
	else printf("options: %s is not one of this port's\n", name.c_str());
}

void ReadConfig(Options & options) {
	FILE * file = fopen(CONFIG, "r");
	if (!file) return;
	char line[512];
	while (fgets(line, sizeof line, file)) {
		char * name = line;
		if (!strncmp(name, "\xEF\xBB\xBF", 3)) name += 3;   // a Windows editor's byte order mark
		name += strspn(name, " \t");
		name[strcspn(name, "\r\n")] = 0;
		if (strncmp(name, "--", 2)) continue;
		char * value = name + strcspn(name, " \t");
		if (*value) *value++ = 0;
		value += strspn(value, " \t");
		Apply(options, name, value);
	}
	fclose(file);
}

Options ReadOptions(int argc, char ** argv) {
	Options options;
	ReadConfig(options);
	// the leading arguments may be the program's own path (newlib's argv[0], and the devkit's loader's)
	for (int i = 1; i + 1 < argc; i++)
		if (!strncmp(argv[i], "--", 2)) Apply(options, argv[i], argv[i + 1]), i++;
	return options;
}

// Jet2 takes its folders from the environment (host/files.cpp:36 and 73, host/window.cpp HostIniPath) and writes its
// log and cache by relative paths (host/log.cpp OpenLog).
void SetUp(const Options & options) {
	sceIoMkdir(options.userdata.c_str(), 0777);
	setenv("JSRF_DATA", options.data.c_str(), 1);
	setenv("JSRF_SAVE", (options.userdata + "/save").c_str(), 1);
	setenv("JSRF_INI", (options.userdata + "/jsrf.ini").c_str(), 1);
	setenv("JET2_LOG", options.log.c_str(), 1);
	if (chdir(options.userdata.c_str()))
		HostLog("cannot enter %s: files with relative paths will not be found there", options.userdata.c_str());
}

int EndAfter(SceSize, void * argument) {
	for (unsigned left = *static_cast<unsigned *>(argument); left; left--) sceKernelDelayThread(1000000);
	HostLog("--run-for is over");
	fflush(nullptr);
	sceKernelExitProcess(0);
	return 0;
}

void StartRunLimit(unsigned seconds) {
	if (!seconds) return;
	const SceUID thread = sceKernelCreateThread("jet2_run_for", EndAfter, 0x40, 0x4000, 0, 0, nullptr);
	if (thread >= 0) sceKernelStartThread(thread, sizeof seconds, &seconds);
}

void RunGameConstructors() {
	for (void (** constructor)() = __start_jet2_ctors; constructor < __stop_jet2_ctors; ++constructor) (*constructor)();
}

}  // namespace

int main(int argc, char ** argv) {
	const Options options = ReadOptions(argc, argv);
	SetUp(options);
	HostLog("jet2 port: data %s, userdata %s, renderer %s", options.data.c_str(), options.userdata.c_str(),
	        options.renderer.c_str());
	if (options.renderer != "null") HostLog("renderer %s does not exist yet: the null one is used", options.renderer.c_str());
#if __has_include(<jet2_platform.h>)
	// before any game constructor: they may start threads
	jet2::register_game_threads();
	jet2::place_current_thread(jet2::Role::Game);
#endif
	StartRunLimit(options.runFor);
	RunGameConstructors();
	const int result = game_main();
	fflush(nullptr);
	sceKernelExitProcess(result);
	return result;
}
