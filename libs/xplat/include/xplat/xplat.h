#ifndef XPLAT_XPLAT_H
#define XPLAT_XPLAT_H
/*
 * xplat: the platform layer under xkrnl (spec M2 §6, M2-D5). A plain C API, so any backend can implement it.
 *
 * The reference backend is SDL3 (src/sdl/). The few functions SDL3 has no API for live in src/<os>/, and each
 * of those files starts with a comment saying why.
 *
 * On the PS Vita (src/vita/, spec M13 §3) some calls do less than they promise here, and each file says so:
 * xplat_vm_reserve allocates real memory at once and cannot be placed (xplat_vm_reserve_fixed fails), protection is
 * recorded but not enforced, xplat_thread_sample_pc fails, the window is only the event pump's (the GLES2 renderer
 * owns the display), and a path without a device ("ux0:") lies under ux0:data/jsrf/.
 *
 * Conventions: paths are UTF-8 and may use '/' or '\\'. Functions returning int return 1 on success and 0 on
 * failure unless their comment says otherwise.
 */
#include <stddef.h>
#include <stdint.h>

#if defined(_MSC_VER)
#define XPLAT_NORETURN __declspec(noreturn)
#else
#define XPLAT_NORETURN __attribute__((noreturn))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Threads ---------------------------------------------------------------------------------------------- */

typedef struct xplat_thread xplat_thread;
typedef int (*xplat_thread_fn)(void* arg);

/* Starts fn(arg) on a new thread with a stack of at least stack_size bytes (0 = the backend's default).
 * Returns NULL on failure. Every thread must be joined or detached exactly once. */
xplat_thread* xplat_thread_create(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name);
/* Waits for the thread to finish, frees it and returns fn's result. */
int xplat_thread_join(xplat_thread* thread);
/* Lets the thread run on its own; it is cleaned up when it ends. */
void xplat_thread_detach(xplat_thread* thread);
/* An id for the calling thread, unique among running threads. */
uint64_t xplat_thread_current_id(void);
/* Suspends the thread whose xplat_thread_current_id() is `thread_id`, reads its instruction pointer into *pc and
 * resumes it (per-OS: SDL3 cannot read another thread's registers). 1 on success, 0 if there is no such thread or its
 * registers cannot be read. For diagnostics (the lockstep watchdog, spec M4b-D10): the thread stops for a moment
 * wherever it is. */
int xplat_thread_sample_pc(uint64_t thread_id, uint64_t* pc);
/* The calling thread's host stack as the address range [*low, *high) the OS gave it (per-OS: SDL3 has no API for it;
 * Windows GetCurrentThreadStackLimits). 1 on success. 0 when the platform cannot say, or when the range does not fit
 * 32 bits (a 64-bit process), with the outputs unchanged. The lockstep hash (spec M4b-D12) uses it to recognise
 * pointers into guest thread stacks. */
int xplat_thread_stack_range(uint32_t* low, uint32_t* high);
/* M15-D5 host measurements: full-width bounds of the calling thread, and committed bytes in those bounds.
 * Committed bytes include the Windows guard page; this is an upper bound on stack use, not an exact call depth.
 * Each returns 0 without changing outputs when unsupported or invalid. The bounds exist on Windows, the PS Vita and
 * Linux; the committed bytes on Windows only. Spec M18-D4.1's entry check also compares with the bounds. */
int xplat_thread_host_stack_range(uintptr_t* low, uintptr_t* high);
int xplat_stack_committed_bytes(uintptr_t low, uintptr_t high, size_t* bytes);

typedef enum xplat_priority {
    XPLAT_PRIORITY_LOW,
    XPLAT_PRIORITY_NORMAL,
    XPLAT_PRIORITY_HIGH,
    XPLAT_PRIORITY_TIME_CRITICAL
} xplat_priority;
/* Sets the calling thread's scheduling priority. */
int xplat_thread_set_priority(xplat_priority priority);

/* ---- Thread placement (spec M18-D5) ------------------------------------------------------------------------ */

/* Where a thread runs: on the PS Vita a raw priority and a CPU mask, elsewhere one of the four levels.
 *   vita_priority: 64 (highest) to 191; 64-127 are per-CPU individual queues, 128-191 the common queue (VitaSDK
 *                  thread.h; the SDK System guide's scheduler). 0 at creation means the creating thread's priority, as
 *                  SDL's Vita threads are made (external/SDL/src/thread/vita/SDL_systhread.c), and in a change "leave it".
 *   vita_cpu_mask: SCE_KERNEL_CPU_MASK_USER_0 (0x10000) << n, or their sum; 0 = every CPU. Fixed once the thread runs.
 *   desktop_level: the level on a desktop, which ignores the Vita fields. */
typedef struct xplat_placement {
    int vita_priority;
    uint32_t vita_cpu_mask;
    xplat_priority desktop_level;
} xplat_placement;
/* xplat_thread_create with a placement. On the PS Vita xplat calls sceKernelCreateThread itself (src/vita/
 * thread_placed.cpp), because SDL's Vita threads are always created at the creator's priority on every CPU; desktops
 * create through SDL and the new thread sets its level before fn runs. The thread is registered for the census as
 * xplat_thread_create's are. NULL on failure. */
xplat_thread* xplat_thread_create_placed(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name,
                                         xplat_placement placement);
/* Changes another running thread's priority (any xplat thread): the PS Vita by its UID (sceKernelChangeThreadPriority,
 * vita_priority; its CPUs cannot change), Windows by SetThreadPriority (desktop_level, SDL's mapping), POSIX not at all
 * (it accepts the call). 1 on success. */
int xplat_thread_set_priority_of(xplat_thread* thread, xplat_placement placement);
/* Sets the calling thread's priority from a placement: the Vita's raw priority (nothing when it is 0), a desktop's
 * level. For threads xplat did not create, which raise or lower themselves (the Vita's render thread, SDL's audio
 * thread). 1 on success. */
int xplat_thread_set_own_placement(xplat_placement placement);
/* Whether this application may run a thread on CPU `cpu` (0-3): on the PS Vita, whether the kernel accepts a thread
 * created with that CPU's mask (CPU3's, SCE_KERNEL_CPU_MASK_SYSTEM, is refused to applications by a stock kernel); the
 * probe thread is created dormant and deleted. On a desktop, whether the machine has that many logical CPUs. 1 or 0. */
int xplat_cpu_usable(int cpu);

/* Ends the calling thread at once, from any call depth (per-OS: SDL3 can only end a thread by returning from
 * its function). The thread must have been detached; joining it afterwards is not supported. */
XPLAT_NORETURN void xplat_thread_exit(int code);

/* The number of logical CPU cores (hardware threads) the machine has, at least 1. */
int xplat_cpu_count(void);

/* ---- Thread census (spec M18-D1) ------------------------------------------------------------------------ */

/* A thread the census can name: its xplat_thread_current_id() (the thread's SceUID on the PS Vita) and a name. */
typedef struct xplat_thread_record {
    uint64_t id;
    char name[32];
} xplat_thread_record;
/* Registers the calling thread under `name` (cut to 31 bytes). xplat_thread_create registers every thread it starts;
 * the host registers the threads xplat did not create (the process main thread, SDL's audio thread). The registry
 * holds the 64 newest records: past that the oldest is dropped. A joined thread's record is removed. */
void xplat_thread_register_current(const char* name);
/* Copies up to `max` records, oldest first, into `out` (which may be NULL when max is 0); returns how many are
 * registered. */
size_t xplat_thread_registry(xplat_thread_record* out, size_t max);

/* One thread's scheduling statistics. On the PS Vita they come from sceKernelGetThreadInfo (VitaSDK
 * psp2common/kernel/threadmgr.h): runClocks (microseconds the thread has run, a SceKernelSysClock), lastExecutedCpuId,
 * changeCpuCount, currentPriority and currentCpuAffinityMask. */
typedef struct xplat_thread_stats {
    uint64_t run_us;
    int32_t last_cpu;
    int32_t cpu_changes;
    int32_t priority;
    uint32_t affinity;
} xplat_thread_stats;
/* 1 and the thread's statistics in *out; 0 (out unchanged) when the thread is gone or the platform gives none (every
 * desktop: per-OS, src/vita/census.cpp and src/common/census_none.cpp). */
int xplat_thread_stats_of(uint64_t id, xplat_thread_stats* out);

/* One CPU's statistics since boot. On the PS Vita they come from sceKernelGetSystemInfo (VitaSDK
 * psp2/kernel/threadmgr/thread.h): cpuInfo[i].idleClock (microseconds idle) and threadSwitchCount. */
typedef struct xplat_cpu_stats {
    uint64_t idle_us;
    uint32_t switches;
} xplat_cpu_stats;
/* Fills up to `max` CPUs' statistics, CPU 0 first, and returns how many it filled; 0 where the platform gives none. */
int xplat_read_cpu_stats(xplat_cpu_stats* out, int max);

/* A hint for one turn of a busy-wait loop: on x86 the PAUSE instruction, which lets the core's other hardware thread
 * run and avoids the memory-order mis-speculation penalty when the loop ends. It never sleeps or yields the time slice.
 * A no-op where no such hint is implemented. Per-OS (src/win32/cpu_relax.cpp, src/posix/cpu_relax.cpp). */
void xplat_cpu_relax(void);

/* Sleeps for at least `ns` nanoseconds, with about microsecond accuracy. Any value is accepted, and huge values
 * really do sleep (UINT64_MAX is about 584 years). 0 gives up the time slice, like NT's zero-length delay. */
void xplat_sleep_ns(uint64_t ns);
/* Gives up the rest of the calling thread's time slice to another ready thread, if there is one. */
void xplat_yield(void);

/* Asks the OS to keep timed waits at 1 ms resolution for the rest of the process (Windows; a no-op elsewhere). Call it
 * once at startup. SDL already requests 1 ms, but Windows 11 ignores that request for a process whose windows are
 * all hidden, minimised or occluded, and every timed wait (xplat_cond_wait_timeout_ns, xplat_sleep_ns) then wakes
 * on the 15.6 ms system tick; the vblank source and Swap would drop fields. This also opts the process out of that
 * throttling (PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION). It cannot fail visibly: on a Windows without the
 * throttling API the request is simply not needed. */
void xplat_request_precise_timers(void);

/* ---- Mutexes and condition variables ------------------------------------------------------------------- */

typedef struct xplat_mutex xplat_mutex;
/* Mutexes are recursive: the owner may lock again and must unlock as many times. NULL on failure. */
xplat_mutex* xplat_mutex_create(void);
void xplat_mutex_lock(xplat_mutex* m);
/* 1 if the mutex is now held by the caller, 0 if another thread holds it. */
int xplat_mutex_try_lock(xplat_mutex* m);
void xplat_mutex_unlock(xplat_mutex* m);
void xplat_mutex_destroy(xplat_mutex* m);

typedef struct xplat_cond xplat_cond;
/* NULL on failure. */
xplat_cond* xplat_cond_create(void);
/* The mutex must be locked exactly once by the caller (not recursively). */
void xplat_cond_wait(xplat_cond* c, xplat_mutex* m);
/* 1 if signaled, 0 on timeout. The timeout is rounded up to whole milliseconds and capped at about 24.8 days
 * (INT32_MAX ms), so UINT64_MAX means "wait that long", not "do not wait". */
int xplat_cond_wait_timeout_ns(xplat_cond* c, xplat_mutex* m, uint64_t ns);
void xplat_cond_signal(xplat_cond* c);
void xplat_cond_broadcast(xplat_cond* c);
void xplat_cond_destroy(xplat_cond* c);

/* Counting semaphores (spec M18-D4.6: the recorder thread's handshake). Unlike a mutex and condition variable, posting
 * and waiting take no lock the other thread could hold while preempted: the PS Vita's are kernel semaphores (SDL's
 * sceKernelCreateSema), Windows' Win32 semaphores, POSIX's sem_t. NULL on failure. */
typedef struct xplat_semaphore xplat_semaphore;
xplat_semaphore* xplat_semaphore_create(uint32_t initial_count);
void xplat_semaphore_post(xplat_semaphore* s);
/* 1 if a post was taken, 0 on timeout. The timeout is rounded up to whole milliseconds, as condition waits are. */
int xplat_semaphore_wait_timeout_ns(xplat_semaphore* s, uint64_t ns);
void xplat_semaphore_destroy(xplat_semaphore* s);

/* ---- Time --------------------------------------------------------------------------------------------- */

/* Nanoseconds from an arbitrary start; never goes backwards. */
uint64_t xplat_monotonic_ns(void);
/* Wall-clock time: nanoseconds since 1970-01-01 00:00:00 UTC. */
int64_t xplat_utc_ns(void);

/* ---- Files -------------------------------------------------------------------------------------------- */

typedef struct xplat_file xplat_file;
typedef enum xplat_open_mode {
    XPLAT_OPEN_READ,          /* existing file, read only */
    XPLAT_OPEN_READ_WRITE,    /* existing file, read and write */
    XPLAT_CREATE_READ_WRITE   /* create the file, or empty an existing one; read and write */
} xplat_open_mode;

/* NULL if the file cannot be opened (for example it does not exist and the mode does not create it).
 *
 * Sharing (SDL3 on Windows fixes this; it cannot be changed here): a handle opened for writing shares nothing, a
 * handle opened for reading only shares reading, and nothing ever shares deletion. So while a file is open:
 * a second XPLAT_OPEN_READ_WRITE / XPLAT_CREATE_READ_WRITE open of it fails, a read-write open of a file that is
 * open for reading fails, an XPLAT_OPEN_READ open of a file that is open for writing fails, and xplat_remove /
 * xplat_rename of it fail. Several read-only opens work together. */
xplat_file* xplat_file_open(const char* path, xplat_open_mode mode);
/* Bytes read (0 at or past the end), or -1 on error. */
int64_t xplat_file_read_at(xplat_file* f, uint64_t offset, void* buffer, size_t length);
/* Bytes written (always `length` on success), or -1 on error. Writing past the end extends the file. */
int64_t xplat_file_write_at(xplat_file* f, uint64_t offset, const void* buffer, size_t length);
/* The file's length in bytes, or -1 on error. */
int64_t xplat_file_size(xplat_file* f);
/* Truncates or extends the file to `size` bytes (per-OS: SDL3 cannot change a file's length). */
int xplat_file_set_size(xplat_file* f, uint64_t size);
int xplat_file_flush(xplat_file* f);
void xplat_file_close(xplat_file* f);

typedef enum xplat_path_type { XPLAT_PATH_NONE, XPLAT_PATH_FILE, XPLAT_PATH_DIRECTORY } xplat_path_type;
typedef struct xplat_path_info {
    xplat_path_type type;
    uint64_t size;                               /* bytes, files only */
    int64_t create_ns, modify_ns, access_ns;     /* like xplat_utc_ns */
} xplat_path_info;
/* 1 and fills *out if the path exists; 0 (with out->type = XPLAT_PATH_NONE) if it does not. */
int xplat_stat(const char* path, xplat_path_info* out);

/* 1 if the path itself is a link (a symbolic link, or on Windows a junction or any other reparse point), not the
 * thing it points to; 0 if it is not, or does not exist. Per-OS because SDL3 cannot tell: xplat_stat uses
 * SDL_GetPathInfo, which follows a link on POSIX (stat) and on Windows reads the link's own attributes without
 * checking the reparse-point bit; either way a link to a directory is reported as a directory. Code that walks
 * folders must check xplat_is_link before descending, or it reaches outside the folder it was given.
 * xplat_remove (SDL_RemovePath) does not follow a link: it removes the link itself and leaves the target alone. */
int xplat_is_link(const char* path);

/* Called once per entry (not "." or ".."); return 1 to continue, 0 to stop. */
typedef int (*xplat_dir_fn)(void* user, const char* name);
int xplat_list_dir(const char* path, xplat_dir_fn fn, void* user);
/* Creates the directory and any missing parents. Succeeds if it already exists. */
int xplat_mkdir(const char* path);
/* Removes a file or an empty directory. */
int xplat_remove(const char* path);
/* Renames a file or directory, replacing an existing file at `to`. */
int xplat_rename(const char* from, const char* to);
/* Writes to `out` the path with each component in the case it has on disk, so that a name looked up without
 * regard to case (like FATX does) also works on case-sensitive host file systems (per-OS). 0 if it does not
 * fit in out_size bytes. */
int xplat_resolve_case(const char* path, char* out, size_t out_size);

/* ---- Virtual memory (per-OS: SDL3 has no virtual-memory API) ---------------------------------------- */

enum { XPLAT_VM_NOACCESS = 0, XPLAT_VM_READ = 1, XPLAT_VM_WRITE = 2, XPLAT_VM_EXEC = 4 };
enum { XPLAT_VM_FREE, XPLAT_VM_RESERVED, XPLAT_VM_COMMITTED };

/* Reserves `size` bytes of address space, inaccessible until committed. With a non-NULL address the reservation
 * starts there, rounded down to xplat_vm_granularity() like NT does (so check the result). With below_2gb set,
 * the whole range is below 0x80000000. NULL on failure. */
void* xplat_vm_reserve(void* address, size_t size, int below_2gb);
/* Reserves `size` bytes exactly at `address`, which must be a multiple of xplat_vm_granularity(); NULL if any of that
 * range is taken or the address is not aligned (it is never moved or rounded). The guest arena (spec M4b-D2). */
void* xplat_vm_reserve_fixed(void* address, size_t size);
/* Commits pages inside a reservation; committed memory reads as zero until written. */
int xplat_vm_commit(void* address, size_t size, int prot);
int xplat_vm_decommit(void* address, size_t size);
/* Releases a whole reservation; `address` must be what xplat_vm_reserve returned. */
int xplat_vm_release(void* address);
/* Changes the protection of committed pages; *old_prot (if not NULL) receives the previous protection. */
int xplat_vm_protect(void* address, size_t size, int prot, int* old_prot);

typedef struct xplat_vm_region {
    void* base;              /* start of the run of pages with the same state and protection */
    void* allocation_base;   /* start of the reservation (NULL for free memory) */
    size_t size;             /* bytes in the run */
    int state;               /* XPLAT_VM_FREE / _RESERVED / _COMMITTED */
    int prot;                /* XPLAT_VM_* bits of committed pages, 0 otherwise */
    int allocation_prot;     /* protection the reservation was made with */
} xplat_vm_region;
int xplat_vm_query(const void* address, xplat_vm_region* out);
size_t xplat_vm_page_size(void);
/* Reservations start at multiples of this. */
size_t xplat_vm_granularity(void);

/* ---- Window (spec M3a §4.5) ----------------------------------------------------------------------------- */

typedef struct xplat_window xplat_window;

/* Creates a window of width x height pixels with a UTF-8 title. hidden = 1 creates it hidden (tests). The first call
 * starts the backend's video subsystem. The window, xplat_pump_events() and xplat_window_destroy() belong to the
 * thread that created the window (SDL3 requires this for windows and their events), which in jsrf.exe is the main
 * thread. Returns NULL on failure, with the reason in xplat_last_error(). */
xplat_window* xplat_window_create(const char* title, int width, int height, int hidden);
/* xplat_window_create_ex's flags. */
enum {
    XPLAT_WINDOW_HIDDEN = 1,      /* create the window hidden (tests) */
    XPLAT_WINDOW_OPENGL_ES = 2    /* make it for an OpenGL ES 2.0 context (rhi's GLES2 backend, spec M13 §3): SDL's GL
                                     attributes ask for ES 2.0 before the window exists, because some platforms choose
                                     the window's pixel format as they create it */
};
/* xplat_window_create with flags (XPLAT_WINDOW_*). On the PS Vita the window is only the event pump's: the display
 * belongs to the GLES2 backend (vitaGL), and the size is recorded but not used. */
xplat_window* xplat_window_create_ex(const char* title, int width, int height, uint32_t flags);
void xplat_window_set_title(xplat_window* window, const char* title);
void xplat_window_destroy(xplat_window* window);
/* The backend's own window handle, for a renderer backend built on the same library: an SDL_Window* for the SDL3
 * backend. Nothing else should use it. */
void* xplat_window_native(xplat_window* window);
/* Handles every pending window event. Returns 1 while the window is open and 0 once the user asked to close it
 * (the close button, or a quit request); after that it keeps returning 0. */
int xplat_pump_events(void);
/* The last error the backend reported on this thread; "" when there is none. Never NULL. */
const char* xplat_last_error(void);

/* ---- Input (spec M4a §4.1, M4a-D5 to D8) ---------------------------------------------------------------- */

/* Xbox controller ports. */
enum { XPLAT_INPUT_PORTS = 4 };

/* Digital buttons: the bits of the Xbox XINPUT_GAMEPAD.wButtons (XDK xbox.h, XINPUT_GAMEPAD_DPAD_UP ...). */
enum {
    XPLAT_PAD_DPAD_UP = 0x0001,
    XPLAT_PAD_DPAD_DOWN = 0x0002,
    XPLAT_PAD_DPAD_LEFT = 0x0004,
    XPLAT_PAD_DPAD_RIGHT = 0x0008,
    XPLAT_PAD_START = 0x0010,
    XPLAT_PAD_BACK = 0x0020,
    XPLAT_PAD_LEFT_THUMB = 0x0040,
    XPLAT_PAD_RIGHT_THUMB = 0x0080
};
/* Indexes into xplat_pad_state.analog: the Xbox's analog buttons in XINPUT_GAMEPAD.bAnalogButtons order (XDK xbox.h,
 * XINPUT_GAMEPAD_A ... XINPUT_GAMEPAD_RIGHT_TRIGGER). */
enum {
    XPLAT_PAD_A = 0,
    XPLAT_PAD_B = 1,
    XPLAT_PAD_X = 2,
    XPLAT_PAD_Y = 3,
    XPLAT_PAD_BLACK = 4,
    XPLAT_PAD_WHITE = 5,
    XPLAT_PAD_LEFT_TRIGGER = 6,
    XPLAT_PAD_RIGHT_TRIGGER = 7
};

/* One port's pad in Xbox gamepad terms (M4a-D5): digital buttons, eight analog bytes (0 to 255; A, B, X, Y, Black and
 * White are always 0 or 255) and thumbsticks from -32768 to 32767 with Y up positive. */
typedef struct xplat_pad_state {
    uint16_t buttons;
    uint8_t analog[8];
    int16_t thumb_lx, thumb_ly, thumb_rx, thumb_ry;
} xplat_pad_state;

/* Starts input on the window's thread, after xplat_window_create (SDL3 delivers gamepad and keyboard events there).
 * From then on xplat_pump_events() also reads gamepads and keys and publishes one snapshot per port (M4a-D7):
 *  - SDL gamepads take ports 0-3 in connection order (the lowest port without a gamepad); a fifth is not used;
 *  - the keyboard is port 0 whenever no gamepad is on port 0 (M4a-D6), with the key map of M4a-D5.
 * Gamepads are read even while the window has no focus (plan ruling R8). Returns 1 with gamepads, or 0 when SDL's
 * gamepad subsystem cannot start (the reason is in xplat_last_error()); the keyboard works either way. A second call
 * changes nothing and returns the first call's result. */
int xplat_input_init(void);
/* Closes the gamepads and stops input; every port reads as empty afterwards. Same thread as xplat_input_init. */
void xplat_input_shutdown(void);
/* The functions below may be called from any thread: they read the snapshot the last xplat_pump_events() published. */
/* Bit n set: port n has a device. 0 before xplat_input_init. */
uint32_t xplat_input_connected_mask(void);
/* A change counter per port (plan ruling R2): it grows by one whenever a device arrives on the port or leaves it,
 * including a gamepad taking port 0 from the keyboard and giving it back. 0 for a port out of range. */
uint32_t xplat_input_port_generation(int port);
/* 1 and the port's state in *out when the port has a device; 0 and a neutral *out (all zero) otherwise. */
int xplat_input_pad_state(int port, xplat_pad_state* out);
/* Sets a port's rumble motors (left = low-frequency, right = high-frequency, 0 to 65535). The next xplat_pump_events()
 * hands them to the gamepad (SDL_RumbleGamepad); on the keyboard, or a port without a device, nothing happens. */
void xplat_input_rumble(int port, uint16_t left, uint16_t right);

/* ---- Audio output (spec M6-D7) ----------------------------------------------------------------------------- */

typedef struct xplat_audio xplat_audio;

/* Opens the default playback device for 16-bit signed interleaved samples at `rate` frames per second and `channels`
 * channels, and starts it. `driver` names the backend's audio driver ("dummy" plays nothing and needs no device:
 * tests), or NULL for the default. The first call starts the backend's audio subsystem. Returns NULL on failure (no
 * device), with the reason in xplat_last_error(). */
xplat_audio* xplat_audio_open(const char* driver, uint32_t rate, uint32_t channels);
/* The device's name, for the log. Never NULL. */
const char* xplat_audio_device_name(xplat_audio* audio);
/* Appends `frames` frames to the device's queue. 1 on success. Any thread. */
int xplat_audio_queue(xplat_audio* audio, const int16_t* samples, uint32_t frames);
/* How many queued frames the device has not played yet. Any thread. */
uint32_t xplat_audio_queued_frames(xplat_audio* audio);
/* Spec M18-D5: how often the device asked for more audio than was queued, counted once audio has been queued for 2 s
 * (SDL's get-callback, additional_amount > 0). That callback also registers SDL's audio thread with the thread census
 * as "SDL audio". Any thread. */
uint64_t xplat_audio_underruns(xplat_audio* audio);
/* Spec M18-D5: the placement the device's own thread (SDL's, which xplat does not create) gives itself at its next
 * get-callback, with xplat_thread_set_own_placement, so it lands at its role's priority whoever created it. Any thread;
 * set it once, before the thread is needed there. */
void xplat_audio_set_role_priority(xplat_audio* audio, xplat_placement placement);
/* 1 once the device's thread has made its first get-callback, a placement set before it applied; 0 before, and for
 * NULL. Any thread. The PS Vita's render thread waits for it before it raises itself above the creator SDL's thread
 * took its priority from. */
int xplat_audio_first_callback_seen(const xplat_audio* audio);
void xplat_audio_close(xplat_audio* audio);

#ifdef __cplusplus
}
#endif

#endif /* XPLAT_XPLAT_H */
