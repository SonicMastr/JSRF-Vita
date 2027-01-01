"""The choice among Jet2's source changes for a 32-bit target, in one table each.

Jet2 builds its game for 64-bit systems only. Its changes are of two kinds: fixes that any native build needs, and
what a pointer of 8 bytes forces. The rule here:

  KEEP  x64/edits.py (EDITS and HOOKS), x64/ptr32_fixes.py and x64/wide.py. ptr32.h makes __ptr32 nothing, so the
        entries that only spell it change nothing on this target; wide.py's structures are the ones its data loaders
        (src/JSRF/Files/Wide*.cpp) and the src/ overlays are written against, and with 4-byte pointers they have the
        Xbox's layout again. Dropping wide.py would leave overlay code relocating file blocks that the game's own
        loaders also relocate.
  DROP  an entry of those lists that writes an 8-byte pointer into a number (LP64_ONLY below).
  DROP  the automatic pointer-member rewrites (tools/x64rewrite.py: ptr32_members, deref_casts, out_arguments, ...):
        they exist to make 64-bit pointers 32-bit ones.
  KEEP  X64_REWRITES of build.py except the one that comments out the game's layout checks (the x86 sizes hold here,
        so the checks are this build's proof of the layouts).
  KEEP  enum_int (clang gives an enumeration with a value like 0xFFFFFFFF an unsigned type; MSVC's was an int).

Not Jet2's: the fixes for the single x86 instructions inside C++ functions, and the all-assembly functions of the
engine, which Jet2 replaces with SSE intrinsics (x64/MUSASHI) that need sse2neon. sse2neon is not on this machine,
so the NEON versions of jet2/port/engine are used, through patch_source.py's tables.
"""
import runpy

import config

# (file, text of Jet2's entry, why it is not for this target)
LP64_ONLY = [
    ('MUSASHI/DirectInputWrapper.hpp', 'BYTE pad_0x04[0x24]; int offset;',
     'moves `offset` 4 bytes on for an 8-byte vtable pointer; with a 4-byte one 0x24 is right'),
]

# The pattern of build.py's X64_REWRITES that must not run: it comments out `typedef char x[cond ? 1 : -1]`.
LAYOUT_CHECK_REWRITE = r'^[ \t]*typedef char \w+\[.*\? 1 : -1\];.*$'

# Jet2's overlays of the two assembly files of the matrix library are SSE code; jet2/port/engine has NEON versions.
DROPPED_OVERLAYS = ['MUSASHI/MatrixStack.cpp', 'MUSASHI/MatrixQuaternions.cpp']

# This build's own edits of the shadow tree: (file, text, replacement, occurrences, why)
PORT_EDITS = [
    ('JSRF/Files/WideFiles.cpp', 'InterlockedExchange(&s_lock, ', '_InterlockedExchange(&s_lock, ', 2,
     "the XDK's x86 InterlockedExchange takes a LONG * that is not volatile; the intrinsic does (Jet2's x64 XDK "
     'headers declare it so)'),
    # --- threads that spin. The Vita does not time-slice threads of equal priority on one core ---
    ('CRI/adx_mwin.c', '\t\tResumeThread(adxm_safe_thrdhn);\n', '', 1,
     "CRI's \"safe\" thread only counts in a loop to keep other threads off the Xbox's one core; Jet2 already makes "
     'the ADX lock a critical section, so the thread is created suspended and never resumed'),
    ('CRI/adx_mwin.c', '\t\tSuspendThread(adxm_safe_thrdhn);\n', '', 1, 'the other half: never resumed, nothing to suspend'),
    ('CRI/adx_mwin.c', '\t\ti++;\n\t} while (i < 200000000);\n\tif (i == 200000000)',
     '\t\ti++;\n\t\tSleep(1);   /* (Vita port) let the idle thread, which is lower, run */\n'
     '\t} while (i < 5000);\n\tif (i == 5000)', 1,
     'adxm_goto_mwidle_border spins until the lower-priority idle thread answers: with both on one core it never '
     'would. It now sleeps between tries and gives up after about five seconds'),
    ('CRI/wxci.c', '\tSint64 t0;\n\tSint64 t1;\n\tlevel = wxCrsForceUnlock();\n'
     '\tQueryPerformanceCounter((LARGE_INTEGER *)&t0);\n\tdo {\n\t\tlevel += wxCrsForceUnlock();\n'
     '\t\tQueryPerformanceCounter((LARGE_INTEGER *)&t1);\n\t} while (t1 - t0 <= wxci_ticksPerMs);\n',
     '\tlevel = wxCrsForceUnlock();\n\tSleep(1);   /* (Vita port) the read being waited for needs the core */\n'
     '\tlevel += wxCrsForceUnlock();\n', 1, "CRI's file layer busy-loops for a millisecond"),
    # --- the XDK's DXT compressor, which build.py takes from the x86 library and this build compiles ---
    ('XDK/XGraphics/s3_intrf.cpp', '_asm { \n        bsf eax, [dwMask]\n        mov dwMask, eax\n    }',
     'dwMask = __builtin_ctz(dwMask);   /* the x86 bit scan forward */', 1, 'x86 inline assembly'),
    ('XDK/XGraphics/s3_intrf.cpp', 'unsigned short(floor(', '(unsigned short)(floor(', 1,
     "a two-word type in a function-style cast is Microsoft's alone"),
]

# Edits of host files, made on a copy in the output folder: (file of host/, text, replacement, occurrences, why)

def patch_lists():
    """The changes that other parts of the port keep in their own modules (config.PATCH_LISTS): each module gives
    host_edits(), entries like HOST_EDITS', and may give GAME_EDITS, entries like PORT_EDITS', and GAME_REWRITES,
    (rewrite, {file: count}, why). They are applied after this file's, in the lists' order; every entry's text must be
    found exactly as often as it says (patch_source.replace), and every rewrite must give its file's count, so a change
    of Jet2's or of an earlier list that moves an anchor stops the build."""
    host, game, rewrites = [], [], []
    for path in config.PATCH_LISTS:
        module = runpy.run_path(str(path))
        host += module['host_edits']()
        game += module.get('GAME_EDITS', [])
        rewrites += module.get('GAME_REWRITES', [])
    return host, game, rewrites


HOST_EDITS = [
    ('log.cpp', 'static void Crash(int signal, siginfo_t * info, void * context) {',
     '#ifndef __vita__   // the Vita has no signals: a fault ends in a system core dump\n'
     'static void Crash(int signal, siginfo_t * info, void * context) {', 1, 'no POSIX signals'),
    ('log.cpp', "// A line, and the caller's frames: here the line alone",
     "#endif\n\n// A line, and the caller's frames: here the line alone", 1, 'no POSIX signals'),
    ('log.cpp', 'static FILE * OpenLog() {\n',
     'static FILE * OpenLog() {\n'
     '#ifdef __vita__\n'
     '\t// --log (jet2/port/host/platform_main.cpp): this file, and none of the rotation below\n'
     '\tif (const char * own = getenv("JET2_LOG")) return Started(fopen(own, "w"));\n'
     '#endif\n', 1, 'the Vita entry names the log file, which may be on the PC (host0:)'),
    # --- what the program says (host/platform_main.cpp): the console, and platform.log while Jet2's log is not open ---
    ('log.cpp', 'static void Print(const char * format, va_list args) {\n',
     '#ifdef __vita__\n'
     'void jet2_host_line(const char * line, FILE * file);   // jet2/port/host/platform_main.cpp\n'
     'void jet2_host_fatal(const char * format, va_list args);\n'
     '#endif\n'
     'static void Print(const char * format, va_list args) {\n', 1, "where the Vita's lines go"),
    ('log.cpp', '\tif (file) {\n\t\tfprintf(file, "%s\\n", line);\n\t\tfflush(file);\n\t}\n',
     '#ifdef __vita__\n'
     '\tjet2_host_line(line, file);   // the port writes it, off this thread\n'
     '#else\n'
     '\tif (file) {\n\t\tfprintf(file, "%s\\n", line);\n\t\tfflush(file);\n\t}\n'
     '#endif\n', 1, 'no write and flush a line on the calling thread'),
    ('log.cpp', '\tprintf("%s\\n", line);\n\tfflush(stdout);\n',
     '#ifndef __vita__   // newlib\'s stdout goes nowhere\n'
     '\tprintf("%s\\n", line);\n\tfflush(stdout);\n'
     '#endif\n', 1, 'no console there'),
    ('log.cpp', '\tPrint(format, args);\n\tva_end(args);\n\tExitProcess(1);\n',
     '\tPrint(format, args);\n\tva_end(args);\n'
     '#ifdef __vita__\n'
     '\tva_start(args, format);\n'
     '\tjet2_host_fatal(format, args);\n'
     '\tva_end(args);\n'
     '#endif\n'
     '\tExitProcess(1);\n', 1, "a fatal error's reason is in platform.log too"),
    # --- 32-bit: a size the game passes in one register was declared 64 bits wide ---
    ('xapi_names.cpp', 'void * __stdcall GlobalAlloc(unsigned flags, unsigned long long bytes)',
     'void * __stdcall GlobalAlloc(unsigned flags, size_t bytes)', 1, 'SIZE_T is 32 bits here'),
    ('xapi_names.cpp', 'void * __stdcall RtlAllocateHeap(void * heap, unsigned flags, unsigned long long bytes)',
     'void * __stdcall RtlAllocateHeap(void * heap, unsigned flags, size_t bytes)', 1, 'SIZE_T is 32 bits here'),
    # --- what the log says of the machine, and of a thread that stopped presenting ---
    ('log.cpp', '\tsnprintf(text + at, sizeof text - at, "%s, %ld threads; memory %.1f GB\\n", cpu, '
                'sysconf(_SC_NPROCESSORS_ONLN), memory / 1073741824.0);\n',
     '#ifdef __vita__\n'
     '\tSYSTEM_INFO processors;\n'
     '\tGetSystemInfo(&processors);\n'
     '\tMEMORYSTATUS ram;\n'
     '\tGlobalMemoryStatus(&ram);\n'
     '\tsnprintf(text + at, sizeof text - at, "%s, %lu cores; memory %u MB, %u MB free\\n", "Cortex-A9",\n'
     '\t         processors.dwNumberOfProcessors, (unsigned)(ram.dwTotalPhys >> 20), (unsigned)(ram.dwAvailPhys >> 20));\n'
     '#else\n'
     '\tsnprintf(text + at, sizeof text - at, "%s, %ld threads; memory %.1f GB\\n", cpu, '
     'sysconf(_SC_NPROCESSORS_ONLN), memory / 1073741824.0);\n'
     '#endif\n', 1, "newlib's sysconf knows neither"),
    ('log.cpp', 'void HostDumpThread(void *) { HostLog("  (a thread\'s frames are not read from outside on this system)"); }\n',
     '#ifdef __vita__\n'
     'void jet2_report_main_thread();   // jet2/port/host/platform_main.cpp\n'
     'void HostDumpThread(void *) { jet2_report_main_thread(); }\n'
     '#else\n'
     'void HostDumpThread(void *) { HostLog("  (a thread\'s frames are not read from outside on this system)"); }\n'
     '#endif\n', 1, "the watchdog's report"),
    # --- the window ---
    ('sdlwindow.cpp', '#else\n\tconst SDL_WindowFlags api = SDL_WINDOW_VULKAN;\n#endif\n',
     '#elif defined(__vita__)\n'
     '\tconst SDL_WindowFlags api = 0;   // no Vulkan here (SDL makes no window that asks for it): GXM draws by itself\n'
     '#else\n\tconst SDL_WindowFlags api = SDL_WINDOW_VULKAN;\n#endif\n', 1, 'a plain window: the renderer is GXM'),
    # --- start-up: ~2000 disc files were listed (40 s on a memory card) to place mods when there are none ---
    ('files.cpp', '#include <windows.h>\n',
     '#include <windows.h>\n'
     '#ifdef __vita__\n'
     '#include <jet2_platform.h>\n'
     '#endif\n', 1, 'has_mods'),
    ('files.cpp', '\t\tListFiles(DataFolder() + L"Media\\\\", L"media\\\\", disc);\n',
     '#ifdef __vita__\n'
     '\t\tif (jet2::has_mods(ModsFolder().c_str()))\n'
     '#endif\n'
     '\t\tListFiles(DataFolder() + L"Media\\\\", L"media\\\\", disc);\n', 1,
     'no mods, no listing of the disc: the graffiti folder, which Jet2 makes by itself, is not one'),
    # --- the cache is on the card whatever the save folder is (it was probed on the PC, 130 ms a file) ---
    ('files.cpp', '\t\tstd::wstring base = getenv("JSRF_SAVE") ? SaveFolder() + L"cache" : ExecutableFolder() + L"cache";\n',
     '#ifdef __vita__\n'
     '\t\tstd::wstring base = getenv("JSRF_CACHE") ? Widen(getenv("JSRF_CACHE")) : ExecutableFolder() + L"cache";\n'
     '#else\n'
     '\t\tstd::wstring base = getenv("JSRF_SAVE") ? SaveFolder() + L"cache" : ExecutableFolder() + L"cache";\n'
     '#endif\n', 1, "the cache folder is the port's (JSRF_CACHE)"),
    # --- threads Jet2 wraps or keeps private, for the placement table ---
    ('threads.cpp', '#include <windows.h>\n',
     '#include <windows.h>\n'
     '#ifdef __vita__\n'
     '#include <jet2_platform.h>\n'
     '#endif\n', 1, 'thread placement'),
    ('threads.cpp', '\tStart start = { routine, parameter, CreateEventA(nullptr, TRUE, FALSE, nullptr) };\n',
     '#ifdef __vita__\n'
     '\t// the thread starts in Trampoline: it is given the place of the routine it wraps\n'
     '\tjet2::set_next_thread_role(jet2::role_of_routine(reinterpret_cast<const void *>(routine)));\n'
     '\tjet2::set_next_thread_name(jet2::name_of_routine(reinterpret_cast<const void *>(routine)));\n'
     '#endif\n'
     '\tStart start = { routine, parameter, CreateEventA(nullptr, TRUE, FALSE, nullptr) };\n', 1, 'thread placement'),
    ('sound.cpp', '#include "host.h"\n',
     '#include "host.h"\n'
     '#ifdef __vita__\n'
     '#include <jet2_platform.h>\n'
     '#endif\n', 1, 'thread placement'),
    # --- placement of the threads whose routines are static: named when they are made ---
    ('device.cpp', '\t_beginthreadex(nullptr, 0, VBlankThread, nullptr, 0, nullptr);\n',
     '#ifdef __vita__\n'
     '\tjet2::set_next_thread_role(jet2::Role::VBlank);\n'
     '\tjet2::set_next_thread_name("vblank (VBlankThread)");\n'
     '#endif\n'
     '\t_beginthreadex(nullptr, 0, VBlankThread, nullptr, 0, nullptr);\n', 1, 'the place of the VBlank thread'),
    ('device.cpp', '\t\tif (GetTickCount() - s_lastPresent > 8000) {\n',
     '\t\tconst DWORD jet2_last = s_lastPresent;   // read before the clock: a frame may end in between, on another core\n'
     '\t\tif (GetTickCount() - jet2_last > 8000) {\n', 1, 'no report of a stall at a frame that ends just then'),
    ('device.cpp', '\t_beginthreadex(nullptr, 0, Watchdog, nullptr, 0, nullptr);\n',
     '#ifdef __vita__\n'
     '\tjet2::set_next_thread_role(jet2::Role::Watchdog);\n'
     '\tjet2::set_next_thread_name("watchdog (Watchdog)");\n'
     '#endif\n'
     '\t_beginthreadex(nullptr, 0, Watchdog, nullptr, 0, nullptr);\n', 1, "the watchdog runs where the platform's table puts it"),
    ('device.cpp', '\t\t\tHANDLE thread = (HANDLE)_beginthreadex(nullptr, 0, CompileThread, nullptr, 0, nullptr);\n',
     '#ifdef __vita__\n'
     '\t\t\tjet2::set_next_thread_role(jet2::Role::Worker);\n'
     '\t\t\tjet2::set_next_thread_name("shader compiler (CompileThread)");\n'
     '#endif\n'
     '\t\t\tHANDLE thread = (HANDLE)_beginthreadex(nullptr, 0, CompileThread, nullptr, 0, nullptr);\n', 1, "off the game thread's core"),
    ('sound.cpp', '\tHANDLE thread = (HANDLE)_beginthreadex(nullptr, 0, MixerThread, nullptr, 0, nullptr);\n',
     '#ifdef __vita__\n'
     '\tjet2::set_next_thread_role(jet2::Role::Mixer);\n'
     '\tjet2::set_next_thread_name("sound mixer (MixerThread)");\n'
     '#endif\n'
     '\tHANDLE thread = (HANDLE)_beginthreadex(nullptr, 0, MixerThread, nullptr, 0, nullptr);\n', 1, 'the place of the mixer'),
    ('sound.cpp', '\t\tCloseHandle((HANDLE)_beginthreadex(nullptr, 0, DeviceThread, nullptr, 0, nullptr));\n',
     '#ifdef __vita__\n'
     '\t\tjet2::set_next_thread_role(jet2::Role::Worker);\n'
     '\t\tjet2::set_next_thread_name("sound device (DeviceThread)");\n'
     '#endif\n'
     '\t\tCloseHandle((HANDLE)_beginthreadex(nullptr, 0, DeviceThread, nullptr, 0, nullptr));\n', 1, "off the game thread's core"),
    # SDL's message box on the Vita takes over the display through libgxm (SDL_vitamessagebox.c), which the renderer owns;
    # the reason is in platform.log and on the debug console already (jet2_host_fatal).
    ('sdlwindow.cpp', '\tif (!HostBackground()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Jet2", text, g_window);\n',
     '#ifdef __vita__\n'
     '\t(void)text;\n'
     '#else\n'
     '\tif (!HostBackground()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Jet2", text, g_window);\n'
     '#endif\n', 1, 'no SDL message box over libgxm'),
    ('device.cpp', 'static void Present() {\n',
     'static void Present() {\n'
     '#ifdef __vita__\n'
     '\tjet2_phase_present_begin();\n'
     '#endif\n', 1, 'frame phases'),
    # the GXM renderer's line of counters; it limits itself to one a second and does nothing for the null renderer
    ('device.cpp', '\tg_gpu->Present();\n',
     '\tg_gpu->Present();\n'
     '#ifdef __vita__\n'
     '\tjet2_phase_present_end();\n'
     '\tjet2_gxm_log_stats();\n'
     '#endif\n', 1, "the renderer's counters"),
    ('log.cpp', '\t\tHANDLE thread = CreateThread(nullptr, 0, ReportThread, info, 0, nullptr);\n',
     '#ifdef __vita__\n'
     '\t\tjet2::set_next_thread_name("crash report (log.cpp ReportThread)");\n'
     '#endif\n'
     '\t\tHANDLE thread = CreateThread(nullptr, 0, ReportThread, info, 0, nullptr);\n', 1, 'a name in the log'),
    ('log.cpp', '#include "host.h"\n',
     '#include "host.h"\n'
     '#ifdef __vita__\n'
     '#include <jet2_platform.h>\n'
     '#endif\n', 1, 'thread names'),
    # --- the renderer is chosen at run time (host/renderer.cpp) ---
    # --- the renderer ---
    ('device.cpp', '#include "gpu.h"\n',
     '#include "gpu.h"\n'
     '#include <unistd.h>\n'
     '#include <jet2_platform.h>\n'
     'extern "C" void jet2_gxm_log_stats(void);   // gxm/gpu_gxm.cpp\n'
     'void jet2_phase_present_begin(void);         // jet2/port/device/hooks.cpp\n'
     'void jet2_phase_present_end(void);\n'
     'gpu::Device * jet2_create_renderer(SDL_Window *, UINT, UINT);      // jet2/port/host/renderer.cpp\n'
     'extern "C" void jet2_wait_vblank(void);                           // jet2/port/gxm/display.h\n',
     1, "the port's renderer factory and vertical-blank wait"),
    ('device.cpp', '\n#else\n\tg_gpu = gpu::CreateVulkan(g_window, OutputWidth(), OutputHeight());\n',
     '\n#else\n\tg_gpu = jet2_create_renderer(g_window, OutputWidth(), OutputHeight());\n', 1,
     "the Vita's renderer stands where the Vulkan one is made"),
    # --- threads that spin ---
    ('device.cpp', 'static void WaitUntil(double time) {\n',
     'static void WaitUntil(double time) {\n'
     '#ifdef __vita__\n'
     '\t// no spinning for the last milliseconds: it would hold a core from a thread of the same priority\n'
     '\tfor (double left = time - Seconds(); left > 0; left = time - Seconds()) usleep((useconds_t)(left * 1e6) + 1);\n'
     '\treturn;\n'
     '#endif\n', 1, 'Jet2 ends every timed wait with a spin'),
    ('device.cpp', '\t\tdouble next = (floor(Seconds() * REFRESH) + 1) / REFRESH;\n\t\tWaitUntil(next);\n',
     '#ifdef __vita__\n'
     '\t\tjet2_wait_vblank();\n'
     '#else\n'
     '\t\tdouble next = (floor(Seconds() * REFRESH) + 1) / REFRESH;\n\t\tWaitUntil(next);\n'
     '#endif\n', 1, "the VBlank thread waits for the display's own blank"),
    ('device.cpp', '\tif (!s_fast) WaitUntil((floor(Seconds() * REFRESH) + 1) / REFRESH);\n',
     '#ifdef __vita__\n'
     '\tif (!s_fast) jet2_wait_vblank();\n'
     '#else\n'
     '\tif (!s_fast) WaitUntil((floor(Seconds() * REFRESH) + 1) / REFRESH);\n'
     '#endif\n', 1, "D3DDevice_BlockUntilVerticalBlank (CRI's vsync threads) waits for the display's own blank"),
    ('sound.cpp', '\twhile (s_waiting) SwitchToThread();\n',
     '#ifdef __vita__\n'
     '\twhile (s_waiting) Sleep(1);   // SwitchToThread does not give way to a lower-priority thread here\n'
     '#else\n'
     '\twhile (s_waiting) SwitchToThread();\n'
     '#endif\n', 1, 'the mixer yields to the threads that want its lock'),
    ('crt.cpp',
     'static void Lock(volatile long * lock) { while (__sync_lock_test_and_set(lock, 1)) {} }\n'
     'static void Unlock(volatile long * lock) { __sync_lock_release(lock); }\n',
     '#ifdef __vita__\n'
     '// a waiter that only spins keeps its core from a holder of lower priority for ever: this one sleeps between\n'
     '// tries (jet2/port/platform/src/word_lock.h)\n'
     'extern "C" void jet2_word_lock(volatile long * lock);\n'
     'extern "C" void jet2_word_unlock(volatile long * lock);\n'
     'static void Lock(volatile long * lock) { jet2_word_lock(lock); }\n'
     'static void Unlock(volatile long * lock) { jet2_word_unlock(lock); }\n'
     '#else\n'
     'static void Lock(volatile long * lock) { while (__sync_lock_test_and_set(lock, 1)) {} }\n'
     'static void Unlock(volatile long * lock) { __sync_lock_release(lock); }\n'
     '#endif\n', 1,
     "the lock of the game heap's table of blocks, taken by every malloc and free: the run of 2026-12-23 stopped "
     'with the log writer holding it and the device and render threads, both higher, spinning on its two cores'),
    # --- settings and memory ---
    ('window.cpp', '\tFILE * file = fopen(IniPath(), "r");\n',
     '#ifdef __vita__\n'
     '\tg_options.logic = 60;   // the game\'s own rate; Jet2\'s default of 240 is for a PC\n'
     '\tg_options.freeLook = false;   // the camera is the disc\'s until the settings menu turns Freelook on\n'
     '\tg_options.customMusic = 0;\n'
     '\tg_options.msaa = 1;   // no anti-aliasing until the settings menu turns it on\n'
     '\tg_options.vsync = true;   // the screen always waits for its blank (gxm/present_vita.cpp)\n'
     '#endif\n'
     '\tFILE * file = fopen(IniPath(), "r");\n', 1, "the disc's tick rate, camera and songs"),
    ('window.cpp', 'extern "C" int HostDiscFileExists(const char * name);   // host/files.cpp\n',
     'extern "C" int HostDiscFileExists(const char * name);   // host/files.cpp\n'
     'extern "C" int jet2_player_language(void);   // jet2/port/host/player_language.cpp\n', 1, 'for the next'),
    ('window.cpp', '\t\tlanguage = g_options.language < 0 ? 1 : g_options.language;\n',
     '#ifdef __vita__   // none chosen: a European disc is played in the language of the Vita\'s settings\n'
     '\t\tlanguage = 1;   // the look for the file asks for the language itself (host/files.cpp, ItalianFile)\n'
     '\t\tif (g_options.language < 0 && HostDiscFileExists("D:\\\\Media\\\\Mark\\\\List_ita.bin")) '
     'g_options.language = jet2_player_language();\n'
     '#endif\n'
     '\t\tlanguage = g_options.language < 0 ? 1 : g_options.language;\n', 1, "a PAL disc in the player's language"),
    ('crt.cpp', 'constexpr unsigned PLACES = 1u << 20;',
     '#ifdef __vita__\n'
     'constexpr unsigned PLACES = 1u << 16;   // 256 KB of table instead of 4 MB; further blocks are not checked\n'
     '#else\n'
     'constexpr unsigned PLACES = 1u << 20;\n'
     '#endif\n'
     '//', 1, "the table of the game heap's blocks for overrun checks is 4 MB of BSS"),
    # --- Present ---
    ('device.cpp',
     '\tTarget * front = ColourTarget(s_frontSurface);\n'
     '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
     'g_gpu->Copy(front->texture, back->texture);\n'
     '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
     'back->hostHeight);\n',
     '#ifndef __vita__   // Present: the front surface is reachable only through D3DDevice_GetBackBuffer(-1), whose\n'
     '                   // callers (MGameGL.cpp) release it and read its size, never its pixels\n'
     '\tTarget * front = ColourTarget(s_frontSurface);\n'
     '\tif (front->hostWidth == back->hostWidth && front->hostHeight == back->hostHeight) '
     'g_gpu->Copy(front->texture, back->texture);\n'
     '\telse ScaledCopy(front->texture, front->hostWidth, front->hostHeight, back->texture, back->hostWidth, '
     'back->hostHeight);\n'
     '#endif\n', 1, 'the front buffer gets no copy: nothing reads its pixels'),
    # --- the frame statistics ---
    ('device.cpp', 'indices; %zu MB kept",', 'indices; %u MB kept",', 1, "the Vita's printf knows no %zu"),
    ('device.cpp', 'GeometryKept() >> 20);', '(unsigned)(GeometryKept() >> 20));', 1, 'the argument of that %u'),
]

BUILD_HOST_EDITS = list(HOST_EDITS)   # this file's own, for a list's check of its anchors against the others
_host, _game, GAME_REWRITES = patch_lists()
HOST_EDITS += _host
PORT_EDITS += _game
