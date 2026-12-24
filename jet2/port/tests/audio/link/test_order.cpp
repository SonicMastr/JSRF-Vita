// The calls that come while the mixer is in the very voice they are about (test_spatial.cpp's hook): none is lost and
// each is as if it had come before the voice's mix or after it. A play made while the voice runs out in that mix
// starts it again; a stop then is silent from the next frame; a seek is not overwritten by the mix's published cursor.
#include "harness.h"

#include <string>

extern std::function<void()> g_inVoice;

namespace {

int s_failures;
void Check(bool ok, const char * what) {
	if (ok) return;
	printf("FAIL: %s\n", what);
	s_failures++;
}

DWORD Status(Buffer * b) {
	DWORD status = 0;
	IDirectSoundBuffer_GetStatus(b, &status);
	return status;
}
long Position(Buffer * b) {   // in frames of a mono PCM16 buffer
	DWORD play = 0;
	IDirectSoundBuffer_GetCurrentPosition(b, &play, nullptr);
	return (long)play / 2;
}

static float s_out[FRAME * 8];
void Mix() { Frame(s_out); }

// A 3D voice (the hook is in it) of `frames` frames at 48 kHz, so that a mix takes 32 of its frames.
Buffer * Voice(DWORD frames) {
	Buffer * b = MakeBuffer(true, frames, 1, 1, 48000);
	Fill(b, 5);
	return b;
}

// Runs `call` once, in the middle of the next mix of a voice, on a thread of its own as the game's is.
void DuringAMix(std::function<void()> call) {
	bool done = false;
	g_inVoice = [&] {
		if (done) return;
		done = true;
		std::thread(call).join();
	};
	Mix();
	g_inVoice = nullptr;
	Check(done, "a voice was mixed");
}

int MixedVoices() {
	int n = 0;
	g_inVoice = [&] { n++; };
	Mix();
	g_inVoice = nullptr;
	return n;
}

}  // namespace

int main() {
	void * sound = nullptr;
	DirectSoundCreate(nullptr, &sound, nullptr);

	// a voice of 80 frames of its own runs out in its third mix (32, 32, 16)
	for (const DWORD flags : { 0u, 1u }) {
		Buffer * b = Voice(80);
		IDirectSoundBuffer_Play(b, 0, 0, 0);
		Mix();
		Mix();
		Check(Status(b) == 1, "playing before its last mix");
		DuringAMix([&] {
			IDirectSoundBuffer_Play(b, 0, 0, flags);
			Check(Status(b) != 0, "a play during the last mix: playing at once");
		});
		Check(Status(b) == (flags ? 5u : 1u), "a play during the last mix is not lost");
		Check(MixedVoices() == 1, "it is mixed again");
		Check(Position(b) == 32, "from its start, where the end left the cursor");
		IDirectSoundBuffer_Release(b);
	}
	// and it is a start in every way, its gains and filters too: the next frame's samples are those of a play made right
	// after that mix
	std::vector<float> next[2];
	for (int during = 0; during < 2; during++) {
		Buffer * b = Voice(80);
		IDirectSoundBuffer_SetVolume(b, -600);
		IDirectSoundBuffer_Play(b, 0, 0, 0);
		Mix();
		Mix();
		const auto again = [&] {
			IDirectSoundBuffer_SetVolume(b, -2400);
			IDirectSoundBuffer_Play(b, 0, 0, 0);
		};
		if (during) {
			DuringAMix(again);
		} else {
			Mix();
			again();
		}
		for (int i = 0; i < 3; i++) {   // (the output is some frames behind the voices' mix)
			Mix();
			next[during].insert(next[during].end(), s_out, s_out + FRAME * 2);
		}
		IDirectSoundBuffer_Release(b);
	}
	Check(next[0] != std::vector<float>(next[0].size(), 0.0f), "the restarted voice is heard");
	Check(next[0] == next[1], "a play during the last mix sounds as one made right after it");
	{
		Buffer * b = Voice(80);
		IDirectSoundBuffer_Play(b, 0, 0, 0);
		Mix();
		Mix();
		DuringAMix([&] { IDirectSoundBuffer_Stop(b); });
		Check(Status(b) == 0, "stopped during the last mix");
		Check(MixedVoices() == 0, "and no more is mixed");
		IDirectSoundBuffer_Play(b, 0, 0, 0);
		Check(Status(b) == 1 && MixedVoices() == 1 && Position(b) == 32, "a play after it ran out starts it again");
		for (int i = 0; i < 3; i++) Mix();
		Check(Status(b) == 0 && Position(b) == 0, "and it runs out again");
		IDirectSoundBuffer_Release(b);
	}
	{
		Buffer * b = Voice(100000);
		IDirectSoundBuffer_Play(b, 0, 0, 1);
		Mix();
		DuringAMix([&] {
			IDirectSoundBuffer_Stop(b);
			IDirectSoundBuffer_Play(b, 0, 0, 1);
		});
		Check(Status(b) == 5, "stop and play during a mix: playing");
		Check(Position(b) == 64, "where it was");
		Check(MixedVoices() == 1 && Position(b) == 96, "and on from there");

		DuringAMix([&] {
			IDirectSoundBuffer_SetCurrentPosition(b, 2000 * 2);
			Check(Position(b) == 2000, "a seek is read back at once");
		});
		Check(Position(b) == 2000, "and not overwritten by the mix's own cursor");
		Mix();
		Check(Position(b) == 2032, "the mixer goes on from it");
		DuringAMix([&] { IDirectSoundBuffer_Play(b, 0, 0, 2 | 1); });
		Check(Position(b) == 0 && Status(b) == 5, "a play from the start during a mix");
		Mix();
		Check(Position(b) == 32, "mixed from the start");

		DuringAMix([&] { IDirectSoundBuffer_Stop(b); });
		Check(Status(b) == 0 && MixedVoices() == 0, "stop during a mix");

		// a play and a stop between two mixes: nothing of it is mixed, and the next play starts it
		IDirectSoundBuffer_Play(b, 0, 0, 1);
		IDirectSoundBuffer_Stop(b);
		Check(MixedVoices() == 0, "play and stop between two mixes");
		IDirectSoundBuffer_Play(b, 0, 0, 1);
		Check(MixedVoices() == 1, "the next play");
		IDirectSoundBuffer_Release(b);
	}
	if (!s_failures) printf("ok: the order of calls during a mix\n");
	return s_failures ? 1 : 0;
}
