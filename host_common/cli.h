#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "lockstep/poke.h"

namespace host {

// The rhi backend that draws the game (--renderer).
enum class Renderer {
    SdlGpu,   // SDL GPU on Direct3D 12 (spec M3a-D3), the default
    Gles2,    // OpenGL ES 2.0 through SDL3: the PS Vita's renderer, run on the PC (spec M13 §3)
    Null,     // no window and no GPU: frames are taken and dropped (headless runs, a machine with no display)
};

struct Options {
    std::filesystem::path xbe, data, userdata, log_file, symbols;
    bool check_layout = false;
    bool hidden_window = false;     // --hidden-window: create the window hidden (tests, spec M3a §4.5)
    uint32_t run_for_seconds = 0;   // --run-for <s>: end the process s seconds after the game starts, counted from the entry thread (spec M3a §5.2); 0 = off
    std::vector<uint64_t> probe_frames;   // --probe-frames <n>[,<n>...]: frames whose image is checked (spec M3b §4.7)
    std::string probe_dir;                // --probe-dir <folder>: an existing folder for frame_<n>.bmp; "" = none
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
    Renderer renderer = Renderer::SdlGpu; // --renderer <sdlgpu|gles2|null>
    bool gpu_vertices = false;           // --gpu-vertices: experimental GLES2 NV2A execution
    bool stock_clocks = false;           // --stock-clocks: keep the Vita's clocks; else 444/222/222/166 MHz (M16-D10)
    std::filesystem::path rhi_census;     // --rhi-census <file>: separate null-renderer observer run
    std::string shader_identity_dir;      // --shader-identities <folder>: GLES2 program identities for tools/shaderseed
    std::string recompiled;               // --recompiled all|<f_XXXXXXXX>[,...]: run these translations (spec M13-D11)
    // Developer options for the draw-tick hook (spec M16-D12), deterministic mode:
    uint32_t skip_draw_every = 0;           // --skip-draw-every <n>: skip the draw and Present of every n-th tick
    std::filesystem::path tick_hash_log;    // --tick-hash-log <file>: one hash line per mode-0 tick, before its draw
    std::optional<uint32_t> tick_dump;      // --tick-dump <tick>: that tick's hashed regions into --dump-dir
    // Logic catch-up (spec M16-D12, normal mode only): the most game ticks per shown frame, 1 (off) to 4. --catch-up sets
    // it; without the option the platform's default applies (1 on a desktop host, 3 on the PS Vita), and a
    // deterministic run is always 1. Both hosts take the option and the hook runs in normal mode.
    uint32_t catch_up_ticks = 1;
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

// M15-D2: Vita defaults, the optional implicit config, then --options files and explicit arguments, in that order.
// Built on the desktop too so tests exercise the exact entry's defaults and precedence. Logic catch-up defaults to 3
// ticks per shown frame here (spec M16-D12), resolved after parsing: 1 when --deterministic, and the value of
// --catch-up when one was given in jsrf.cfg or on the command line.
std::optional<Options> parse_vita_cli(int argc, char** argv, const std::filesystem::path& config, std::string& err);

// Directory containing the running executable.
std::filesystem::path exe_dir();

}  // namespace host
