// The audio device host/sound.cpp opens: never opened in the tests, which call Frame() themselves.
#pragma once
struct SDL_AudioStream {};
struct SDL_AudioSpec { int format, channels, freq; };
#define SDL_AUDIO_F32 0
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK 0u
#define SDL_INIT_AUDIO 0x10u
inline bool SDL_InitSubSystem(unsigned) { return false; }
inline const char * SDL_GetError() { return ""; }
inline SDL_AudioStream * SDL_OpenAudioDeviceStream(unsigned, const SDL_AudioSpec *, void *, void *) { return nullptr; }
inline void SDL_DestroyAudioStream(SDL_AudioStream *) {}
inline bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *) { return true; }
inline int SDL_GetAudioStreamQueued(SDL_AudioStream *) { return 0; }
inline bool SDL_PutAudioStreamData(SDL_AudioStream *, const void *, int) { return true; }
inline bool SDL_GetAudioDeviceFormat(unsigned, SDL_AudioSpec *, int *) { return false; }
