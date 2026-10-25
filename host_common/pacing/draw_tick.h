#pragma once
// The draw-tick hook (spec M16-D12): a game patch (M4b-D6, symbols/game_patches.csv row draw_tick) at 0x0015FA20,
// the game's only RDTSC. That function is `RDTSC; RET` (0F 31 C3, then the padding EB 0B ... up to 0x0015FA30), and
// its only caller is 0x00013B33 in the main-loop turn 0x00013A80: the first instruction of pacing mode 0's draw path,
// right after the update 0x000123E0 returned (Ghidra; symbols/calls.csv has no other call or reference to it). The
// caller discards the result (M4b survey §9.3: the next call, 0x000694A0 at 0x00013B3F, returns in ST0 and _ftol
// overwrites EDX:EAX). So the hook runs once per mode-0 tick, after the logic and before anything is drawn, and is
// never reached in pacing modes 1 and 2.
//
// It serves two things (spec M16-D12). The production one, in normal mode only, is logic catch-up (--catch-up <n>, the
// user's ruling of 2026-10-17): host_common/pacing/catch_up.h decides per tick whether to leave it unpresented, by
// setting game+0x74 as below, and the hook never waits for a field then, since the point is to run the next update at
// once. The developer options that measure what the draw contributes to the game's state serve deterministic runs only:
//   - --tick-hash-log / --tick-dump: hand the tick to an observer (the frame hook's region hashes and dump, keyed by
//     the game tick game+0x87E0) before anything is drawn;
//   - --skip-draw-every <n>: leave every tick with tick % n == n - 1 unpresented by setting game+0x74, the game's own
//     "no scene draw, no Present this tick" flag. 0x00013A80 clears it before every update (0x00013B1C) and the update
//     sets it during event transitions (0x0004D880, 0x00051FC0); with it set the draw 0x00013930 skips the scene draw
//     0x000131F0 (its test at 0x00013A24) and 0x00013A80 skips Present (0x00013F1C). The hook only ever sets it, never
//     clears the game's own, and waits for the next field in place of the Present that would have waited
//     (libs/xd3d8/src/present.cpp, PresentationInterval ONE), so the virtual clock moves as in a run that presents.
// Runs without catch-up and these options do not install the hook, so they stay byte-identical. Catch-up and
// deterministic mode never meet: the command line refuses the pair and draw_tick_config() ignores it.
#include <xkrnl/callconv.h>

#include <cstdint>
#include <functional>
#include <vector>

#include "cli.h"
#include "lockstep/cri_glue.h"
#include "pacing/catch_up.h"

namespace host::pacing {

constexpr uint32_t kGameObjectPointer = 0x0022FCE0;   // the main loop's game object (0x00013F80)
constexpr uint32_t kSkipPresentOffset = 0x74;         // game+0x74: no scene draw and no Present this tick
constexpr uint32_t kGameTickOffset = 0x87E0;          // game+0x87E0: ticks finished, incremented at 0x00013F68

struct DrawTickServices {
    uint32_t* (*dword_at)(uint32_t guest_address) = nullptr;   // the hosts: xmem::host
    uint64_t (*timestamp)() = nullptr;                // what the original's RDTSC returns (discarded by its caller)
    uint64_t (*monotonic_ns)() = nullptr;             // the catch-up policy's clock; the hosts: xplat_monotonic_ns
    void(XBOXAPI* wait_for_next_field)() = nullptr;   // the hosts: xd3d8::D3DDevice_BlockUntilVerticalBlank
};

struct DrawTickConfig {
    uint32_t skip_every = 0;                      // skip ticks with tick % n == n - 1; 0 = off
    std::function<void(uint32_t tick)> on_tick;   // called first at every mode-0 tick with game+0x87E0
    uint32_t catch_up_ticks = 1;                  // --catch-up: most game ticks per shown frame; 1 = off
    bool overlap_decides = false;                 // --overlap-skip-draw: the overlap's tail decides (draw_tick_overlap_decision)
    // --game-phase-timers (spec M18-D1, normal mode only): called first at every mode-0 tick with game+0x87E0, the end
    // of the update phase (pacing/phase_timers.h). A plain function: it runs inside guest code.
    void (*phase_tick)(uint32_t tick) = nullptr;
    bool active() const {
        return skip_every != 0 || on_tick != nullptr || catch_up_ticks > 1 || phase_tick != nullptr;
    }
};

// Sets what the hook does. Called before the guest runs.
void set_draw_tick(const DrawTickServices& services, const DrawTickConfig& config);
// The replacement for 0x0015FA20: cdecl, no arguments, the timestamp in EDX:EAX like RDTSC.
uint64_t XCDECL draw_tick_point();
// How many mode-0 ticks the hook has seen since set_draw_tick (the frame stats' "game <T> ticks/s"). Read from the render
// thread while the game thread counts, hence atomic.
uint64_t draw_tick_count();
// Spec M19-D5, --overlap-skip-draw. Under --draw-thread overlap the hook runs inside the posted tail, on the draw thread
// and only for ticks that are drawn (the call at 0x00013B33 is after the tail's entry 0x00013B24), so it cannot decide
// for a tick whose draw is skipped. With `DrawTickConfig::overlap_decides` the tail's override asks here instead, on the
// game thread, once per mode-0 tick before it joins or posts: this counts the tick and runs the catch-up policy, and
// the hook itself then does neither. True when the policy asks to leave the tick unpresented. It sets no game flag: a
// tick drawn anyway is presented.
bool draw_tick_overlap_decision();

// The hosts' services (xmem, xkrnl, xd3d8).
DrawTickServices jsrf_draw_tick_services();
// What the options ask of the hook, `on_tick` included. Not active for a run that wants none of it. A deterministic
// run never catches up (it must stay a function of the input, AGENTS lockstep rules).
DrawTickConfig draw_tick_config(const Options& o, std::function<void(uint32_t tick)> on_tick = nullptr);
// The boot step: when `config` is active, sets the hook up with the hosts' services, logs what it does, and adds its
// row to the game patches the boot applies. Otherwise it leaves `replacements` alone, and 0x0015FA20 stays the
// original.
void install_draw_tick(const DrawTickConfig& config, std::vector<lockstep::GameReplacement>& replacements);

}  // namespace host::pacing
