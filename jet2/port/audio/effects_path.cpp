// The direct path and the choice between it and the engine (effects_path.h).
#include "effects_path.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mixer_math.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace jet2audio {
namespace {

constexpr int FRAME = 32, BINS = 32, SPEAKERS = 6, SEND_BIN = 10;
constexpr float STEP = 2.0f / 8388608.0f;  // one 24-bit step as a speaker sample (the bins go in halved)
constexpr float SILENT = 1.0f / 8388608.0f;  // half a step of a halved bin: no more than this rounds to 0
// How far the engine's output may be from the direct path's and count as the same: -126 dB, room for the last bit of
// a filter that never comes to rest.
constexpr float SAME = 4 * STEP;

bool Sounds(const float * bin) {
	Ints any = { 0, 0, 0, 0 };
	for (int i = 0; i < FRAME; i += 4) {
		Floats v = LoadFloats(bin + i);
		any |= (v > SILENT) | (v < -SILENT);
	}
	return (any[0] | any[1] | any[2] | any[3]) != 0;
}

typedef int32_t Ints2 __attribute__((vector_size(8)));
typedef int64_t Longs2 __attribute__((vector_size(16)));

// Four mix samples as the speakers' 24-bit words, held as floats: halved, saturated and rounded to the nearest with
// ties to even, as To24Scaled does. Adding 2^23 with the value's sign and taking it off again leaves the rounding to
// the float addition: the sum's last bit is worth 1, and 2^23 is even. It also turns every -0 into +0, as a word of 0
// reads.
inline Floats Words(const float * bin) {
	Floats v = LoadFloats(bin) * 0.5f * 8388608.0f;
	const Floats high = { 8388607.0f, 8388607.0f, 8388607.0f, 8388607.0f };
	const Floats low = -high - 1.0f;
	v = v > high ? high : v;
	v = v < low ? low : v;
	const Floats big = { 8388608.0f, 8388608.0f, 8388608.0f, 8388608.0f };
	const Floats signedBig = (Floats)(((Ints)v & INT32_MIN) | (Ints)big);
	return (v + signedBig) - signedBig;
}

// (front * REAR_FEED) >> 23, rounded down, of four 24-bit words.
inline Ints RearFeed(Ints front) {
#ifdef __ARM_NEON
	// the high half of the doubled product of front * 256 is (front * REAR_FEED) >> 23
	return (Ints)vqdmulhq_n_s32(vshlq_n_s32((int32x4_t)front, 8), REAR_FEED);
#else
	Ints fed;
	for (int i = 0; i < 4; i++) fed[i] = static_cast<int32_t>((static_cast<int64_t>(front[i]) * REAR_FEED) >> 23);
	return fed;
#endif
}

}  // namespace

void DirectSpeakersInRegisters(const float * bins, float * speakers) {
	// bins 0 to 3 go through as they are
	for (int i = 0; i < 4 * FRAME; i += 4) {
		const Floats out = Words(bins + i) * STEP;
		memcpy(speakers + i, &out, sizeof out);
	}
	// 4 and 5 take 0 and 1
	const Ints high = { 0x7FFFFF, 0x7FFFFF, 0x7FFFFF, 0x7FFFFF }, low = { -0x800000, -0x800000, -0x800000, -0x800000 };
	for (int i = 0; i < 2 * FRAME; i += 4) {
		const Ints front = __builtin_convertvector(Words(bins + i), Ints);
		Ints rear = __builtin_convertvector(Words(bins + 4 * FRAME + i), Ints) + RearFeed(front);
		rear = rear > high ? high : rear;
		rear = rear < low ? low : rear;
		const Floats out = __builtin_convertvector(rear, Floats) * STEP;
		memcpy(speakers + 4 * FRAME + i, &out, sizeof out);
	}
}

void DirectSpeakers(const float * bins, float * speakers) {
	uint32_t words[SPEAKERS * FRAME];
	To24Scaled(bins, 0.5f, words, SPEAKERS * FRAME);
	Ints value[SPEAKERS * FRAME / 4];
	for (int i = 0; i < SPEAKERS * FRAME / 4; i++) {
		memcpy(&value[i], words + 4 * i, sizeof value[i]);
		value[i] = (value[i] << 8) >> 8;  // the sign of 24 bits
	}
	// bins 4 and 5 take bins 0 and 1: (front * REAR_FEED) >> 23, rounded down, added and saturated
	const int32_t * front = reinterpret_cast<const int32_t *>(value);
	int32_t * rear = reinterpret_cast<int32_t *>(value) + 4 * FRAME;
	for (int i = 0; i < 2 * FRAME; i += 2) {
		Ints2 f;
		memcpy(&f, front + i, sizeof f);
		Longs2 product = __builtin_convertvector(f, Longs2) * (int64_t)REAR_FEED;
		Ints2 fed = __builtin_convertvector(product >> 23, Ints2);
		Ints2 r;
		memcpy(&r, rear + i, sizeof r);
		r += fed;
		const Ints2 high = { 0x7FFFFF, 0x7FFFFF }, low = { -0x800000, -0x800000 };
		r = r > high ? high : r;
		r = r < low ? low : r;
		memcpy(rear + i, &r, sizeof r);
	}
	for (int i = 0; i < SPEAKERS * FRAME / 4; i++) {
		Floats out = __builtin_convertvector(value[i], Floats) * STEP;
		memcpy(speakers + 4 * i, &out, sizeof out);
	}
}

void EffectsPath::ImageLoaded() {
	written_ = false;
	engine_ = false;
	quiet_ = 0;
}

EffectsPath::Reason EffectsPath::Needed(const float * bins, const GpEngine & gp, uint32_t reverbGainsWord,
	uint32_t written, int & bin) {
	if (written_) return PARAMETERS;
	for (bin = SPEAKERS; bin < BINS; bin++)
		if (bin != SEND_BIN && (written >> bin & 1) && Sounds(bins + bin * FRAME)) return OTHER_BIN;
	if (!reverbGainsWord || !(written >> SEND_BIN & 1) || !Sounds(bins + SEND_BIN * FRAME)) return NONE;
	for (uint32_t i = 0; i < 6; i++)  // four reflections', the short and the long reverb's
		if (gp.x[GpEngine::XIndex(reverbGainsWord + i)]) return SEND;
	return NONE;
}

void EffectsPath::Say(Reason reason, int bin, int room) {
	if (said_[reason]) return;
	said_[reason] = true;
	pending_ = true;
	switch (reason) {
	case SEND:
		snprintf(line_, sizeof line_,
			"sound: effects engine: the listener's reverb is on (SetI3DL2Listener, room %d) and a 3D sound sends to it", room);
		break;
	case OTHER_BIN:
		snprintf(line_, sizeof line_,
			"sound: effects engine: sound on mix bin %d (a buffer's mix bins: SetMixBins or CreateSoundBuffer)", bin);
		break;
	default:
		snprintf(line_, sizeof line_,
			"sound: effects engine from here on: the game wrote an effect's parameters (SetEffectData)");
		break;
	}
}

bool EffectsPath::Direct(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines,
	int room, uint32_t written, bool inRegisters) {
	if (mode_ == EffectsMode::Engine) return false;
	if (mode_ == EffectsMode::Auto) {
		int bin = 0;
		Reason reason = Needed(bins, gp, reverbGainsWord, written, bin);
		if (reason != NONE) {
			if (!engine_ && gp.scratch.size() > delayLines)
				memset(gp.scratch.data() + delayLines, 0, gp.scratch.size() - delayLines);
			engine_ = true;
			Say(reason, bin, room);
		}
		frameQuiet_ = reason == NONE;
		if (engine_) return false;
	}
	if (inRegisters)
		DirectSpeakersInRegisters(bins, speakers);
	else
		DirectSpeakers(bins, speakers);
	directFrames_++;
	return true;
}

void EffectsPath::EngineRan(const float * bins, const float * speakers) {
	if (mode_ != EffectsMode::Auto) return;
	bool same = frameQuiet_;
	if (same) {
		float direct[SPEAKERS * FRAME];
		DirectSpeakers(bins, direct);
		for (int i = 0; i < SPEAKERS * FRAME; i++)
			if (!(fabsf(speakers[i] - direct[i]) <= SAME)) same = false;
	}
	quiet_ = same ? quiet_ + 1 : 0;
	if (quiet_ < QUIET_FRAMES) return;
	engine_ = false;
	quiet_ = 0;
	if (saidBack_) return;
	saidBack_ = true;
	pending_ = true;
	snprintf(line_, sizeof line_, "sound: effects direct again (the engine's output had been the same for half a second)");
}

const char * EffectsPath::Message() {
	if (!pending_) return nullptr;
	pending_ = false;
	return line_;
}

}  // namespace jet2audio
