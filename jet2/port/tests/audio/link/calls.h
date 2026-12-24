// The game's calls of the tests test_same_samples.cpp and test_threads.cpp: a set of voices of every kind and one call
// drawn by a fixed seed. One thread calls Call() and NewVoice().
#pragma once
#include "harness.h"

unsigned s_random = 12345;
unsigned Random(unsigned n) {
	s_random ^= s_random << 13;
	s_random ^= s_random >> 17;
	s_random ^= s_random << 5;
	return s_random % n;
}
float Between(float low, float high) { return low + (high - low) * (float)Random(1001) / 1000.0f; }

constexpr int VOICES = 24;
Buffer * s_voice[VOICES];
std::vector<BYTE> s_bank[VOICES];   // sample memory of the game's own, which SetBufferData gives a voice
long s_calls[32];

// what the calls read back, where a test keeps it
FILE * s_out;
void Record(const void * data, size_t bytes) {
	if (s_out) fwrite(data, 1, bytes, s_out);
}

void NewVoice(int i) {
	const bool threeD = i % 3 != 0;
	const WORD tag = i % 4 == 1 ? XBOX_ADPCM : 1;
	const WORD channels = !threeD && i % 5 == 0 ? 2 : 1;
	const DWORD frames = i % 2 ? 640 + Random(20) * 64 : 4000 + Random(50) * 64;
	s_voice[i] = MakeBuffer(threeD, frames, tag, channels, i % 7 == 0 ? 44100 : 22050);
	Fill(s_voice[i], Random(1000) + 1);
}

void Call() {
	const int i = (int)Random(VOICES);
	Buffer * b = s_voice[i];
	const DWORD apply = Random(3) ? 1 : 0;   // mostly deferred, as the game
	const unsigned which = Random(30);
	s_calls[which]++;
	DWORD status = 0, play = 0, write = 0;
	switch (which) {
	case 0: IDirectSoundBuffer_Play(b, 0, 0, Random(4)); break;
	case 1: IDirectSoundBuffer_Play(b, 0, 0, 0); break;
	case 2: IDirectSoundBuffer_Stop(b); break;
	case 3: IDirectSoundBuffer_SetVolume(b, -(LONG)Random(3000)); break;
	case 4: IDirectSoundBuffer_SetFrequency(b, Random(5) ? 8000 + Random(40000) : 0); break;
	case 5: IDirectSoundBuffer_SetHeadroom(b, Random(900)); break;
	case 6: {
		const MixBinVolumePair pairs[3] = { { Random(6), -(LONG)Random(1000) }, { Random(6), 0 }, { BIN_I3DL2, -600 } };
		const MixBins bins = { 1 + Random(3), pairs };
		IDirectSoundBuffer_SetMixBins(b, Random(5) ? &bins : nullptr);
		break;
	}
	case 7: IDirectSoundBuffer_SetCurrentPosition(b, Random(4096) & ~3u); break;
	case 8: {
		const DWORD length = Random(2) ? Random(2000) * 4 : 0;
		IDirectSoundBuffer_SetLoopRegion(b, Random(200) * 4, length);
		break;
	}
	case 9: IDirectSoundBuffer_GetStatus(b, &status); Record(&status, sizeof status); break;
	case 10:
		IDirectSoundBuffer_GetCurrentPosition(b, &play, &write);
		Record(&play, sizeof play);
		Record(&write, sizeof write);
		break;
	case 11: IDirectSoundBuffer_SetPosition(b, Between(-20, 20), Between(-5, 5), Between(-20, 20), apply); break;
	case 12: IDirectSoundBuffer_SetVelocity(b, Between(-30, 30), 0, Between(-30, 30), apply); break;
	case 13: IDirectSoundBuffer_SetMode(b, Random(3), apply); break;
	case 14: IDirectSoundBuffer_SetConeAngles(b, Random(180), 180 + Random(180), apply); break;
	case 15: IDirectSoundBuffer_SetConeOrientation(b, Between(-1, 1), 0, Between(-1, 1), apply); break;
	case 16: IDirectSoundBuffer_SetMaxDistance(b, Between(10, 100), apply); break;
	case 17: IDirectSoundBuffer_SetDistanceFactor(b, Between(0.1f, 2), apply); break;
	case 18: {
		const I3dl2Buffer i3dl2 = { -(LONG)Random(500), -(LONG)Random(500), 0, -(LONG)Random(500), 0.0f,
			-(LONG)Random(300), 0.5f, 0, 0.25f };
		IDirectSoundBuffer_SetI3DL2Source(b, &i3dl2, apply);
		break;
	}
	case 19: {
		const Buffer3DParameters all = { sizeof(Buffer3DParameters), { Between(-9, 9), 0, Between(-9, 9) },
			{ Between(-9, 9), 0, 0 }, 90, 270, { 0, 0, 1 }, -(LONG)Random(600), Between(0.5f, 3), Between(20, 90),
			Random(3), 1.0f, Between(0.2f, 2), 1.0f };
		IDirectSoundBuffer_SetAllParameters(b, &all, apply);
		break;
	}
	case 20: IDirectSound_SetPosition(nullptr, Between(-10, 10), 0, Between(-10, 10), apply); break;
	case 21: IDirectSound_SetOrientation(nullptr, Between(-1, 1), 0, Between(-1, 1), 0, 1, 0, apply); break;
	case 22:
		if (Random(2)) IDirectSound_SetVelocity(nullptr, Between(-30, 30), 0, 0, apply);
		else IDirectSound_SetDistanceFactor(nullptr, Between(0.1f, 2), apply);
		break;
	case 23: case 24: IDirectSound_CommitDeferredSettings(nullptr); break;
	case 25:   // release it, and a new one in its place
		IDirectSoundBuffer_AddRef(b);
		IDirectSoundBuffer_Release(b);
		IDirectSoundBuffer_Release(b);
		NewVoice(i);
		break;
	case 26: {   // the game's own sample memory, or none
		if (Random(4) == 0) {
			IDirectSoundBuffer_SetBufferData(b, nullptr, 0);
			break;
		}
		std::vector<BYTE> & bank = s_bank[i];
		IDirectSoundBuffer_SetBufferData(b, nullptr, 0);   // the mixer out of the old memory before it changes
		bank.assign(2 * (640 + Random(3000)), 0);
		for (size_t k = 0; k < bank.size(); k++) bank[k] = (BYTE)(k * (i + 7) + Random(4));
		IDirectSoundBuffer_SetBufferData(b, bank.data(), (DWORD)bank.size());
		break;
	}
	default: IDirectSoundBuffer_Play(b, 0, 0, 1); break;
	}
}
