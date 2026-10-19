// Audio output over an SDL3 audio stream bound to the default playback device (spec M6-D7). SDL converts the 16-bit
// samples to the device's format and plays them from its own thread; SDL's audio streams lock themselves, so
// xplat_audio_queue and xplat_audio_queued_frames may be called from any thread.
#include <SDL3/SDL.h>

#include <atomic>
#include <new>
#include <string>

#include "common/underrun_counter.h"
#include "xplat/xplat.h"

struct xplat_audio {
    SDL_AudioStream* stream = nullptr;
    uint32_t bytes_per_frame = 0;
    std::string name;
    // Spec M18-D5: the device's underruns, and whether its thread is in the census registry yet.
    xplat::detail::UnderrunCounter underruns;
    std::atomic<bool> thread_registered{false};
    // Spec M18-D5: a placement SDL's thread applies to itself at its next callback (xplat_audio_set_role_priority):
    // `placement` is written before `placement_pending` is set (a release store), and read after it is taken.
    xplat_placement placement{};
    std::atomic<bool> placement_pending{false};
    std::atomic<bool> first_callback_seen{false};
};

namespace {

// SDL's get-callback (SDL_SetAudioStreamGetCallback), on SDL's audio thread before every read of the stream:
// `additional_amount` is how many bytes it needs beyond those the stream holds. It adds nothing (the mix clock queues);
// it counts the underruns and names the thread for the census (spec M18-D1, D5) the first time.
void SDLCALL on_stream_read(void* userdata, SDL_AudioStream*, int additional_amount, int) {
    xplat_audio& audio = *static_cast<xplat_audio*>(userdata);
    if (!audio.thread_registered.exchange(true, std::memory_order_relaxed)) xplat_thread_register_current("SDL audio");
    // Spec M18-D5: SDL made this thread, so it places itself; one load a callback while nothing is pending.
    if (audio.placement_pending.load(std::memory_order_relaxed) &&
        audio.placement_pending.exchange(false, std::memory_order_acquire))
        xplat_thread_set_own_placement(audio.placement);
    audio.first_callback_seen.store(true, std::memory_order_release);
    audio.underruns.requested(xplat_monotonic_ns(), additional_amount);
}

}  // namespace

extern "C" xplat_audio* xplat_audio_open(const char* driver, uint32_t rate, uint32_t channels) {
    // The driver is chosen when the audio subsystem starts. SDL_InitSubSystem counts its calls; xplat_audio_close
    // drops the reference again.
    if (driver) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, driver);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return nullptr;
    const SDL_AudioSpec spec{SDL_AUDIO_S16LE, int(channels), int(rate)};
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!stream) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return nullptr;
    }
    SDL_ResumeAudioStreamDevice(stream);   // a device stream starts paused
    auto* audio = new (std::nothrow) xplat_audio;
    if (!audio) {
        SDL_DestroyAudioStream(stream);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return nullptr;
    }
    audio->stream = stream;
    audio->bytes_per_frame = 2 * channels;
    const char* name = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(stream));
    audio->name = name ? name : "unknown device";
    // After the object exists: the callback reads it. Destroying the stream (xplat_audio_close) stops the callbacks.
    SDL_SetAudioStreamGetCallback(stream, &on_stream_read, audio);
    return audio;
}

extern "C" const char* xplat_audio_device_name(xplat_audio* audio) {
    return audio ? audio->name.c_str() : "";
}

extern "C" int xplat_audio_queue(xplat_audio* audio, const int16_t* samples, uint32_t frames) {
    if (!audio) return 0;
    if (frames != 0) audio->underruns.queued(xplat_monotonic_ns());
    return SDL_PutAudioStreamData(audio->stream, samples, int(frames * audio->bytes_per_frame)) ? 1 : 0;
}

extern "C" uint32_t xplat_audio_queued_frames(xplat_audio* audio) {
    if (!audio) return 0;
    const int bytes = SDL_GetAudioStreamQueued(audio->stream);
    return bytes > 0 ? uint32_t(bytes) / audio->bytes_per_frame : 0;
}

extern "C" void xplat_audio_set_role_priority(xplat_audio* audio, xplat_placement placement) {
    if (!audio) return;
    audio->placement = placement;
    audio->placement_pending.store(true, std::memory_order_release);
}

extern "C" int xplat_audio_first_callback_seen(const xplat_audio* audio) {
    return audio && audio->first_callback_seen.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" uint64_t xplat_audio_underruns(xplat_audio* audio) {
    return audio ? audio->underruns.underruns() : 0;
}

extern "C" void xplat_audio_close(xplat_audio* audio) {
    if (!audio) return;
    SDL_DestroyAudioStream(audio->stream);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    delete audio;
}
