// The platform layer's own interface, for the port's Vita entry point, renderer and audio: folders, the log and
// thread placement.
#pragma once

#include <stddef.h>
#include <windows.h>

#include <string>
#include <utility>
#include <vector>

namespace jet2 {

// ux0:data/jsrf/jet2.cfg: the port's folders and environment, one "--option value" per line ('#' comments). The Xbox
// drive letters map to these folders: D: data, T: and U: userdata, Z: cache.
struct Config {
    std::string base = "ux0:data/jsrf";
    std::string data;      // --data; empty: base/game
    std::string userdata;  // --userdata (saves); empty: base/save
    std::string cache;     // --cache; empty: base/cache
    std::string log;       // --log; empty: base/jet2.log
    std::vector<std::pair<std::string, std::string>> environment;  // --env NAME=VALUE
    std::vector<std::pair<std::string, std::string>> other;        // options that are not the platform's
};

// Adds the file's options to config; false when there is no file.
bool read_config(const char* path, Config& config);
// Sets the folders, and JSRF_DATA and JSRF_SAVE (Jet2's host reads them) for the folders config names. Call before the
// game starts.
void apply_config(const Config& config);

// The log file (ux0:data/jsrf/jet2.log, or --log). Lines logged before it is opened are kept for it. A thread of low
// priority writes them; log_flush and fatal write at once.
void log_open(const char* path);
void log_line(const char* format, ...) __attribute__((format(printf, 1, 2)));
void log_flush();
void log_close();
// Writes "fatal: <reason>" and ends the process with exit code 3.
[[noreturn]] void fatal(const char* format, ...) __attribute__((format(printf, 1, 2)));
// std::terminate (an exception nobody caught), abort() and operator new's failure then write their reason too. (A
// memory fault cannot be caught on the Vita: it leaves a core dump.)
void install_fatal_handlers();

// On the Vita the C library's memcpy, memmove and memset are the program's own for small sizes
// (src/vita/libc_copy_vita.cpp). Checks them against a byte loop and logs the result; call once, after log_open.
void log_copy_self_check();

// Logs how much main memory the run has used at most. The C library's heap counts as used, whatever is free in it.
void log_memory_use();

// A block of the game's heap as it is, for data that is written whole at once. The program's malloc zeroes every block
// (Jet2's host is written for that). nullptr when out of memory. free_unset gives it back; free() must not.
void* alloc_unset(size_t bytes);
void free_unset(void* block);

// What a thread does, which decides where it runs (jet2::placement_for).
enum class Role {
    Game,
    Render,        // render submission
    Device,        // the Direct3D device layer's thread (spec M30), only when it is on
    DisplayQueue,  // libgxm's display queue thread; the renderer applies these values to it
    Mixer,
    SoundOutput,  // SDL's thread that feeds the sound device; it places itself (audio/sound_glue.cpp)
    VBlank,
    AdxVsync0,
    AdxVsync1,
    AdxSafe,  // never runs: CRI's single-CPU lock is a mutex here
    AdxIdle,  // ADX's mwidle server
    Watchdog,
    FileStream,  // MUSASHI's alertable file-stream thread
    IoWorker,    // the platform layer's overlapped-read thread
    Worker,      // MUSASHI's CThread workers
    Graffiti,    // one-shot scan and picture threads
    LogWriter,
    Scan,  // the renderer's scans of new textures and meshes (gxm/scans.h)
    Encode,  // the renderer's recording of the device's calls (gxm/backend.h), only with the fourth core
    StageList,  // the job that makes the stage's sorted list during the game's draw (game/stage_list.h)
    Unknown,
    Count
};

struct Placement {
    const char* name;
    unsigned cpu_mask;  // SCE_KERNEL_CPU_MASK_*
    int priority;       // Vita numbering, at Win32 priority 0; lower is higher
    size_t stack_bytes;
    bool fixed_priority;  // SetThreadPriority does not move it
};

// cpu3: the fourth core is usable (CapUnlocker installed).
Placement placement_for(Role role, bool cpu3);
// The Direct3D device thread is on (spec M30-D11): with the fourth core, placement_for answers with the cores that give
// it core 1 and the renderer core 2. Before the threads it moves are started.
void set_device_thread(bool on);
// The Vita priority of a thread of this placement at a Win32 priority: higher Win32 priority, lower number, within the
// same ready queue (64-127 individual, 128-191 common).
int vita_priority(const Placement& placement, int windows_priority);
// Probed once: may a thread use core 3?
bool cpu3_usable();

// Threads are recognised by their start routine; this adds one. `name` (static text; null: the role's) is what the log
// calls its threads.
void register_thread_routine(const void* routine, Role role, const char* name = nullptr);
// The name the routine was registered with; null for none.
const char* name_of_routine(const void* routine);
// The role a routine is registered for (Role::Unknown: none), for a caller that starts it through a routine of its own.
Role role_of_routine(const void* routine);
// Registers the game's and Jet2's thread routines, found through weak references (src/game_threads.cpp).
void register_game_threads();
// The role of the next thread the calling thread creates (for routines that cannot be named).
void set_next_thread_role(Role role);
// Its name (static text).
void set_next_thread_name(const char* name);
// For a run that stops presenting: the calling code's stack is the main thread's (near_top: the address of a local of
// main, bytes its size), and trace_report writes the last calls that thread made into the layer.
void trace_main_stack(const void* near_top, size_t bytes);
void trace_report(void (*put)(const char* line));
// The same call log, for the port's own waits (the renderer's).
void trace_call(const char* name, const void* caller);
// Places the calling thread (the main thread: Role::Game).
void place_current_thread(Role role);
// The role of a thread by its handle (Role::Unknown for a handle that names none).
Role role_of(HANDLE thread);
// What the log calls the thread; "" for a handle that names none.
const char* name_of(HANDLE thread);
// Whether the mods folder (its name ends with a backslash) holds anything but the folders Jet2 keeps there itself
// (graffiti, music, skins).
bool has_mods(const wchar_t* folder);

}  // namespace jet2
