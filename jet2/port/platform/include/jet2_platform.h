// The platform layer's own interface, for the port's Vita entry point, renderer and audio: thread placement, and
// (memory, paths, logging and the stall watch are declared here as they are added).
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
    std::string cache;     // --cache; empty: userdata/cache, or base/cache
    std::string log;       // --log; empty: base/jet2.log
    std::vector<std::pair<std::string, std::string>> environment;  // --env NAME=VALUE
    std::vector<std::pair<std::string, std::string>> other;        // options that are not the platform's
};

// Adds the file's options to config; false when there is no file.
bool read_config(const char* path, Config& config);
// Sets the folders, and JSRF_DATA and JSRF_SAVE (Jet2's host reads them) for the folders config names. Call before the
// game starts.
void apply_config(const Config& config);

// What a thread does, which decides where it runs (jet2::placement_for).
enum class Role {
    Game,
    Render,        // render submission
    DisplayQueue,  // libgxm's display queue thread; the renderer applies these values to it
    Mixer,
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
// The Vita priority of a thread of this placement at a Win32 priority: higher Win32 priority, lower number, within the
// same ready queue (64-127 individual, 128-191 common).
int vita_priority(const Placement& placement, int windows_priority);
// Probed once: may a thread use core 3?
bool cpu3_usable();

// Threads are recognised by their start routine; this adds one.
void register_thread_routine(const void* routine, Role role);
// Registers the game's and Jet2's thread routines, found through weak references (src/game_threads.cpp).
void register_game_threads();
// The role of the next thread the calling thread creates (for routines that cannot be named).
void set_next_thread_role(Role role);
// Places the calling thread (the main thread: Role::Game).
void place_current_thread(Role role);
// The role of a thread by its handle (Role::Unknown for a handle that names none).
Role role_of(HANDLE thread);

}  // namespace jet2
