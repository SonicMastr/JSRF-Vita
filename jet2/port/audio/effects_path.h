// What becomes of a frame's mix bins: the direct path or the effects engine.
//
// With the reverb off and only the speaker bins and the reverb's send carrying sound, the game's effects image does
// nothing but pass the six speaker bins and add each front, times 4194000 / 2^23, to the rear on its side. That was
// measured on the image with the engine, and tests/audio/test_direct_image.cpp holds it to the engine bit for bit. The
// direct path computes just that, a few hundred cycles where the engine takes over a millisecond on the Vita.
//
// The engine runs whenever the state leaves that: sound on any other bin (a voice routed to an effect's send, or the
// ears' bins of the console's 3D path), the reverb on while something sends to it, or an effect's parameters written by
// the game. It hands back to the direct path once its output has been the direct path's for QUIET_FRAMES with nothing
// that needs it, so that every tail has died away.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "gp_engine.h"

namespace jet2audio {

enum class EffectsMode { Auto, Engine, Direct };  // --sound-effects

constexpr int32_t REAR_FEED = 4194000;  // the image's front to rear gain, in 2^-23

// The six speaker bins (6 x 32 samples) of the 32 mix bins (32 x 32), as the engine leaves them with the reverb off
// and nothing on the effects' sends: through the processor's 24 bits, saturated.
void DirectSpeakers(const float * bins, float * speakers);
// The same bit for bit, with no way through memory: the bins are rounded to 24 bits as floats (JET2_M33_MIX_DIRECT).
void DirectSpeakersInRegisters(const float * bins, float * speakers);

constexpr uint32_t EVERY_BIN = 0xFFFFFFFF;

class EffectsPath {
public:
	// Half a second of frames: longer than the gaps in any of the image's echoes (the longest line between two taps
	// measured was 4096 samples, 128 frames) and than the reverb's longest delay before its first reflection (0.3 s).
	static constexpr int QUIET_FRAMES = 750;

	explicit EffectsPath(EffectsMode mode = EffectsMode::Auto) : mode_(mode) {}
	void SetMode(EffectsMode mode) { mode_ = mode; }
	void ImageLoaded();                            // a new image: its lines are empty and its parameters its own
	void EffectDataWritten() { written_ = true; }  // the game's SetEffectData; any thread

	// The frame's speakers by the direct path, or false: run the engine, then call EngineRan. reverbGainsWord is the
	// processor's X address of the reverb's six output gains (0: no reverb); delayLines where the effects' delay lines
	// begin in its scratch memory, which are cleared when the engine takes over again (what they hold is from before
	// the direct frames); room the listener's room level, for the log. written has a bit for every bin that may hold
	// anything but zeros, so that the others need no look; inRegisters chooses DirectSpeakersInRegisters.
	bool Direct(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines, int room,
		uint32_t written = EVERY_BIN, bool inRegisters = false);
	void EngineRan(const float * bins, const float * speakers);

	const char * Message();  // a line for the log, or nullptr: each reason for the engine once, and the first return
	uint64_t DirectFrames() const { return directFrames_; }

private:
	enum Reason { NONE, SEND, OTHER_BIN, PARAMETERS, REASONS };

	Reason Needed(const float * bins, const GpEngine & gp, uint32_t reverbGainsWord, uint32_t written, int & bin);
	void Say(Reason reason, int bin, int room);

	EffectsMode mode_;
	std::atomic<bool> written_{ false };
	bool engine_ = false;         // the engine has the frames
	bool frameQuiet_ = false;     // this frame needs it for nothing but what is left in it
	int quiet_ = 0;               // such frames in a row that came out as the direct path's
	uint64_t directFrames_ = 0;
	bool said_[REASONS] = {}, saidBack_ = false, pending_ = false;
	char line_[200] = {};
};

}  // namespace jet2audio
