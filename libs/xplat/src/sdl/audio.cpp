// Audio output over an SDL3 audio stream bound to the default playback device (spec M6-D7). SDL converts the 16-bit
// samples to the device's format and plays them from its own thread; SDL's audio streams lock themselves, so
// xplat_audio_queue and xplat_audio_queued_frames may be called from any thread.
#include <SDL3/SDL.h>

#include <new>
#include <string>

#include "xplat/xplat.h"

struct xplat_audio {
    SDL_AudioStream* stream = nullptr;
    uint32_t bytes_per_frame = 0;
    std::string name;
};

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
    return audio;
}

extern "C" const char* xplat_audio_device_name(xplat_audio* audio) {
    return audio ? audio->name.c_str() : "";
}

extern "C" int xplat_audio_queue(xplat_audio* audio, const int16_t* samples, uint32_t frames) {
    if (!audio) return 0;
    return SDL_PutAudioStreamData(audio->stream, samples, int(frames * audio->bytes_per_frame)) ? 1 : 0;
}

extern "C" uint32_t xplat_audio_queued_frames(xplat_audio* audio) {
    if (!audio) return 0;
    const int bytes = SDL_GetAudioStreamQueued(audio->stream);
    return bytes > 0 ? uint32_t(bytes) / audio->bytes_per_frame : 0;
}

extern "C" void xplat_audio_close(xplat_audio* audio) {
    if (!audio) return;
    SDL_DestroyAudioStream(audio->stream);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    delete audio;
}
