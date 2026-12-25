// How the game's DirectSound calls reach the mixer without waiting for it: link_patches.py edits Jet2's host/sound.cpp
// to use this.
//
// host/sound.cpp kept one lock, which the mixer held while it mixed each voice and the game took for every sound call:
// the game thread parked about 11 times a frame on it (Razor, the market of Dogenzaka Hill). Now each buffer is two:
//
//   the buffer   the game's, as before: its calls change it under the game's lock, which the mixer never takes
//   its twin     the mixer's (Buffer::jet2_twin), what MixVoice runs on; the game makes it at the buffer's first play
//                and deletes it, and does nothing else with it
//   the order    at the end of a call that changes what the mixer reads, the game leaves one (Buffer::jet2_link): the
//                voice's settings as they are now, and counts of the plays, starts and seeks there have been. It is
//                written and taken under the post lock, which is held to copy a few dozen words, never while mixing
//   the answers  after each mix of a voice the mixer publishes its play cursor, and that it ran out; the game reads
//                them without a lock
//
// The mix lock (host/sound.cpp's s_lock) is left to the calls that must stop the mixer: a new or released buffer and
// new sample data. A mixer takes an order at the start of a voice's mix, so a voice's mix sees the whole of a call or
// none of it, the calls in the order the game made them, and never a play or a stop lost: only the counts decide what
// starts, and a play made while the voice ran out in a mix starts it again, as if it had come after.
//
// Buffer is Jet2's struct with these fields added by the patches; the templates name its members.
#pragma once
#include <stdint.h>
#include <string.h>

#include <atomic>

namespace jet2audio {

// Counts what can give the mixer something to do that it did not have: an order left, or a change of the list of
// buffers or of a buffer's samples (made with the mix lock held). While it stands still, only the voices that already
// play need a look (awake_voices.h).
inline std::atomic<uint32_t> g_voicesChanged{0};

inline void VoicesChanged() { g_voicesChanged.fetch_add(1, std::memory_order_release); }

// The game's counts, on its buffer (under the game's lock).
struct VoiceGame {
	uint32_t plays = 0;    // every Play
	uint32_t starts = 0;   // the Plays of a voice that was not playing: it starts afresh
	uint32_t seeks = 0;    // every move of the play cursor by the game
};

// What the twin has taken of them (the mixer's own).
struct VoiceTaken {
	uint32_t plays = 0, starts = 0, seeks = 0;
	uint32_t endedPlays = 0;             // the plays when it last ran out
	bool ranOut = false;                 // it ran out since it last started
};

// What the mixer reads of a voice's settings, as they are after the game's last call.
template <class Pair>
struct VoiceRegisters {
	uint8_t * data = nullptr;
	uint32_t bytes = 0, loopStart = 0, loopLength = 0;
	bool looping = false;
	uint16_t volumeRegisters[8] = {};
	int32_t pitchRegister = 0;
	float where[3] = {};
	int32_t directIir = 0, reverbIir = 0;
	uint8_t mixBins[8] = {};
	uint32_t mixBinCount = 0;
	// for jsrf.ini's xboxdsp=1, where a 3D sound goes the way it did on the Xbox: its direction's two filters, at the
	// game's last commit (as mode3D is)
	Pair filterPair{};
	float azimuth = 0;
	uint32_t mode = 0;
};

template <class Pair>
struct VoiceOrder {
	VoiceRegisters<Pair> registers;
	bool playing = false;
	uint32_t plays = 0, starts = 0, seeks = 0;
	long long seekTo = 0;   // the play cursor of the last seek
};

constexpr uint32_t NEVER_ENDED = 0xFFFFFFFF;

template <class Pair>
struct VoiceLink {
	// First what the mixer reads of every buffer of the game in every block, in one line of the cache with what the
	// patches put before it: a voice with no new order that is not sounding costs it no more.
	std::atomic<uint32_t> version{0};       // counts the orders; changed under the post lock
	uint32_t taken = 0;                     // the mixer's: the version of the last order it took
	bool sounding = false;                  // the mixer's: its twin plays
	// The mixer's: the play cursor in frames and the seeks it had taken. The cursor is stored first and the seeks with
	// release, so that whoever reads the latest seeks reads a cursor at least as late (two words: a 64-bit atomic is a
	// call of libatomic on the Vita).
	std::atomic<uint32_t> cursor{0};
	std::atomic<uint32_t> seeks{0};
	std::atomic<uint32_t> endedPlays{NEVER_ENDED};   // the mixer's: the plays it had taken when the voice last ran out
	VoiceOrder<Pair> order;                 // under the post lock
};

// ---------------------------------------------------------------- the game's side, under the game's lock

// The twin of a buffer, made at its first play (a twin is some 7 KB, and much of a sound bank is never played): what
// never changes is its own, the rest comes with the first order.
template <class Buffer>
Buffer * NewTwin(const Buffer & b) {
	Buffer * twin = new Buffer();
	twin->flags = b.flags;
	twin->tag = b.tag;
	twin->channels = b.channels;
	twin->bits = b.bits;
	twin->rate = b.rate;
	return twin;
}

// Leaves the order of what b is now. The post lock held.
template <class Buffer>
void WriteOrder(Buffer & b) {
	auto & order = b.jet2_link.order;
	auto & r = order.registers;
	r.data = b.data;
	r.bytes = b.bytes;
	r.loopStart = b.loopStart;
	r.loopLength = b.loopLength;
	r.looping = b.looping;
	memcpy(r.volumeRegisters, b.volumeRegisters, sizeof r.volumeRegisters);
	r.pitchRegister = b.pitchRegister;
	memcpy(r.where, b.where, sizeof r.where);
	r.directIir = b.directIir;
	r.reverbIir = b.reverbIir;
	memcpy(r.mixBins, b.mixBins, sizeof r.mixBins);
	r.mixBinCount = b.mixBinCount;
	r.filterPair = b.filterPair;
	r.azimuth = b.azimuth;
	r.mode = b.mode3D;
	order.playing = b.playing;
	order.plays = b.jet2_game.plays;
	order.starts = b.jet2_game.starts;
	order.seeks = b.jet2_game.seeks;
	order.seekTo = b.cursor;
	b.jet2_link.version.store(b.jet2_link.version.load(std::memory_order_relaxed) + 1, std::memory_order_release);
	VoicesChanged();   // after the version: whoever reads this count reads the order
}

// Whether the voice plays, as the game sees it: it was not stopped, and it has not run out since the last Play.
template <class Buffer>
bool Playing(const Buffer & b) {
	return b.playing && b.jet2_link.endedPlays.load(std::memory_order_acquire) != b.jet2_game.plays;
}

// The play cursor in frames, as the game sees it: where its own last seek put it until the mixer has taken it.
template <class Buffer>
long long Cursor(const Buffer & b) {
	// the game counts the seeks, so none can be later than its latest
	if (b.jet2_link.seeks.load(std::memory_order_acquire) != b.jet2_game.seeks) return b.cursor;
	return b.jet2_link.cursor.load(std::memory_order_relaxed);
}

// A Play; started when the voice was not playing.
template <class Buffer>
void Played(Buffer & b, bool started) {
	b.jet2_game.plays++;
	if (started) b.jet2_game.starts++;
}

// The game moved the play cursor (b.cursor holds where).
template <class Buffer>
void Sought(Buffer & b) {
	b.jet2_game.seeks++;
}

// ---------------------------------------------------------------- the mixer's side

// Whether the game has left an order the twin has not taken. No lock.
template <class Buffer>
bool NewOrder(const Buffer & b) {
	return b.jet2_link.version.load(std::memory_order_acquire) != b.jet2_link.taken;
}

// Whether the mixer has anything to do with the voice: an order to take, or a twin that plays. Else the twin is not read.
template <class Buffer>
bool Due(const Buffer & b) {
	return NewOrder(b) || b.jet2_link.sounding;
}

// The start of a voice as Play makes it: empty filters, and the resampler primed from the cursor again.
template <class Buffer>
void StartVoice(Buffer & v) {
	v.primed = false;
	v.gainsSet = false;
	v.directState = v.reverbState = 0.0f;
	v.place.generation = 0;
	memset(v.hrtfHistory, 0, sizeof v.hrtfHistory);
	v.hrtfLoaded = false;
}

// The last order into the twin. The post lock held, and the mix lock.
template <class Buffer>
void TakeOrder(Buffer & b, Buffer & v) {
	const auto & order = b.jet2_link.order;
	const auto & r = order.registers;
	VoiceTaken & taken = v.jet2_taken;
	b.jet2_link.taken = b.jet2_link.version.load(std::memory_order_relaxed);

	v.data = r.data;
	v.bytes = r.bytes;
	v.loopStart = r.loopStart;
	v.loopLength = r.loopLength;
	v.looping = r.looping;
	memcpy(v.volumeRegisters, r.volumeRegisters, sizeof v.volumeRegisters);
	v.pitchRegister = r.pitchRegister;
	memcpy(v.where, r.where, sizeof v.where);
	v.directIir = r.directIir;
	v.reverbIir = r.reverbIir;
	memcpy(v.mixBins, r.mixBins, sizeof v.mixBins);
	v.mixBinCount = r.mixBinCount;
	v.filterPair = r.filterPair;
	v.azimuth = r.azimuth;
	v.params3D.mode = r.mode;

	if (order.seeks != taken.seeks) {
		v.cursor = order.seekTo;
		v.fraction = 0.0;
		v.primed = false;
		taken.seeks = order.seeks;
	}
	// A start: the game played a stopped voice, or it played one that the mix in flight then ran out.
	const bool startAsked = order.starts != taken.starts || (taken.ranOut && order.plays != taken.endedPlays);
	if (order.playing && startAsked) {
		StartVoice(v);
		taken.ranOut = false;
	}
	taken.starts = order.starts;
	taken.plays = order.plays;
	v.playing = order.playing && !(taken.ranOut && order.plays == taken.endedPlays);
	b.jet2_link.sounding = v.playing;
}

// After a mix of the twin: where it is, and whether it ran out in it (MixVoice leaves playing false then).
template <class Buffer>
void Publish(Buffer & b, Buffer & v) {
	b.jet2_link.cursor.store(static_cast<uint32_t>(v.cursor), std::memory_order_relaxed);
	b.jet2_link.seeks.store(v.jet2_taken.seeks, std::memory_order_release);
	b.jet2_link.sounding = v.playing;
	if (v.playing) return;
	v.jet2_taken.ranOut = true;
	v.jet2_taken.endedPlays = v.jet2_taken.plays;
	b.jet2_link.endedPlays.store(v.jet2_taken.plays, std::memory_order_release);
}

}  // namespace jet2audio
