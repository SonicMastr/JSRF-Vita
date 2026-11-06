#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lockstep/poke.h"
#include "measure_windows.h"
#include "thread_layout.h"

// M17-D22: --renderer gxm exists only where libgxm does. The PS Vita build defines JSRF_RHI_GXM_AVAILABLE for
// host_common (host_common/CMakeLists.txt); on a desktop build the option is a bad command line. Written as a macro,
// not a variable, so a test-only translation unit can define JSRF_RHI_GXM_AVAILABLE first and reach the Vita's path.
#ifdef JSRF_RHI_GXM_AVAILABLE
#define JSRF_CLI_GXM_AVAILABLE true
#else
#define JSRF_CLI_GXM_AVAILABLE false
#endif

namespace host {

// The rhi backend that draws the game (--renderer).
enum class Renderer {
    SdlGpu,   // SDL GPU on Direct3D 12 (spec M3a-D3), the default
    Gles2,    // OpenGL ES 2.0 through SDL3: the PS Vita's renderer, run on the PC (spec M13 §3)
    Null,     // no window and no GPU: frames are taken and dropped (headless runs, a machine with no display)
    Gxm,      // libgxm directly: the PS Vita's native renderer (spec M17); accepted only where JSRF_RHI_GXM_AVAILABLE
};

// The defaults of --gxm-bank and --gxm-miss-file (spec M17-D22); rhi::GpuOptions holds the same strings.
inline constexpr const char* kDefaultGxmBankPath = "ux0:data/jsrf/gxm-bank.bin";
inline constexpr const char* kDefaultGxmMissPath = "ux0:data/jsrf/gxm-misses.txt";

// --render-stall <frame>:<milliseconds> (developer option): the render thread keeps executed frame <frame> for that long
// before taking the next one, as writing a probe image to the Vita's memory card does for about 9 s. The game goes on
// recording, the queue drops and absorbs frames, and the arena counters show what that costs.
struct RenderStall {
    uint64_t frame = 0;
    uint32_t milliseconds = 0;
};

// --d3d-recorder's three modes (xd3d8::RecorderMode, spec M18-D4.5).
enum class D3dRecorder { Inline, Deferred, Thread };
// --d3d-front (spec M26): where the Direct3D front runs.
enum class D3dFront { Inline, Deferred, Thread };
// --d3d-copy's two copies (xd3d8::CaptureCopy, spec M18-D4.2).
enum class D3dCopy { Prefetch, Plain };

// Spec M19-D1: where the draw phase runs.
enum class DrawThread : uint8_t { Off, Serial, Overlap };
// --cpu3's three choices (spec M18-D5, the CPU3 amendment).
enum class Cpu3 : uint8_t { Off, Auto, On };

struct Options {
    std::filesystem::path xbe, data, userdata, log_file, symbols;
    bool check_layout = false;
    bool hidden_window = false;     // --hidden-window: create the window hidden (tests, spec M3a §4.5)
    uint32_t run_for_seconds = 0;   // --run-for <s>: end the process s seconds after the game starts, counted from the entry thread (spec M3a §5.2); 0 = off
    std::vector<uint64_t> probe_frames;   // --probe-frames <n>[,<n>...]: frames whose image is checked (spec M3b §4.7)
    std::string probe_dir;                // --probe-dir <folder>: an existing folder for frame_<n>.bmp; "" = none
    std::optional<RenderStall> render_stall;   // --render-stall <frame>:<milliseconds>
    // --keep-every-frame (both hosts, needs --deterministic): the frame queue drops no frame, and the game thread waits
    // for the render thread's storage instead (rhi::FrameQueue::keep_every_frame). For probe comparisons of two runs
    // (spec M17-D16): a dropped frame's target passes move into the next frame or are discarded, so colour a later
    // frame reads from a target can differ between runs for that reason alone.
    bool keep_every_frame = false;
    // --recording-budget <0-8> (jsrf-native, developer option): how many frame recordings the queue allocates fresh
    // before it waits for the render thread's storage (rhi::FrameQueue's fresh_recordings). Unset: 3 on the PS Vita
    // (M15 memory note), 0 (never wait) on a desktop. A desktop run with 3 reproduces the Vita's queue.
    std::optional<uint32_t> recording_budget;
    // --recording-arena <MiB, 0-64> (jsrf-native, developer option): the fixed arena every frame recording is given
    // when it is first acquired, so that the recordings never allocate again as they circulate and absorbing a dropped
    // frame never regrows one (rhi::FrameReservation). 0: recordings grow as they need. Unset: the host's default,
    // which is on for the PS Vita and off for a desktop.
    std::optional<uint32_t> recording_arena_mib;
    std::filesystem::path input_script;   // --input-script <file>: controllers from a script (spec M4a §4.2); "" = live
    std::filesystem::path record;         // --record <file>: write what the game reads as a script; "" = none
    bool deterministic = false;   // --deterministic: virtual clock, run token, CRI glue (spec M4b-D3)
    bool unpaced = false;         // --unpaced: virtual time as fast as the host can run it (needs --deterministic)
    std::filesystem::path hash_log;       // --hash-log <file>: one hash line per presented frame (spec M4b §4.3)
    std::filesystem::path hash_compare;   // --hash-compare <file>: stop with exit code 3 at the first difference
    std::vector<lockstep::Poke> pokes;    // --poke <addr>=<dword>@<frame> (developer option, M4b-D11)
    std::optional<uint64_t> dump_frame;   // --dump-frame <n> (developer option, M4b-D11)
    std::filesystem::path dump_dir;       // --dump-dir <folder>, an existing folder outside the repository
    bool mute = false;                    // --mute: no audio device; the mixer still runs for --audio-dump (spec M6-D7)
    std::filesystem::path audio_dump;     // --audio-dump <file.wav>: everything mixed, outside the repository (M6)
    std::string replacements;             // --replacements <file|none>: which game replacements are on (M7-D6); "" = default
    std::vector<std::string> ab;          // --ab <name>[,<name>...]: A/B these replacements (spec M7 criterion 3)
    uint32_t ab_every = 64;               // --ab-every <n>: compare every nth call of each (n from 1)
    bool stack_scrub = false;             // --stack-scrub: zero the guest stack below every row's call (spec M11-D8)
    Renderer renderer = Renderer::SdlGpu; // --renderer <sdlgpu|gles2|null|gxm>
    bool gpu_vertices = false;           // --gpu-vertices: experimental GLES2 NV2A execution
    bool stock_clocks = false;           // --stock-clocks: keep the Vita's clocks; else 444/222/222/166 MHz (M16-D10)
    std::filesystem::path rhi_census;     // --rhi-census <file>: separate null-renderer observer run
    // --rhi-census-windows <first>-<last>[,...]: inclusive frame ranges the census reports on their own (M17 S9)
    std::vector<std::pair<uint64_t, uint64_t>> rhi_census_windows;
    std::string shader_identity_dir;      // --shader-identities <folder>: GLES2 program identities for tools/shaderseed
    // The gxm renderer's options (spec M17-D22). All but gxm_identity_dir and gxm_headroom_bytes need --renderer gxm, and
    // host::apply_gxm_options (gxm_options.h) copies them into rhi::GpuOptions.
    bool gxm_strict_bank = false;         // --gxm-strict-bank: any bank miss, patch failure or refused bank fails the run
    bool gxm_gles2_compat = false;        // --gxm-gles2-compat: developer comparison mode (M17-D1)
    std::string gxm_bank_path = kDefaultGxmBankPath;   // --gxm-bank <path>: a device path, kept as given
    std::string gxm_miss_path = kDefaultGxmMissPath;   // --gxm-miss-file <path>: a device path, kept as given
    bool gxm_quantize_lod_bias = false;   // --gxm-quantize-lod-bias=on|off, --gxm-half-chains=on|off,
    bool gxm_half_chains = false;         // --gxm-drop-depth-store=on|off and --gxm-alpha-one-targets=on|off: the
                                          // M17-D12 levers 1-4, off until kept
    bool gxm_drop_depth_store = false;
    bool gxm_alpha_one_targets = false;
    uint32_t gxm_display_queue = 3;       // --gxm-display-queue <3|4>: display images queued ahead (M17-D13's trial)
    // --gxm-scope-windows <first>-<last>[,...]: frame windows whose render-thread time scopes the gxm renderer reports
    // at exit (M17-D17's "Reported"); the same range syntax as --rhi-census-windows.
    std::vector<std::pair<uint64_t, uint64_t>> gxm_scope_windows;
    // --gxm-gpu-live <0-3>: Razor GPU live metrics group (gxm/m17/gpu_live.h) reported over the --gxm-scope-windows
    // windows; a Razor GPU-timing build with LIVE = 1 in host0:hud_settings.ini. -1: off.
    int gxm_gpu_live = -1;
    // --gxm-resident-mirror=on|off (spec M18-D4.13): resident vertex runs drawn from copies in a CDRAM pool. On.
    bool gxm_resident_mirror = true;
    // --gxm-validate=on|off (spec M22-D1): the gxm renderer runs rhi::validate on every frame before it draws it. Off: the
    // recorder produces frames that pass it (the null renderer and the tests check that), and it cost the render thread 1.1 ms a frame.
    bool gxm_validate = false;
    // --gxm-native-vertex-math=on|off (spec M27-D2): bounded-qualified NV2A draws use the native-arithmetic program.
    // On by default since 2026-11-06 (the user's ruling on the device result, spec M27-D2).
    bool gxm_native_vertex_math = true;
    // --gxm-headroom-bytes <n>: the Vita native host holds an ordinary cached block of n bytes after its guest block,
    // whatever renderer draws (M17-D3). The only --gxm-* option that does not need --renderer gxm.
    uint64_t gxm_headroom_bytes = 0;
    // --cache-opaque-scan=on|off: cache the opaque-alpha vertex scan by vertex-buffer identity (M17-D12 lever 5).
    // Needs --renderer gles2 or gxm, the two renderers that run the certificate (M17-D20).
    bool cache_opaque_scan = false;
    // --gxm-identities <folder>: an existing folder for the bank collector's program identities, with --renderer null
    // only. They are derived from the game, so the folder stays outside the repository (AGENTS rule 3).
    std::filesystem::path gxm_identity_dir;
    // FrameList record and replay (M17-D18, D22), both hosts. --record-frames <first>-<last> with --record-dir <folder>
    // writes one file per executed frame in the range (host_common/frame_record.h), in a deterministic run on any
    // renderer; --replay-dir <folder> (jsrf-native only) replays a folder of them under --renderer and needs no XBE. The
    // files hold game data, so both folders must exist and lie outside the repository (AGENTS rule 3).
    std::optional<std::pair<uint64_t, uint64_t>> record_frames;
    std::filesystem::path record_dir;
    std::filesystem::path replay_dir;
    // The draw-by-draw investigation of a probe difference (spec M17-D16), jsrf-native with --replay-dir only:
    // --replay-draws <n>[,<n>...] replays the folder's one recording again through each of its n-th draws, each time
    // from its start state, probed as frame * 100000 + n; --replay-describe logs one line per draw of each recorded
    // frame (host_native/frame_replay.h).
    std::vector<uint32_t> replay_draws;   // ascending, without repeats
    bool replay_describe = false;
    std::string recompiled;               // --recompiled all|<f_XXXXXXXX>[,...]: run these translations (spec M13-D11)
    // Developer options for the draw-tick hook (spec M16-D12), deterministic mode:
    uint32_t skip_draw_every = 0;           // --skip-draw-every <n>: skip the draw and Present of every n-th tick
    std::filesystem::path tick_hash_log;    // --tick-hash-log <file>: one hash line per mode-0 tick, before its draw
    std::optional<uint32_t> tick_dump;      // --tick-dump <tick>: that tick's hashed regions into --dump-dir
    // Logic catch-up (spec M16-D12, normal mode only): the most game ticks per shown frame, 1 (off) to 4. --catch-up sets
    // it; without the option the platform's default applies (1 on a desktop host, 3 on the PS Vita), and a
    // deterministic run is always 1. Both hosts take the option and the hook runs in normal mode.
    uint32_t catch_up_ticks = 1;
    // M18's instruments (spec M18-D1, D10).
    // --thread-census <windows>: per window, each thread's run time and CPU, each CPU's idle time and the hand-off
    // waits (host_common/thread_census.h). PS Vita only: a PC build refuses it (exit code 2).
    std::vector<MeasureWindow> thread_census_windows;
    // --game-phase-timers: the update, draw and swap phases of each tick, and each CPU's idle time inside the draw
    // phase, every 30 frames (host_common/pacing/phase_timers.h). Normal mode only: it installs the draw-tick hook.
    bool game_phase_timers = false;
    // --d3d-discard: xd3d8 records no draw and no texture, nothing the game sees changes (xd3d8::set_discard_recording).
    // For measurement only: refused with --deterministic, --probe-frames and --record-frames.
    bool d3d_discard = false;
    // --d3d-change-census <first>-<last> (spec M24-D0, a diagnostic, both hosts): count which groups of each draw's inputs
    // change, and the front's packets, over presented frames first..last, and log the table after the last.
    bool d3d_change_census = false;
    uint64_t d3d_change_census_first = 0;
    uint64_t d3d_change_census_last = 0;
    // --scene-windows <windows>: the scene signature per window (host_common/scene_signature.h); any mode, both hosts.
    std::vector<MeasureWindow> scene_windows;
    // --d3d-recorder inline|deferred|thread (spec M18-D4.5): how xd3d8's recorder runs its back. `deferred`
    // (deterministic runs only) runs frame N's packets during Swap N+1, the identity check of the packets'
    // immutability; `thread` runs them on the recorder thread while the game goes on (on the Vita only with
    // --thread-layout m18). The parser makes `thread` the PS Vita's default with a GPU-vertex renderer under m18 (spec
    // M18-D10, plan Task T4.6).
    D3dRecorder d3d_recorder = D3dRecorder::Inline;
    // --d3d-ring <KiB>: the packet ring's size, a power of two from 64 to 16384; 0 when not given (the platform's
    // default: 512 on the PS Vita, plan Task T4.6's sweep; 16384 elsewhere).
    uint32_t d3d_ring_kib = 0;
    // --d3d-copy prefetch|plain (spec M18-D4.2): how the front copies a packet's views into the ring in `deferred` and
    // `thread` mode: 64 bytes a step with a prefetch 256 bytes ahead of the source (NEON on the PS Vita), or the C
    // library's memcpy, the default since the devkit measured the NEON copy 6% slower in heavy (spec M18-D4.10). The
    // same bytes either way; desktops copy with memcpy for both.
    D3dCopy d3d_copy = D3dCopy::Plain;
    // --thread-layout default|m18 (spec M18-D5, PS Vita only): where the threads run. `default` keeps every thread where
    // it was before M18; `m18` pins the game, render and timer/DPC threads and puts the rest in the common queue. The
    // parser makes `m18` the PS Vita's default (spec M18-D10, plan Task T3.8); a desktop keeps `default`.
    ThreadLayout thread_layout = ThreadLayout::Default;
    // --game-cpu 0|1 (PS Vita, with --thread-layout m18): the game thread's CPU; the render thread takes the other.
    // The parser makes 1 the PS Vita's default (plan Task T3.8).
    int game_cpu = 0;
    // --recorder-cpu any|0|1|2|3 (PS Vita, with the recorder thread): the one CPU the recorder thread runs on, at its own
    // priority; -1 (`any`, the default) for every application CPU. CPU3 is usable only where the kernel lets an
    // application use it, which set_up_measurements checks before the thread starts.
    int recorder_cpu = -1;
    // --cpu3 auto|on|off (PS Vita, with --thread-layout m18; spec M18-D5, the CPU3 amendment): the timer/DPC thread and
    // the recorder on CPU3, the system's core, which the kernel lets an application use only when a plugin (CapUnlocker)
    // lifts its affinity check. `auto`, the parser's PS Vita default under m18, uses CPU3 when the kernel allows it; `on`
    // requires it; `off` keeps the three-core layout. resolve_cpu3 turns the choice into cpu3_in_use before boot.
    Cpu3 cpu3 = Cpu3::Off;
    bool cpu3_in_use = false;
    // --draw-thread off|serial|overlap (spec M19, the pipelined draw), jsrf-native only (jsrf.exe refuses it,
    // host/main.cpp). Each draw job is the frame turn's tail after the update (0x00013B24). serial runs it on a worker
    // that impersonates the game thread while the game thread waits, so every output is off's; overlap runs it on a
    // draw thread of its own while the game thread goes on to the next update (normal mode only).
    DrawThread draw_thread = DrawThread::Off;
    // --split-updates on|off (spec M25-D3, jsrf-native only; jsrf.exe refuses it, host/main.cpp; on needs --deterministic
    // since ruling R10: concurrently the class's tasks race on a shared object): a run of update tasks
    // of a split class (host_native/runtime/split_updates.h) runs its second half on a worker beside the game thread,
    // merged so guest memory is the serial run's. In deterministic mode both halves run on the game thread, in order.
    bool split_updates = false;
    // --d3d-front inline|deferred|thread (spec M26, jsrf-native only; jsrf.exe refuses it, host/main.cpp): the game
    // thread logs each D3D call and the front runs the log, on the game thread at each drain (deferred, deterministic
    // runs only: the identity test) or on a front thread of its own (thread; with --deterministic too, the race test:
    // its frames must be inline's).
    D3dFront d3d_front = D3dFront::Inline;
    // --overlap-page-census <file> [--overlap-page-census-frames <first>-<last>] (spec M19-D6, jsrf-native only, needs
    // --draw-thread serial or overlap and a build with JSRF_RECOMP_TRACK_LOADS): the guest pages the draw and the update
    // beside it share, written to <file> (game data: keep it outside the repository). Frames 1171-1441 by default.
    std::filesystem::path overlap_page_census;
    uint32_t overlap_census_first = 1171, overlap_census_last = 1441;
    // --overlap-skip-draw on|off (spec M19-D5, jsrf-native, with --draw-thread overlap and --catch-up above 1): a tick
    // that catch-up would leave unpresented and whose predecessor's draw is still running is not drawn at all: no join,
    // no post, the game thread goes on to the next update.
    bool overlap_skip_draw = false;
    // --overlap-tick-budget <ms> (spec M19-D11, with --overlap-skip-draw on): the frame budget the policy holds a tick beside a job to
    // (a tick joins and posts instead when the job or the tick would run past it). Default: two tick periods, 33.3 ms. 0: no budget, every
    // tick the catch-up asks to skip runs beside the job, however long the job is (a draw of 70 ms with 33.3 refuses every one).
    int overlap_tick_budget_ms = -1;
    // --overlap-copies on|off (spec M19-D8, jsrf-native, with --draw-thread overlap): the post copies the objects and the poses the draw
    // reads (object_snapshot.h, pose_snapshot.h). off (the default) is the gate-only overlap, the measurement's control.
    bool overlap_copies = false;   // off until the user decides: on costs about 1.2 fps in the heavy flyover (spec M19-D8, s37-s39)
    // --d3d-resident on|off (spec M18-D4.11): draws name a quiet stream-0 vertex buffer where it lies in the guest arena
    // instead of copying it. Only with a renderer that reads resident runs (gxm, null); the parser makes it on by
    // default with gxm on the PS Vita.
    bool d3d_resident = false;
    // --frame-digest-log <file>: one digest line per finished frame (host_common/frame_digest.h, spec M18-D10), the
    // identity check of the Direct3D recorder. Deterministic runs only, both hosts; the file's folder must exist.
    std::filesystem::path frame_digest_log;
    // The options given that only the hybrid host has, because they patch or run the original x86 code (spec M14-D9),
    // or only its boot wires them (the draw-tick developer options, spec M16-D12): --check-layout, --ab, --ab-every,
    // --stack-scrub, --recompiled, --skip-draw-every, --tick-hash-log and --tick-dump, each once, in the order first
    // given. Both hosts parse and check every option the same way; jsrf-native refuses a command line naming any.
    std::vector<std::string> hybrid_only_options;
};

extern const char* const kUsage;

// M15-D2: one option per line, with a literal value after its first space or tab. Missing files are optional;
// unreadable files and nested --options fail with err. Appends to args only after reading the complete file.
bool read_option_file(const std::filesystem::path& path, std::vector<std::string>& args, std::string& err);

// Parses jsrf.exe's command line (spec §12.2 item 8). On error returns nullopt and sets err.
std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err);

// parse_cli with the availability of --renderer gxm given instead of taken from the build (parse_cli passes
// JSRF_CLI_GXM_AVAILABLE). Tests use it to check the Vita's acceptance path and the PC's refusal on one machine. libgxm
// exists only on the PS Vita, so the flag also stands for "a PS Vita build" for the options that are the Vita's alone
// (--thread-census, spec M18-D10).
std::optional<Options> parse_cli_with_gxm(int argc, char** argv, const std::filesystem::path& exe_dir,
                                          bool gxm_available, std::string& err);

// M15-D2: Vita defaults, the optional implicit config, then --options files and explicit arguments, in that order.
// Built on the desktop too so tests exercise the exact entry's defaults and precedence. Logic catch-up defaults to 3
// ticks per shown frame here (spec M16-D12), resolved after parsing: 1 when --deterministic, and the value of
// --catch-up when one was given in jsrf.cfg or on the command line.
std::optional<Options> parse_vita_cli(int argc, char** argv, const std::filesystem::path& config, std::string& err);

// Spec M18-D5, the CPU3 amendment: sets o.cpu3_in_use from o.cpu3 and whether the kernel lets this application run a
// thread on CPU3 (`kernel_allows_cpu3`, xplat_cpu_usable(3) on the device). False, with err, for `--cpu3 on` when it
// does not.
bool resolve_cpu3(Options& o, bool kernel_allows_cpu3, std::string& err);

// M17-D3: the --gxm-headroom-bytes block as a size_t. False when `bytes` is larger than `largest_size`, the biggest block
// this build can allocate (SIZE_MAX; 32 bits on the PS Vita, where the option's 64-bit number would otherwise be cut,
// holding less than the log claims or none at all). The parameter is the build's limit so a test can stand in for it.
bool headroom_block_size(uint64_t bytes, uint64_t largest_size, size_t& size);

// Directory containing the running executable.
std::filesystem::path exe_dir();

}  // namespace host
