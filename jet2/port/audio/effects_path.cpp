// The direct path, and the choice between it, the reverb alone and the whole program (effects_path.h).
#include "effects_path.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mixer_math.h"
#include "reverb_effect.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace jet2audio {
namespace {

constexpr int FRAME = 32, BINS = 32, SPEAKERS = 6, SEND_BIN = 10;
constexpr uint32_t BINS_AT = 0x1400;              // the mix bins in X memory
constexpr uint64_t REVERB_BUDGET = 400000;        // instructions, as host/sound.cpp's FRAME_BUDGET
constexpr float STEP = 2.0f / 8388608.0f;  // one 24-bit step as a speaker sample (the bins go in halved)
constexpr float SILENCE = 1.0f / 8388608.0f;  // half a step of a halved bin: no more than this rounds to 0
// How far the engine's output may be from the direct path's and count as the same: -126 dB, room for the last bit of
// a filter that never comes to rest.
constexpr float SAME = 4 * STEP;

bool Sounds(const float * bin) {
	Ints any = { 0, 0, 0, 0 };
	for (int i = 0; i < FRAME; i += 4) {
		Floats v = LoadFloats(bin + i);
		any |= (v > SILENCE) | (v < -SILENCE);
	}
	return (any[0] | any[1] | any[2] | any[3]) != 0;
}

// Something goes to the reverb's send; written has a bit for every bin that may hold anything but zeros.
bool Sends(const float * bins, uint32_t written) { return (written >> SEND_BIN & 1) && Sounds(bins + SEND_BIN * FRAME); }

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
	DirectSpeakersFromWords(words, speakers);
}

void DirectSpeakersFromWords(const uint32_t * words, float * speakers) {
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
	chain_ = ReverbChain();
	reverb_ = UNSEEN;
	lines_.clear();
	engine_ = holds_ = stale_ = false;
	quiet_ = scanWait_ = settle_ = 0;
	dry_ = dryFor_ = well_ = 0;
}

void EffectsPath::ImageLoaded(const ReverbChain & chain) {
	ImageLoaded();
	chain_ = chain;
}

namespace {

bool GainsOpen(const GpEngine & gp, uint32_t reverbGainsWord) {
	if (!reverbGainsWord) return false;
	for (uint32_t i = 0; i < 6; i++)  // four reflections', the short and the long reverb's
		if (gp.x[GpEngine::XIndex(reverbGainsWord + i)]) return true;
	return false;
}

}  // namespace

EffectsPath::Reason EffectsPath::Needed(const float * bins, const GpEngine & gp, uint32_t reverbGainsWord,
	uint32_t written, int & bin) {
	if (written_) return PARAMETERS;
	for (bin = SPEAKERS; bin < BINS; bin++)
		if (bin != SEND_BIN && (written >> bin & 1) && Sounds(bins + bin * FRAME)) return OTHER_BIN;
	if (Sends(bins, written) && GainsOpen(gp, reverbGainsWord)) return SEND;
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
	case ALONE:
		snprintf(line_, sizeof line_,
			"sound: effects reverb only: the listener's reverb is on (SetI3DL2Listener, room %d) and a 3D sound sends to it",
			room);
		break;
	case OTHER_BIN:
		snprintf(line_, sizeof line_,
			"sound: effects engine: sound on mix bin %d (a buffer's mix bins: SetMixBins or CreateSoundBuffer)", bin);
		break;
	case PARAMETERS:
		snprintf(line_, sizeof line_,
			"sound: effects engine from here on: the game wrote an effect's parameters (SetEffectData)");
		break;
	case SILENT_AGAIN:
		snprintf(line_, sizeof line_, "sound: effects direct again (the reverb's delay lines are silent)");
		break;
	default:
		snprintf(line_, sizeof line_,
			"sound: effects engine no longer needed (its output had been the direct path's for half a second)");
		break;
	}
}

// The reverb can run alone this frame. The first time, when the program has set everything up, the image is looked at.
bool EffectsPath::SettledAlone(const GpEngine & gp) {
	if (reverb_ == UNUSABLE || !ProgramSettled(gp, chain_)) return false;
	if (reverb_ != UNSEEN) return true;
	if (ParametersWait(gp, chain_)) return false;   // the host's copy of the state has no addresses of blocks in it
	const EffectPlace & effect = chain_.effects[0];
	reverb_ = !StagesInPlace(gp, chain_) ? UNUSABLE
		: ReverbEffectKnown(gp, effect.codeAt, effect.codeWords, effect.stateWord) ? NATIVE : ON_ENGINE;
	return reverb_ != UNUSABLE;
}

bool EffectsPath::Native(const GpEngine & gp) const {
	return reverb_ == NATIVE && ReverbEffectRuns(gp, chain_.effects[0].stateWord);
}

// The processor has been idle: what its delay lines hold is from before.
void EffectsPath::TakeProcessor(GpEngine & gp, size_t delayLines) {
	if (!engine_ && !holds_ && gp.scratch.size() > delayLines)
		memset(gp.scratch.data() + delayLines, 0, gp.scratch.size() - delayLines);
	stale_ = false;
}

// The next frames are dry. The processor is left as it is: clearing its lines takes time, which is what there is none of.
void EffectsPath::GiveWay() {
	dryFor_ = !dryFor_ || well_ >= WELL_FRAMES ? DRY_FRAMES : dryFor_ >= DRY_LIMIT / 2 ? DRY_LIMIT : 2 * dryFor_;
	dry_ = dryFor_;
	well_ = 0;
	stale_ = true;
	engine_ = holds_ = false;
	quiet_ = 0;
	pending_ = true;
	snprintf(line_, sizeof line_, "sound: no effects for %d s: less than %d ms of sound were queued",
		dryFor_ / DRY_FRAMES, ENOUGH_BLOCKS * 10);
}

bool EffectsPath::RunAlone(const float * bins, float * speakers, GpEngine & gp, bool gainsOpen) {
	// every bin but the speakers' and the send is silent, or the whole program had the frame
	To24Scaled(bins, 0.5f, gp.x + BINS_AT, SPEAKERS * FRAME);
	memset(gp.x + BINS_AT + SPEAKERS * FRAME, 0, (BINS - SPEAKERS) * FRAME * sizeof gp.x[0]);
	// left by the listener, the reverb gets nothing more, so that its memory empties (its outputs are 0 meanwhile)
	if (gainsOpen) To24Scaled(bins + SEND_BIN * FRAME, 0.5f, gp.x + BINS_AT + SEND_BIN * FRAME, FRAME);
	if (!RunReverbAlone(gp, chain_, reverb_ == NATIVE, REVERB_BUDGET, lines_)) return false;
	DirectSpeakersFromWords(gp.x + BINS_AT, speakers);
	reverbFrames_++;
	if (gainsOpen) {
		scanWait_ = 0;
	} else if (holds_ && ++scanWait_ >= SCAN_PERIOD) {
		scanWait_ = 0;
		if (StagesQuiet(gp, chain_) && LinesQuiet(gp, lines_)) {
			holds_ = false;
			Say(SILENT_AGAIN, 0, 0);
		}
	}
	return true;
}

bool EffectsPath::Shortcut(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines,
	int room, uint32_t written) {
	if (mode_ == EffectsMode::Engine) return false;
	if (mode_ == EffectsMode::Auto) {
		int bin = 0;
		Reason reason = dry_ ? NONE : Needed(bins, gp, reverbGainsWord, written, bin);
		const bool alone = reverb_ != UNUSABLE && ChainUsable(chain_, reverbGainsWord);
		const bool changed = alone && ParametersWait(gp, chain_);
		// on the engine, new parameters are for the whole program
		const bool settled = alone && SettledAlone(gp) && (!changed || Native(gp));
		const bool effects = reason != NONE || engine_ || holds_ || settle_ > 0 || (alone && !settled);
		// as native code the reverb is cheap enough to stay
		const bool cheap = settled && Native(gp) && !engine_ && (reason == NONE || reason == SEND);
		if (!dry_ && hurry_ && effects && !cheap) GiveWay();
		if (dry_) {
			dry_--;
			dryFrames_++;
			DirectSpeakersInRegisters(bins, speakers);
			return true;
		}
		if (well_ < WELL_FRAMES) well_++;
		if (stale_) TakeProcessor(gp, delayLines);
		if (reason == OTHER_BIN || reason == PARAMETERS || (reason == SEND && !alone)) {
			TakeProcessor(gp, delayLines);
			engine_ = true;
			Say(reason, bin, room);
		} else if (reason == SEND && !engine_) {
			TakeProcessor(gp, delayLines);
			Say(ALONE, bin, room);
			holds_ = true;
		}
		// whatever goes into the reverb stays there until it has rung out, the gains open or not
		if (engine_ && Sends(bins, written)) holds_ = true;
		frameQuiet_ = reason == NONE;
		if (engine_) return false;
		// The first frame of an image goes to the whole program, which sets the reverb up.
		if (alone && (changed || !settled)) settle_ = SETTLE_FRAMES;
		if (alone && !settled) return false;
		if (alone && (holds_ || settle_ > 0)) {
			if (settle_ > 0) settle_--;
			return RunAlone(bins, speakers, gp, GainsOpen(gp, reverbGainsWord));
		}
		holds_ = false;
	}
	DirectSpeakersInRegisters(bins, speakers);
	directFrames_++;
	return true;
}

void EffectsPath::EngineRan(const float * bins, const float * speakers) {
	if (mode_ != EffectsMode::Auto || !engine_) return;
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
	Say(BACK, 0, 0);
}

const char * EffectsPath::Message() {
	if (!pending_) return nullptr;
	pending_ = false;
	return line_;
}

}  // namespace jet2audio
