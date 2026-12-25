// Vector forms of the busiest float loops of Jet2's mixer outside the effects processor (host/sound.cpp, edited by
// audio/sound_patches.py): the conversion of the mix bins to the processor's 24-bit words and the limiter's lowest
// gain. Four floats at a time with the compiler's vector types: NEON on the Vita, and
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
