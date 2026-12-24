// A voice's 32 output samples of a mix block through its resampler's kernel at once, in place of Jet2's loop of one
// sample (host/sound.cpp's MixVoice): the positions in fixed point (voice_position.h), the source frames the whole block
// needs taken first (source_frames.h), then the kernel's dot products with the weights, the frames and the sums in
// vector registers.
//
// A sample is the sum of h[t] * (now[t] + (next[t] - now[t]) * between) over the taps, where now and next are the two
// rows of the kernel about the position. Here the sum over h[t] * now[t] and the one over h[t] * next[t] are made apart
// and joined at the end: the same value but for the last bits of the float, with no weight made on the way.
#pragma once
#include <stdint.h>

#include "mixer_math.h"
#include "source_frames.h"
#include "voice_position.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace jet2audio {

// Which of the block's samples a voice needs made.
enum class Made {
	All,
	Last,   // the voice is not heard, but a filter keeps the last sample: only it is made
	None,   // the voice is not heard: its position moves and its history fills, nothing is made
};

// Whether nothing of the voice is heard in this block or ramps down in it: every slot's volume register is silence
// (Attenuation is 0 from 0xFFF on) and every gain the mixer keeps of it is 0.
template <class Buffer>
bool Silent(const Buffer & b) {
	for (unsigned slot = 0; slot < b.mixBinCount && slot < 8; slot++)
		if (b.volumeRegisters[slot] < 0xFFF) return false;
	if (b.gainsSet)
		for (int slot = 0; slot < 8; slot++)
			if (b.gains[slot] != 0.0f) return false;
	return true;
}

// What must be made of a voice: everything, or for a silent one what its state needs. A 3D voice's low pass filters
// remember their input: with both coefficients 0 that is the last sample alone, else every sample. The console's path
// (xbox) keeps a delay line of every sample.
template <class Buffer>
Made Wanted(const Buffer & b, bool spatial, bool xbox) {
	if (!Silent(b)) return Made::All;
	if (!spatial) return Made::None;
	return !xbox && b.directIir == 0 && b.reverbIir == 0 ? Made::Last : Made::All;
}

typedef float Pair __attribute__((vector_size(8)));

// The two sums of one output, {over h[t] * now[t], over h[t] * next[t]}, where next = now + taps is the row after
// now in the table. taps is a multiple of four. Not inlined: clang interleaves several outputs' chains when it is,
// and runs out of vector registers; alone, its loop is eight taps in six loads and four multiply-adds.
__attribute__((noinline)) inline Pair Dots(const float * h, const float * now, int taps) {
	const float * next = now + taps;
	Floats a0 = { 0, 0, 0, 0 }, a1 = a0, b0 = a0, b1 = a0;
	int t = 0;
	for (; t + 8 <= taps; t += 8) {
		const Floats v0 = LoadFloats(h + t), v1 = LoadFloats(h + t + 4);
		a0 += v0 * LoadFloats(now + t);
		b0 += v0 * LoadFloats(next + t);
		a1 += v1 * LoadFloats(now + t + 4);
		b1 += v1 * LoadFloats(next + t + 4);
	}
	if (t < taps) {
		const Floats v = LoadFloats(h + t);
		a0 += v * LoadFloats(now + t);
		b0 += v * LoadFloats(next + t);
	}
	const Floats a = a0 + a1, b = b0 + b1;
#ifdef __ARM_NEON
	const float32x4_t x = (float32x4_t)a, y = (float32x4_t)b;
	return (Pair)vpadd_f32(vadd_f32(vget_low_f32(x), vget_high_f32(x)), vadd_f32(vget_low_f32(y), vget_high_f32(y)));
#else
	const Pair sums = { (a[0] + a[2]) + (a[1] + a[3]), (b[0] + b[2]) + (b[1] + b[3]) };
	return sums;
#endif
}

// Four outputs' sums into one vector each: the first of every pair, and the second.
inline void Gather(Pair p0, Pair p1, Pair p2, Pair p3, Floats & first, Floats & second) {
#ifdef __ARM_NEON
	const float32x2x2_t x = vtrn_f32((float32x2_t)p0, (float32x2_t)p1), y = vtrn_f32((float32x2_t)p2, (float32x2_t)p3);
	first = (Floats)vcombine_f32(x.val[0], y.val[0]);
	second = (Floats)vcombine_f32(x.val[1], y.val[1]);
#else
	const Floats a = { p0[0], p1[0], p2[0], p3[0] }, b = { p0[1], p1[1], p2[1], p3[1] };
	first = a;
	second = b;
#endif
}

// How far between two rows, of four positions, as floats of 0 to 1.
inline Floats Betweens(const uint32_t * between) {
#ifdef __ARM_NEON
	return (Floats)vcvtq_n_f32_u32(vld1q_u32(between), 32);
#else
	Floats v = { static_cast<float>(between[0]), static_cast<float>(between[1]), static_cast<float>(between[2]),
		static_cast<float>(between[3]) };
	return v * static_cast<float>(1.0 / TWO_32);
#endif
}

// 32 outputs of the history (one channel), into out. Output i's window begins `first + frames[i]` frames into the
// history, counted as the frames taken are; the ring's copy of its first frames lets it be read in place.
inline void SincBlock(const float * history, const float * table, int taps, uint32_t first, const Positions & positions,
	float * out) {
	for (int i = 0; i < POSITIONS; i += 4) {
		Pair pairs[4];
		for (int k = 0; k < 4; k++)
			pairs[k] = Dots(history + ((first + positions.frames[i + k]) & (HISTORY_FRAMES - 1)),
				table + positions.phase[i + k] * static_cast<uint32_t>(taps), taps);
		Floats a, b;
		Gather(pairs[0], pairs[1], pairs[2], pairs[3], a, b);
		const Floats value = a + (b - a) * Betweens(positions.between + i);
		memcpy(out + i, &value, sizeof value);
	}
}

// One output (position i) of the history: for a voice whose last sample alone is kept.
inline float SincOne(const float * history, const float * table, int taps, uint32_t first, const Positions & positions,
	int i) {
	const Pair sums = Dots(history + ((first + positions.frames[i]) & (HISTORY_FRAMES - 1)),
		table + positions.phase[i] * static_cast<uint32_t>(taps), taps);
	const float between = static_cast<float>(positions.between[i]) * static_cast<float>(1.0 / TWO_32);
	return sums[0] + (sums[1] - sums[0]) * between;
}

// MixVoice's loop over the block's 32 samples: the voice's position, loop and end as Jet2's code has them, and its
// samples into source (zeros after its end, and everywhere for what is not made). Returns how many samples the voice
// lasted. region is host/sound.cpp's Region, table and taps the kernel of `step`, half the frames a window reaches back.
template <class Buffer, class Region, class Decode>
int ResampleFrame(Buffer & b, const Region & region, const float * table, int taps, int half, double step,
	float (&source)[2][POSITIONS], Made made, Decode decode) {
	Positions positions;
	WalkPositions(Fraction64(b.fraction), PositionStep(step), positions);

	// How many outputs begin inside the buffer: all of a looping voice's.
	const long long cursor = b.cursor;
	int count = POSITIONS;
	if (!region.looping && cursor + positions.frames[POSITIONS - 1] >= region.total) {
		count = 0;
		while (cursor + positions.frames[count] < region.total) count++;
	}

	if (count) {
		const long long wanted = b.at + positions.frames[count - 1] + half + 1;
		if (wanted > b.taken) TakeFrames(b, region, wanted - b.taken, decode);
	}

	const uint32_t first = static_cast<uint32_t>(b.at) - static_cast<uint32_t>(half - 1);
	const bool mono = b.channels == 1;
	if (made == Made::All && count) {
		SincBlock(b.history[0], table, taps, first, positions, source[0]);
		if (!mono) SincBlock(b.history[1], table, taps, first, positions, source[1]);
		for (int i = count; i < POSITIONS; i++) source[0][i] = source[1][i] = 0.0f;
		if (mono) memcpy(source[1], source[0], sizeof source[0]);
	} else {
		memset(source, 0, sizeof source);
		if (made == Made::Last && count == POSITIONS) {
			const int last = POSITIONS - 1;
			source[0][last] = SincOne(b.history[0], table, taps, first, positions, last);
			source[1][last] = mono ? source[0][last] : SincOne(b.history[1], table, taps, first, positions, last);
		}
	}

	// Jet2 takes the whole frames off after each sample and looks at the loop before the next one, so what is left after
	// the block's last step is not wrapped yet.
	if (count < POSITIONS) {   // it ran out
		b.playing = false;
		b.cursor = 0;
		b.fraction = 0;
		b.primed = false;
		return count;
	}
	long long last = cursor + positions.frames[POSITIONS - 1];
	if (region.looping && last >= region.loopEnd)
		last = region.loopStart + (last - region.loopEnd) % (region.loopEnd - region.loopStart);
	b.cursor = last + (positions.endFrames - positions.frames[POSITIONS - 1]);
	b.at += positions.endFrames;
	b.fraction = FromFraction64(positions.endFraction);
	return count;
}

}  // namespace jet2audio
