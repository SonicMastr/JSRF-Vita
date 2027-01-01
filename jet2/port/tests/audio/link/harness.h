// The patched copy of Jet2's host/sound.cpp as a part of the test that includes this (SOUND_SOURCE, written by
// patched_sound.py outside the repository), so that the test reaches its mixer (Frame) and its buffers, with the port's
// hooks and the host's log stubbed. The test drives the mixer itself: no device and no mixer thread.
//
// Hooks the tests set: g_onLockTaken runs on the mixer with the mix lock held, before the voices (the port's LockTaken).
#pragma once
#include <stdio.h>

#include <functional>

#include SOUND_SOURCE

HostOptions g_options;
void HostLog(const char *, ...) {}
void HostEvent(const char *, ...) {}

std::function<void()> g_onLockTaken;

namespace jet2audio {
void GpLogLine(const char *) {}
namespace sound {
void StartMixerThread() {}
void YieldToLockWaiter() { std::this_thread::yield(); }
void LetLockWaiterIn(const volatile int * waiting) {
	while (__atomic_load_n(waiting, __ATOMIC_ACQUIRE)) std::this_thread::yield();
}
void ImageLoaded(const ReverbChain &) {}
void EffectDataWritten() {}
void Queued(int) {}
bool Shortcut(const float *, float *, GpEngine &, uint32_t, size_t, int, uint32_t) { return false; }
void EngineRan(const float *, const float *) {}
void FrameBegin() {}
void LockTaken() {
	if (g_onLockTaken) g_onLockTaken();
}
void EffectsBegin() {}
void EffectsEnd(uint64_t) {}
void FrameEnd() {}
void Underrun() {}
void ResamplerTableBuilt(double, int) {}
}  // namespace sound
}  // namespace jet2audio

// ---------------------------------------------------------------- what the tests make sounds of

// A mono buffer of the given format on the game's side, 2D or 3D (CTRL3D). The samples are the buffer's own.
inline Buffer * MakeBuffer(bool threeD, DWORD frames, WORD tag = 1, WORD channels = 1, DWORD rate = 22050) {
	WAVEFORMATEX format = {};
	format.wFormatTag = tag;
	format.nChannels = channels;
	format.nSamplesPerSec = rate;
	format.wBitsPerSample = tag == XBOX_ADPCM ? 4 : 16;
	BufferDesc desc = {};
	desc.size = sizeof desc;
	desc.flags = threeD ? CTRL3D : 0;
	desc.bytes = tag == XBOX_ADPCM ? (frames / 64) * 36 * channels : frames * 2 * channels;
	desc.format = &format;
	Buffer * b = nullptr;
	IDirectSound_CreateSoundBuffer(nullptr, &desc, &b, nullptr);
	return b;
}

// Waveforms that differ with `seed`, so that a voice is heard as itself (PCM16; ADPCM blocks are any bytes).
inline void Fill(Buffer * b, unsigned seed) {
	void * first = nullptr;
	DWORD bytes = 0;
	IDirectSoundBuffer_Lock(b, 0, 0, &first, &bytes, nullptr, nullptr, 2);
	unsigned x = seed * 2654435761u + 1;
	for (DWORD i = 0; i + 1 < bytes; i += 2) {
		x = x * 1103515245u + 12345u;
		const SHORT value = (SHORT)((int)((i / 2) * (seed + 3) % 4096) * 7 - 14000 + (int)(x >> 24));
		memcpy((BYTE *)first + i, &value, 2);
	}
	IDirectSoundBuffer_Unlock(b, first, bytes, nullptr, 0);
}
