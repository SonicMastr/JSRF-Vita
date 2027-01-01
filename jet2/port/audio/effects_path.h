// What becomes of a frame's mix bins: the direct path, the reverb alone, or the whole effects program.
//
// With the reverb off and only the speaker bins and the reverb's send carrying sound, the game's effects image does
// nothing but pass the six speaker bins and add each front, times 4194000 / 2^23, to the rear on its side. That was
// measured on the image with the engine, and tests/audio/test_direct_image.cpp holds it to the engine bit for bit. The
// direct path computes just that, a few hundred cycles where the engine takes over a millisecond on the Vita.
//
// With the listener's reverb on (the sewer stages) and a sound sent to it, only the reverb runs: effect 0 on the engine,
// the stages that carry its output to the speakers natively, then the direct matrix (reverb_stages.h). Of the known image
// the reverb is native code too (reverb_effect.h): 0.1 ms a frame on the Vita where the whole program takes 1.5. It runs
// as long as the reverb's output gains are open, for its memory keeps ringing: the truncating arithmetic
// never takes it to 0 (it ends in a cycle of 0 and -1). Once the listener is back to no reverb its outputs are exactly 0,
// the send is cut, and it runs on until its delay lines are within one step of 0 (a few seconds), then the direct path
// takes over. Test: tests/audio/test_reverb_image.cpp.
//
// The whole program runs whenever the state leaves that: sound on any other bin (a voice routed to an effect's send, or
// the ears' bins of the console's 3D path), or an effect's parameters written by the game. It hands back once its output
// has been the direct path's for QUIET_FRAMES with nothing that needs it, so that every tail has died away.
//
// Anything on the engine costs several times the direct path, and a mixer that is late leaves holes in everything that
// plays. So when little sound is queued for the output (Queued), such frames go the direct path for a second or more:
// without echoes, without what plays on other bins, and without holes.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <vector>

#include "gp_engine.h"
#include "reverb_stages.h"

namespace jet2audio {

enum class EffectsMode { Auto, Engine, Direct };  // --sound-effects

constexpr int32_t REAR_FEED = 4194000;  // the image's front to rear gain, in 2^-23

// The six speaker bins (6 x 32 samples) of the 32 mix bins (32 x 32), as the engine leaves them with the reverb off
// and nothing on the effects' sends: through the processor's 24 bits, saturated.
void DirectSpeakers(const float * bins, float * speakers);
// The same from the processor's words (32 x 6 of them, from bin 0 on).
void DirectSpeakersFromWords(const uint32_t * words, float * speakers);
// The same bit for bit, with no way through memory: the bins are rounded to 24 bits as floats.
void DirectSpeakersInRegisters(const float * bins, float * speakers);

constexpr uint32_t EVERY_BIN = 0xFFFFFFFF;

class EffectsPath {
public:
	// Half a second of frames: longer than the gaps in any of the image's echoes (the longest line between two taps
	// measured was 4096 samples, 128 frames) and than the reverb's longest delay before its first reflection (0.3 s).
	static constexpr int QUIET_FRAMES = 750;
	// After its set-up and after each change of the listener the reverb ramps some of its delays and gains to their values
	// for about 320 frames (measured on the image), so it runs that long, heard or not.
	static constexpr int SETTLE_FRAMES = 400;
	// While the reverb rings out after the listener has left it: how often its delay lines are looked through.
	static constexpr int SCAN_PERIOD = 32;
	// Effects on the engine give way when fewer of the mixer's blocks of 10 ms than this are queued: the mixer keeps 6, the
	// output takes 2.1 at a time (1024 samples), and what is left then is enough for one more take.
	static constexpr int ENOUGH_BLOCKS = 3;
	// For how many frames (1500 a second), and after how many without trouble it is so few again: each time that comes
	// sooner takes twice as long, up to DRY_LIMIT, or the echoes would be heard going on and off.
	static constexpr int DRY_FRAMES = 1500, DRY_LIMIT = 64 * DRY_FRAMES, WELL_FRAMES = 10 * DRY_FRAMES;

	explicit EffectsPath(EffectsMode mode = EffectsMode::Auto) : mode_(mode) { lines_.reserve(16); }
	void SetMode(EffectsMode mode) { mode_ = mode; }
	void ImageLoaded();                            // a new image: its lines are empty and its parameters its own
	void ImageLoaded(const ReverbChain & chain);   // the same, the reverb able to run alone when the chain is usable
	void EffectDataWritten() { written_ = true; }  // the game's SetEffectData; any thread

	void Queued(int blocks) { hurry_ = blocks < ENOUGH_BLOCKS; }   // before each block: those queued and not yet played

	// The frame's speakers without the whole effects program (the direct path, or the reverb alone), or false: run it,
	// then call EngineRan. reverbGainsWord is the processor's X address of the reverb's six output gains (0: no reverb);
	// delayLines where the effects' delay lines begin in its scratch memory, which are cleared when the processor takes
	// over from a direct path (what they hold is from before it); room the listener's room level, for the log. written
	// has a bit for every bin that may hold anything but zeros, so that the others need no look.
	bool Shortcut(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines, int room,
		uint32_t written = EVERY_BIN);
	void EngineRan(const float * bins, const float * speakers);

	// A line for the log, or nullptr: each change of path once, and each time the effects give way.
	const char * Message();
	uint64_t DirectFrames() const { return directFrames_; }
	uint64_t ReverbFrames() const { return reverbFrames_; }  // frames of the reverb alone
	uint64_t DryFrames() const { return dryFrames_; }        // frames whose effects gave way
	bool ReverbHolds() const { return holds_; }              // its memory may hold more than silence

private:
	enum Reason { NONE, SEND, OTHER_BIN, PARAMETERS, ALONE, SILENT_AGAIN, BACK, REASONS };

	Reason Needed(const float * bins, const GpEngine & gp, uint32_t reverbGainsWord, uint32_t written, int & bin);
	bool RunAlone(const float * bins, float * speakers, GpEngine & gp, bool gainsOpen);
	void TakeProcessor(GpEngine & gp, size_t delayLines);
	bool SettledAlone(const GpEngine & gp);
	bool Native(const GpEngine & gp) const;        // the reverb's next frame is native code
	void GiveWay();
	void Say(Reason reason, int bin, int room);

	EffectsMode mode_;
	std::atomic<bool> written_{ false };
	ReverbChain chain_;
	enum { UNSEEN, UNUSABLE, ON_ENGINE, NATIVE } reverb_ = UNSEEN;   // how the image's reverb can run alone
	std::vector<ScratchLine> lines_;  // the reverb's delay lines, seen while it ran alone
	bool engine_ = false;         // the whole program has the frames
	bool holds_ = false;          // the reverb has been sent sound and not been seen silent since
	bool frameQuiet_ = false;     // this frame needs the program for nothing but what is left in it
	int quiet_ = 0;               // such frames in a row that came out as the direct path's
	int scanWait_ = 0, settle_ = 0;
	bool hurry_ = false;          // little sound is queued
	bool stale_ = false;          // the processor was left in the middle of its echoes
	int dry_ = 0, dryFor_ = 0;    // frames the effects still give way for, and for how many they did the last time
	int well_ = 0;                // frames since then
	uint64_t directFrames_ = 0, reverbFrames_ = 0, dryFrames_ = 0;
	bool said_[REASONS] = {}, pending_ = false;
	char line_[200] = {};
};

}  // namespace jet2audio
