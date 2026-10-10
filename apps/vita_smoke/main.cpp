// The PS Vita smoke app (spec M13 §3, M15): the platform layer the port runs on, with no game code. It opens the
// display through rhi's GLES2 backend (vitaGL on the Vita), draws smoke_scene.h's frames every frame, shows the pad's
// buttons, and plays a 440 Hz tone through xplat audio. Hold Start and Select together to quit.
//
// It builds for the desktop too (jsrf_smoke.exe), where the GLES2 backend runs on the driver's OpenGL ES 2.0 context.
// What it does goes to smoke.log: on the Vita, ux0:data/jsrf/smoke.log (xplat maps relative paths there).
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "smoke_scene.h"
#if defined(__vita__)
#include <psp2/kernel/processmgr.h>
#endif

namespace {

constexpr uint32_t kAudioRate = 48000;
constexpr uint32_t kAudioChannels = 2;
constexpr uint32_t kQueuedFrames = kAudioRate / 10;    // keep 100 ms of tone ahead of the device
constexpr uint32_t kChunkFrames = kAudioRate / 100;    // written 10 ms at a time
constexpr uint64_t kFrameNs = 1'000'000'000ull / 60;   // the loop's pace where the display does not set it

// The log: one line per event, flushed at once so a crash leaves it complete.
class Log {
public:
    Log() {
        // The folder relative paths resolve to: ux0:data/jsrf/ on the Vita, which may not exist yet (xplat maps "" to
        // it). On a desktop it is the working folder, which exists, and the call just fails.
        xplat_mkdir("");
        file_ = xplat_file_open("smoke.log", XPLAT_CREATE_READ_WRITE);
    }
    ~Log() {
        if (file_) xplat_file_close(file_);
    }
    void line(const std::string& text) {
        std::printf("%s\n", text.c_str());
        if (!file_) return;
        const std::string with_newline = text + "\n";
        xplat_file_write_at(file_, offset_, with_newline.data(), with_newline.size());
        xplat_file_flush(file_);
        offset_ += with_newline.size();
    }

private:
    xplat_file* file_ = nullptr;
    uint64_t offset_ = 0;
};

// Tops the device's queue up to kQueuedFrames with the tone.
void feed_audio(xplat_audio* audio, double& phase) {
    std::vector<int16_t> chunk(size_t(kChunkFrames) * kAudioChannels);
    while (xplat_audio_queued_frames(audio) < kQueuedFrames) {
        smoke::fill_tone(chunk.data(), kChunkFrames, kAudioRate, phase);
        if (!xplat_audio_queue(audio, chunk.data(), kChunkFrames)) return;
    }
}

int run(Log& log) {
    // On the Vita the window only starts the event pump; the GLES2 backend opens the 960x544 display itself.
    xplat_window* window = xplat_window_create_ex("JSRF smoke", 960, 544, XPLAT_WINDOW_OPENGL_ES);
    if (!window) {
        log.line(std::string("window: ") + xplat_last_error());
        return 1;
    }
    log.line(xplat_input_init() ? "input: gamepads on" : std::string("input: no gamepads: ") + xplat_last_error());
    std::string err;
    std::unique_ptr<rhi::Backend> backend = rhi::create_gles2_backend(window, rhi::GpuOptions{}, err);
    if (!backend) {
        log.line("rhi: " + err);
        xplat_window_destroy(window);
        return 1;
    }
    log.line(std::string("rhi: GLES2 device ") + backend->name());
    xplat_audio* audio = xplat_audio_open(nullptr, kAudioRate, kAudioChannels);
    log.line(audio ? std::string("audio: ") + xplat_audio_device_name(audio) : std::string("audio: none: ") +
                                                                                  xplat_last_error());

    double phase = 0.0;
    uint32_t last_buttons = 0xFFFFFFFFu;
    uint64_t next_frame_ns = xplat_monotonic_ns();
    int result = 0;
    for (uint64_t frame = 1; xplat_pump_events(); ++frame) {
        if (audio) feed_audio(audio, phase);
        xplat_pad_state pad{};
        xplat_input_pad_state(0, &pad);
        uint32_t held = 0;
        for (int b = 0; b < smoke::kButtonCount; ++b)
            if (smoke::button_held(pad, b)) held |= 1u << b;
        if (held != last_buttons) log.line("pad: buttons " + std::to_string(held));
        last_buttons = held;
#if !defined(__vita__)
        // Desktop smoke keeps its immediate pad shortcut; Vita's event pump owns the two-second hold (M15-D9).
        if ((pad.buttons & XPLAT_PAD_START) && (pad.buttons & XPLAT_PAD_BACK)) break;
#endif
        if (!backend->execute(smoke::build_frame(frame, pad), err)) {
            log.line("rhi: " + err);
            result = 1;
            break;
        }
        // Pace to 60 frames a second where the swap does not wait for the display (the desktop, gl_context.h).
        next_frame_ns += kFrameNs;
        const uint64_t now = xplat_monotonic_ns();
        if (next_frame_ns > now) {
            xplat_sleep_ns(next_frame_ns - now);
        } else {
            next_frame_ns = now;
        }
    }
    log.line("smoke: done");
    if (audio) xplat_audio_close(audio);
    backend.reset();
    xplat_input_shutdown();
    xplat_window_destroy(window);
    return result;
}

}  // namespace

#if defined(__vita__)
// Device core: SceShaccCg exhausted the default 256 KiB launcher stack while
// compiling the combiner (DFAR below stack base; Vita notes, 2026-10-09).
// The complete O1 compile peaked at 311,472 bytes; leave margin for compiler paths.
extern "C" {
unsigned int sceUserMainThreadStackSize = 1u << 20;
}
#endif

int main(int, char**) {
    int result = 0;
    {
        Log log;
        result = run(log);
    }
#if defined(__vita__)
    // vitaGL keeps its GXM context alive until process exit. Returning through
    // newlib tries to free its still GPU-mapped heap (BLOCK_IN_USE on the devkit;
    // Vita notes section 5). Release the process after our own cleanup, like native.
    sceKernelExitProcess(result);
#endif
    return result;
}
