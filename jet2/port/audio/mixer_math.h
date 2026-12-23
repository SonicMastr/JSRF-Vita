// Vector forms of the busiest float loops of Jet2's mixer outside the effects processor (host/sound.cpp, edited by
// audio/sound_patches.py): the resampler's dot product, the conversion of the mix bins to the processor's 24-bit
// words and the limiter's lowest gain. Four floats at a time with the compiler's vector types: NEON on the Vita, and
// the same code checked on the PC (tests/audio/test_mixer_math.cpp).
#pragma once
#include <stdint.h>
#include <string.h>

namespace jet2audio {

typedef float Floats __attribute__((vector_size(16)));
typedef int32_t Ints __attribute__((vector_size(16)));

inline Floats LoadFloats(const float * p) {
	Floats v;
	memcpy(&v, p, sizeof v);
	return v;
}

// The window of `taps` values of a ring of mask + 1 floats from `first`: in place, or copied into buffer when it
// wraps.
inline const float * Window(const float * ring, unsigned mask, long long first, int taps, float * buffer) {
	unsigned start = (unsigned)(first & (long long)mask);
	if (start + (unsigned)taps <= mask + 1) return ring + start;
	unsigned before = mask + 1 - start;
	memcpy(buffer, ring + start, before * sizeof(float));
	memcpy(buffer + before, ring, ((unsigned)taps - before) * sizeof(float));
	return buffer;
}

constexpr int WINDOW_MAX = 256;  // the resampler's longest kernel (half of its history of 512)

// The sum of ring[first + t] * (now[t] + (next[t] - now[t]) * between) over taps, at most WINDOW_MAX. The additions
// are in another order than a plain loop's, so the last bits of the float may differ.
inline float SincDot(const float * ring, unsigned mask, long long first, const float * now, const float * next,
	float between, int taps) {
	float buffer[WINDOW_MAX];
	const float * h = Window(ring, mask, first, taps, buffer);
	Floats sum = { 0, 0, 0, 0 };
	int t = 0;
	for (; t + 4 <= taps; t += 4) {
		Floats a = LoadFloats(now + t);
		sum += LoadFloats(h + t) * (a + (LoadFloats(next + t) - a) * between);
	}
	float total = (sum[0] + sum[2]) + (sum[1] + sum[3]);
	for (; t < taps; t++) total += h[t] * (now[t] + (next[t] - now[t]) * between);
	return total;
}

// SincDot of two rings (a stereo voice) with one set of weights.
inline void SincDot2(const float * left, const float * right, unsigned mask, long long first, const float * now,
	const float * next, float between, int taps, float * out) {
	float leftBuffer[WINDOW_MAX], rightBuffer[WINDOW_MAX];
	const float * l = Window(left, mask, first, taps, leftBuffer);
	const float * r = Window(right, mask, first, taps, rightBuffer);
	Floats leftSum = { 0, 0, 0, 0 }, rightSum = { 0, 0, 0, 0 };
	int t = 0;
	for (; t + 4 <= taps; t += 4) {
		Floats a = LoadFloats(now + t);
		Floats w = a + (LoadFloats(next + t) - a) * between;
		leftSum += LoadFloats(l + t) * w;
		rightSum += LoadFloats(r + t) * w;
	}
	float leftTotal = (leftSum[0] + leftSum[2]) + (leftSum[1] + leftSum[3]);
	float rightTotal = (rightSum[0] + rightSum[2]) + (rightSum[1] + rightSum[3]);
	for (; t < taps; t++) {
		float w = now[t] + (next[t] - now[t]) * between;
		leftTotal += l[t] * w;
		rightTotal += r[t] * w;
	}
	out[0] = leftTotal;
	out[1] = rightTotal;
}

// count values (a multiple of 4), each times scale, as 24-bit words of the processor: saturated, rounded to the
// nearest and ties to even, exactly as host/sound.cpp's To24 (lrintf) does.
inline void To24Scaled(const float * in, float scale, uint32_t * out, int count) {
	for (int i = 0; i < count; i += 4) {
		Floats v = LoadFloats(in + i) * scale * 8388608.0f;
		Floats high = { 8388607.0f, 8388607.0f, 8388607.0f, 8388607.0f };
		Floats low = -high - 1.0f;
		Ints over = v >= high, under = v <= low;
		v = (Floats)((over & (Ints)high) | (under & (Ints)low) | (~(over | under) & (Ints)v));
		Ints t = __builtin_convertvector(v, Ints);  // toward zero
		Floats rest = v - __builtin_convertvector(t, Floats);  // exact: |v| <= 2^23
		Ints odd = (t & 1) != 0;
		Ints up = (rest > 0.5f) | ((rest == 0.5f) & odd);
		Ints down = (rest < -0.5f) | ((rest == -0.5f) & odd);
		t = t - up + down;  // a true comparison is -1
		t &= 0xFFFFFF;
		memcpy(out + i, &t, sizeof t);
	}
}

// The lowest of 64 gains, and 1.
inline float Lowest64(const float * gains) {
	Floats lowest = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (int i = 0; i < 64; i += 4) {
		Floats g = LoadFloats(gains + i);
		Ints less = g < lowest;
		lowest = (Floats)((less & (Ints)g) | (~less & (Ints)lowest));
	}
	float a = lowest[0] < lowest[1] ? lowest[0] : lowest[1];
	float b = lowest[2] < lowest[3] ? lowest[2] : lowest[3];
	return a < b ? a : b;
}

}  // namespace jet2audio
