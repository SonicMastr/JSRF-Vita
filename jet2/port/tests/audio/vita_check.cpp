// Only for the Vita compile check: the header-only mixer loops as NEON code, what a voice keeps, and the link between
// the game's calls and the mixer.
#include "mixer_math.h"
#include "voice_cache.h"
#include "voice_link.h"
#include "listener_marks.h"

double UseVoiceCache(const uint8_t * data, uint32_t bytes, long long block, long pitch_register) {
	jet2audio::DecodedFrom from;
	from.remember(data, 2);
	jet2audio::PitchStep step;
	return from.still(data, bytes, block, 2) ? step.of(pitch_register) : 0.0;
}

float UseMixerMath(const float * ring, const float * weights, uint32_t * words) {
	float both[2];
	jet2audio::SincDot2(ring, ring, 511, 3, weights, weights, 0.5f, 64, both);
	jet2audio::To24Scaled(ring, 0.5f, words, 1024);
	return both[0] + jet2audio::SincDot(ring, 511, 3, weights, weights, 0.5f, 64) + jet2audio::Lowest64(weights);
}

// A stand-in for host/sound.cpp's Buffer with what voice_link.h names, so that its templates are compiled for the Vita.
struct LinkedBuffer {
	uint8_t * data;
	uint32_t bytes, flags, rate, loopStart, loopLength;
	uint16_t tag, channels, bits, volumeRegisters[8];
	int32_t pitchRegister, directIir, reverbIir;
	float where[3], azimuth, directState, reverbState, hrtfHistory[128];
	uint8_t mixBins[8];
	uint32_t mixBinCount, mode3D;
	struct { uint32_t mode; } params3D;
	struct { const void * left, * right; } filterPair;
	struct { uint32_t generation; } place;
	long long cursor;
	double fraction;
	bool playing, looping, primed, gainsSet, hrtfLoaded;
	LinkedBuffer * jet2_twin;
	jet2audio::VoiceLink<decltype(filterPair)> jet2_link;
	jet2audio::VoiceGame jet2_game;
	jet2audio::VoiceTaken jet2_taken;
};

LinkedBuffer * LinkTwin(const LinkedBuffer & b) { return jet2audio::NewTwin(b); }
void LinkWrite(LinkedBuffer & b) { jet2audio::WriteOrder(b); }
bool LinkDue(const LinkedBuffer & b) { return jet2audio::Due(b); }
void LinkTake(LinkedBuffer & b) { jet2audio::TakeOrder(b, *b.jet2_twin); }
void LinkPublish(LinkedBuffer & b) { jet2audio::Publish(b, *b.jet2_twin); }
long long LinkRead(const LinkedBuffer & b) { return jet2audio::Playing(b) ? jet2audio::Cursor(b) : -1; }
void LinkCalls(LinkedBuffer & b) {
	jet2audio::Played(b, true);
	jet2audio::Sought(b);
}

uint32_t UseListenerMarks(jet2audio::ListenerMarks & marks, uint32_t mask, uint32_t & seen) {
	marks.commit(mask);
	return marks.since(seen);
}
