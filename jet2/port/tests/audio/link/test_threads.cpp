// The mixer and the game's callers on threads of their own, for ThreadSanitizer and AddressSanitizer (run.sh): a mixer
// that mixes without pause, the game's thread making every call (calls.h: releases, new buffers and new sample memory
// among them, so memory is freed under the mixer's feet), and a second caller as CRI's threads are, on a stream of its
// own. No sample of a playing voice is written from another thread here: that is CRI's own race, as on the console.
#include "calls.h"

#include <atomic>
#include <thread>

int main(int argc, char ** argv) {
	const int calls = argc > 1 ? atoi(argv[1]) : 100000;
	g_options.xboxDsp = argc > 2 ? atoi(argv[2]) : 0;
	void * sound = nullptr;
	DirectSoundCreate(nullptr, &sound, nullptr);
	for (int i = 0; i < VOICES; i++) NewVoice(i);
	Buffer * stream = MakeBuffer(false, 8192);
	Fill(stream, 77);
	IDirectSoundBuffer_Play(stream, 0, 0, 1);

	std::atomic<bool> stop{false};
	long frames = 0;
	std::thread mixer([&] {
		static float out[FRAME * spatial::MAX_CHANNELS];
		while (!stop.load()) {
			Frame(out);
			frames++;
		}
	});
	long streamReads = 0;
	std::thread cri([&] {
		DWORD play = 0, write = 0, status = 0;
		for (int i = 0; !stop.load(); i++) {
			IDirectSoundBuffer_GetCurrentPosition(stream, &play, &write);
			IDirectSoundBuffer_GetStatus(stream, &status);
			if (i % 7 == 0) IDirectSoundBuffer_SetVolume(stream, -(LONG)(i % 900));
			if (i % 11 == 0) IDirectSoundBuffer_SetFrequency(stream, 22050 + i % 100);
			if (i % 97 == 0) IDirectSoundBuffer_Stop(stream);
			if (i % 97 == 1) IDirectSoundBuffer_Play(stream, 0, 0, 1);
			streamReads++;
			std::this_thread::yield();
		}
	});
	for (int i = 0; i < calls; i++) {
		Call();
		if (i % 4 == 0) std::this_thread::yield();
	}
	stop.store(true);
	mixer.join();
	cri.join();
	for (int i = 0; i < VOICES; i++) IDirectSoundBuffer_Release(s_voice[i]);
	IDirectSoundBuffer_Release(stream);
	printf("ok: %d calls and %ld stream reads against %ld mixed frames\n", calls, streamReads, frames);
	return frames > 100 ? 0 : 1;
}
