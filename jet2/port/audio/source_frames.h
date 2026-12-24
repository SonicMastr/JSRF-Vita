// A voice's source frames into the resampler's history, as many as a mix block needs in one go.
//
// Jet2's Take (host/sound.cpp) fetches one frame: it looks at the loop, the end of the buffer and the format, and stores
// into the ring. Here the loop's end, the buffer's end, the end of an ADPCM block and the ring's end bound runs, and a
// run is converted four frames at a time. The values are the same: a 16-bit or 8-bit sample times a power of two is
// exact as a float. The history ring is HISTORY frames with the first HISTORY_MIRROR of them a second time behind it, so
// that a kernel reads its window in place from any start (sinc_frame.h). Jet2's Take writes the copy too (PutFrame), so
// the two ways may take turns on a voice. A mono voice's history[1] is never read, and not written here.
#pragma once
#include <stdint.h>
#include <string.h>

#include "mixer_math.h"

namespace jet2audio {

constexpr int HISTORY_FRAMES = 512;    // host/sound.cpp's HISTORY, a power of two
constexpr int HISTORY_MIRROR = 128;    // at least the longest kernel's taps: 96, a step of four (KernelFor)
constexpr uint16_t XBOX_ADPCM_TAG = 0x0069;   // host/sound.cpp's XBOX_ADPCM
constexpr int ADPCM_BLOCK_FRAMES = 64;

// One frame into the ring and its copy, as Jet2's Take puts it.
template <class History>
inline void PutFrame(History & history, long long taken, float left, float right) {
	const unsigned at = static_cast<unsigned>(taken) & (HISTORY_FRAMES - 1);
	history[0][at] = left;
	history[1][at] = right;
	if (at < HISTORY_MIRROR) {
		history[0][HISTORY_FRAMES + at] = left;
		history[1][HISTORY_FRAMES + at] = right;
	}
}

typedef int16_t Shorts __attribute__((vector_size(8)));

// count frames of 16-bit samples, `stride` samples from one frame to the next; right is null for a mono voice.
inline void FromShorts(const int16_t * source, unsigned stride, float * left, float * right, unsigned count) {
	const float scale = 1.0f / 32768.0f;
	unsigned i = 0;
	if (stride == 1) {
		for (; i + 4 <= count; i += 4) {
			Shorts in;
			memcpy(&in, source + i, sizeof in);
			const Floats v = __builtin_convertvector(__builtin_convertvector(in, Ints), Floats) * scale;
			memcpy(left + i, &v, sizeof v);
		}
	} else if (stride == 2 && right) {
		for (; i + 4 <= count; i += 4) {
			Ints pairs;   // a frame in each: the left sample in the low half, the right one in the high half
			memcpy(&pairs, source + 2 * i, sizeof pairs);
			const Floats l = __builtin_convertvector((pairs << 16) >> 16, Floats) * scale;
			const Floats r = __builtin_convertvector(pairs >> 16, Floats) * scale;
			memcpy(left + i, &l, sizeof l);
			memcpy(right + i, &r, sizeof r);
		}
	}
	for (; i < count; i++) {
		left[i] = source[i * stride] * scale;
		if (right) right[i] = source[i * stride + (stride > 1)] * scale;
	}
}

// count frames of 8-bit samples, around 128.
inline void FromBytes(const uint8_t * source, unsigned stride, float * left, float * right, unsigned count) {
	const float scale = 1.0f / 128.0f;
	for (unsigned i = 0; i < count; i++) {
		left[i] = (source[i * stride] - 128) * scale;
		if (right) right[i] = (source[i * stride + (stride > 1)] - 128) * scale;
	}
}

// count frames of the buffer from `frame`, all inside its data, converted to left and right (right null for mono).
// decode(b, block) is host/sound.cpp's DecodeBlock, which fills b.decoded and sets b.block.
template <class Buffer, class Decode>
void Convert(Buffer & b, long long frame, float * left, float * right, unsigned count, Decode decode) {
	if (b.tag == XBOX_ADPCM_TAG) {
		while (count) {
			const long long block = frame / ADPCM_BLOCK_FRAMES;
			if (block != b.block) decode(b, block);
			const unsigned from = static_cast<unsigned>(frame) % ADPCM_BLOCK_FRAMES;
			unsigned run = ADPCM_BLOCK_FRAMES - from;
			if (run > count) run = count;
			FromShorts(&b.decoded[from][0], 2, left, right, run);
			frame += run;
			count -= run;
			left += run;
			if (right) right += run;
		}
		return;
	}
	const size_t first = static_cast<size_t>(frame) * b.channels;
	if (b.bits == 16)
		FromShorts(reinterpret_cast<const int16_t *>(b.data) + first, b.channels, left, right, count);
	else
		FromBytes(b.data + first, b.channels, left, right, count);
}

// The history from `taken` for count frames: what `write` gives for each piece of the ring (at most two), then the
// copy of what fell on the ring's first HISTORY_MIRROR frames.
template <class Buffer, class Write>
void IntoHistory(Buffer & b, unsigned count, bool mono, Write write) {
	while (count) {
		const unsigned at = static_cast<unsigned>(b.taken) & (HISTORY_FRAMES - 1);
		unsigned run = HISTORY_FRAMES - at;
		if (run > count) run = count;
		float * left = b.history[0] + at;
		float * right = mono ? nullptr : b.history[1] + at;
		write(left, right, run);
		if (at < HISTORY_MIRROR) {
			const unsigned copy = (at + run > HISTORY_MIRROR ? HISTORY_MIRROR - at : run) * sizeof(float);
			memcpy(left + HISTORY_FRAMES, left, copy);
			if (right) memcpy(right + HISTORY_FRAMES, right, copy);
		}
		b.taken += run;
		count -= run;
	}
}

// The next `count` frames of the buffer into the history, as count calls of Jet2's Take would put them there. region is
// host/sound.cpp's Region (total, loopStart, loopEnd, looping).
template <class Buffer, class Region, class Decode>
void TakeFrames(Buffer & b, const Region & region, long long count, Decode decode) {
	const bool mono = b.channels == 1;
	while (count > 0) {
		if (region.looping && b.ahead >= region.loopEnd)
			b.ahead = region.loopStart + (b.ahead - region.loopEnd) % (region.loopEnd - region.loopStart);
		long long run = count;
		const long long end = region.looping ? region.loopEnd : region.total;
		if (b.ahead >= 0 && b.ahead < end) {
			if (run > end - b.ahead) run = end - b.ahead;
			long long frame = b.ahead;
			IntoHistory(b, static_cast<unsigned>(run), mono, [&](float * left, float * right, unsigned n) {
				Convert(b, frame, left, right, n, decode);
				frame += n;
			});
		} else {   // before the buffer's start or past its end: silence
			if (b.ahead < 0 && run > -b.ahead) run = -b.ahead;
			IntoHistory(b, static_cast<unsigned>(run), mono, [](float * left, float * right, unsigned n) {
				memset(left, 0, n * sizeof(float));
				if (right) memset(right, 0, n * sizeof(float));
			});
		}
		b.ahead += run;
		count -= run;
	}
}

}  // namespace jet2audio
