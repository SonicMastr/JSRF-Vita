// The device layer's one tracker and its options, clock and log on the Vita (jet2/port/platform, host/log.cpp).
#include "hooks.h"

#include <stdlib.h>
#include <string.h>

#include <jet2_platform.h>
#include <psp2/kernel/processmgr.h>

#include "../calls/device_side.h"
#include "../calls/engine.h"
#include "host.h"
#include "options.h"
#include "verify_thread.h"

namespace jet2::device {

namespace {

constexpr const char * CONFIG = "ux0:data/jsrf/jet2.cfg";   // the file the port's entry point reads

Options options;
Verifier verifier;   // constant-initialised: a release may come before any constructor runs

// The configuration file, then the environment over it. platform_main.cpp reads the same file and prints that these
// options are not its own.
void load_options() {
    jet2::Config config;
    if (jet2::read_config(CONFIG, config))
        for (const auto & [name, value] : config.other) apply_option(options, name, value);
    if (const char * value = getenv("JET2_DEVICE_TIMING")) apply_option(options, "--device-timing", value);
    if (const char * value = getenv("JET2_VERIFY_KEPT")) apply_option(options, "--verify-kept", value);
    if (const char * value = getenv("JET2_VERIFY_LONGEST")) apply_option(options, "--verify-longest", value);
    if (const char * value = getenv("JET2_VERIFY_THREAD")) apply_option(options, "--verify-thread", value);
    if (const char * value = getenv("JET2_CHECK_ADDRESS")) apply_option(options, "--check-address", value);
    if (const char * value = getenv("JET2_PREPARE")) apply_option(options, "--prepare", value);
    timing = options.timing;
    prepared_parts.mode = options.prepare;   // the first frame's draws were made by parts
    HostLog("device: prepare %s", prepare_mode_name(options.prepare));
    frame_dumps = getenv("JSRF_DUMP") != nullptr;
    tracker.schedule.set_interval(options.verify_interval);
    tracker.schedule.set_longest(options.verify_longest);
    HostLog("device: timing %s, kept draws and textures verified %s (every %u frames, up to %u once they keep passing)",
            options.timing ? "on" : "off",
            options.verify_all ? "at every use" : options.verify_interval ? "in turn" : "never",
            options.verify_interval,
            options.verify_longest > options.verify_interval ? options.verify_longest : options.verify_interval);
    if (options.verify_thread && !options.verify_all && options.verify_interval && start_verify_thread(verifier)) {
        tracker.verifier = &verifier;
        tracker.wake = wake_verify_thread;
    }
    HostLog("device: turns verified on %s", tracker.verifier ? "the worker" : "the device layer's thread");
    const char * renderer = getenv("JET2_RENDERER");   // host/renderer.cpp: anything but "gxm" is the null one
    address_check.on = options.check_address && (!renderer || strcmp(renderer, "gxm"));
    if (options.check_address)
        HostLog("device: address register check %s",
                address_check.on ? "on: no geometry is kept" : "off: it needs --renderer null");
}

// What a clock read costs says whether it enters the kernel, and what the sampled times carry.
void log_clock_cost() {
    constexpr int READS = 1000;
    const uint64_t start = now_us();
    for (int i = 0; i < READS; i++) now_us();
    HostLog("device: a clock read costs %.2f us", double(now_us() - start) / (READS + 1));
}

}  // namespace

void log_line(const char * line) { HostLog("%s", line); }

Tracker tracker(&log_line);
ab::Switch sample_later("JET2_M33_SAMPLE");
ab::Switch half_looks("JET2_M45_LOOKS");
ab::Switch kept_hot("JET2_M33_TABLE");
ab::Switch pixel_memo("JET2_M33_PIXELKEY");
ab::Switch prepare_fast("JET2_M33_PREPARE");
ab::Switch quick_inputs("JET2_M56_INPUTS");
ab::Switch ask_draw("JET2_M56_ASK");
ab::Switch digest_memo("JET2_M33_PIXELDIGEST");
ab::Switch changed_windows("JET2_M47_DIGEST");
ab::Switch one_barrier("JET2_M47_BARRIER");
ab::Switch scalar_compare("JET2_M33_SCALAR");
bool timing = false;
bool sampled = false;
uint64_t heavy_us = 0;
bool frame_dumps = false;
HandleGenerations handles;
const void * draw_caller = nullptr;
uint32_t draw_number = 0;

// Already in microseconds: no division, as it is read twice a draw while timing.
uint64_t now_us() { return sceKernelGetProcessTimeWide(); }

void FreeUnset::operator()(uint32_t * pixels) const { free_unset(pixels); }
UnsetPixels unset_pixels(size_t count) { return UnsetPixels(static_cast<uint32_t *>(alloc_unset(count * 4))); }

uint64_t timed_hash(const void * data, size_t bytes) {
    HashScope scope;
    return hash_bytes(data, bytes);
}

bool texture_needs_hash(int why, const void * data, size_t bytes, Verify & verify, uint64_t & fast,
                        bool has_texture) {
    if (why == TEXTURE_UNCHANGED && has_texture) return false;   // most textures: not worth two clock reads
    HashScope scope;
    return tracker.texture_needs_hash(why, data, bytes, verify, fast, has_texture);
}

void frame_end() {
    static bool loaded;
    if (!loaded) {
        loaded = true;
        load_options();
        // the NEON compare is reached by no PC test: checked here against the portable one, once (compare.h)
        HostLog(compare_self_check() ? "device: compare self-check passed"
                                     : "device: CRITICAL: the compare in use disagrees with the portable one");
        if (timing) log_clock_cost();
        jet2::ab::start(&log_line);
    }
    jet2::ab::frame_end(now_us());
    tracker.next_frame();                                     // takes what the worker found
    if (tracker.queued_since_last_ask()) wake_verify_thread();   // for this frame's jobs
    static char line[900];
    tracker.counters.prepare_census.add(prepared_parts.census);
    prepared_parts.census = PrepareCensus();
    if (tracker.counters.end_frame(now_us(), line, sizeof line) && (options.timing || options.verify_all))
        HostLog("%s", line);
    static char check[200];
    if (address_check.on && address_check.line(now_us(), check, sizeof check)) HostLog("%s", check);
    if (prepared_parts.check_line(now_us(), check, sizeof check)) HostLog("%s", check);
    jet2::calls::frame_end();   // what the call ring carried (calls/engine.h)
}

}  // namespace jet2::device

// Both announcements come before the memory changes. The device thread may still have to read it for calls it has not
// played, so they wait for it first (spec M30-D8).
void jet2_memory_written(const void * memory) {
    jet2_calls_before_announcement();
    jet2::device::written(reinterpret_cast<uintptr_t>(memory));
}

// Every free of the game's heap comes here (host/crt.cpp), most of them of small blocks, many a frame. Only one that
// can unmap its memory waits for the device thread, as the verifier does: a smaller block stays mapped, so a record
// that still names it reads the bytes it had, unless the game writes there again before the record is played, which is
// what check mode looks for (spec M30-D8, D10).
void jet2_memory_releasing(const void *, size_t bytes) {
    if (bytes >= jet2::device::Verifier::UNMAPPABLE) jet2_calls_before_announcement();
    jet2::device::verifier.releasing(bytes);
}
