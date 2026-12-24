// The mixer's vector loops after a voice's samples (gain_ramp.h) against the same work one sample at a time.
#include <math.h>
#include <string.h>

#include <algorithm>

#include <doctest.h>

#include "gain_ramp.h"

namespace {

uint32_t s_seed = 777;
float Signal(float size) {
	s_seed ^= s_seed << 13;
	s_seed ^= s_seed >> 17;
	s_seed ^= s_seed << 5;
	return size * (static_cast<float>(static_cast<int32_t>(s_seed % 65536) - 32768) / 32768.0f);
}

constexpr int N = jet2audio::RAMP_SAMPLES;

}  // namespace

TEST_CASE("a ramp into a bin: a constant volume the same bits, a ramp within a few last bits") {
	for (int frame = 0; frame < 2000; frame++) {
		const float gain = frame % 3 ? Signal(1.0f) : 0.0f, delta = frame % 2 ? Signal(1.0f) / N : 0.0f;
		float from[N], plain[N], fast[N], made[N], slowMade[N];
		for (int i = 0; i < N; i++) from[i] = Signal(1.0f), plain[i] = fast[i] = Signal(1.0f);
		float at = gain;
		for (int i = 0; i < N; i++) {
			at += delta;
			plain[i] += from[i] * at;
			slowMade[i] = from[i] * at;
		}
		jet2audio::AddRamp(fast, from, gain, delta);
		jet2audio::RampInto(made, from, gain, delta);
		for (int i = 0; i < N; i++) {
			if (delta == 0.0f) {
				REQUIRE(fast[i] == plain[i]);
				REQUIRE(made[i] == slowMade[i]);
			} else {
				REQUIRE(fabsf(fast[i] - plain[i]) < 1e-6f);
				REQUIRE(fabsf(made[i] - slowMade[i]) < 1e-6f);
			}
		}
	}
}

TEST_CASE("the two low passes side by side give the same bits") {
	float one = 0.0f, two = 0.0f, fastOne = 0.0f, fastTwo = 0.0f;
	for (int frame = 0; frame < 3000; frame++) {
		const float a = frame % 5 == 0 ? 0.0f : fabsf(Signal(1.0f)), b = frame % 7 == 0 ? 0.0f : fabsf(Signal(1.0f));
		const float first = frame % 35 == 0 ? 0.0f : a, second = frame % 35 == 0 ? 0.0f : b;
		float from[N], direct[N], reverb[N], fastDirect[N], fastReverb[N];
		for (int i = 0; i < N; i++) from[i] = Signal(0.8f);
		for (int i = 0; i < N; i++) {
			one = from[i] + (one - from[i]) * first;
			two = from[i] + (two - from[i]) * second;
			direct[i] = one;
			reverb[i] = two;
		}
		jet2audio::LowPasses(from, fastOne, fastTwo, first, second, fastDirect, fastReverb);
		REQUIRE(memcmp(direct, fastDirect, sizeof direct) == 0);
		REQUIRE(memcmp(reverb, fastReverb, sizeof reverb) == 0);
		REQUIRE(one == fastOne);
		REQUIRE(two == fastTwo);
	}
}

TEST_CASE("the fold of six channels into two gives the same bits") {
	constexpr float ROOT = 0.70710678f;
	for (int frame = 0; frame < 1000; frame++) {
		// front left and right, centre, low frequencies (left out), surround left and right
		float speakers[6][N], sides[2][N], fast[2][N];
		for (auto & speaker : speakers)
			for (float & sample : speaker) sample = Signal(1.5f);
		for (int side = 0; side < 2; side++) {
			const float * front = speakers[side], * centre = speakers[2], * surround = speakers[4 + side];
			for (int i = 0; i < N; i++) {
				fast[side][i] = Signal(1.0f);
				const float added = front[i] + (centre[i] + surround[i]) * ROOT;
				sides[side][i] = fast[side][i] + added;
			}
		}
		jet2audio::FoldBed(&speakers[0][0], fast[0], fast[1], ROOT);
		REQUIRE(memcmp(sides, fast, sizeof sides) == 0);
	}
}

namespace {

// The mixer's limiter, a sample at a time. Its output is 64 samples behind its input; the gain sinks towards the lowest
// that any of those will need, and rises again slowly.
struct Limiter {
	static constexpr int LOOK_AHEAD = 64;
	static constexpr float LEVEL = 0.5f, MOST = 0.98f;   // of the whole mix, and what may leave
	float held[LOOK_AHEAD][8] = {}, needed[LOOK_AHEAD];
	int place = 0;
	float gain = 1.0f;

	Limiter() { std::fill_n(needed, LOOK_AHEAD, 1.0f); }

	// The lowest gain needed is looked for at every sample, or followed from one to the next (FollowLowest).
	void Run(const float (&mix)[2][N], float * out, bool follow) {
		float followed = jet2audio::Lowest64(needed);
		for (int i = 0; i < N; i++, out += 2) {
			const float in[2] = { mix[0][i] * LEVEL, mix[1][i] * LEVEL };
			const float peak = fmaxf(fabsf(in[0]), fabsf(in[1]));
			float (&waiting)[8] = held[place];
			out[0] = waiting[0], out[1] = waiting[1];
			waiting[0] = in[0], waiting[1] = in[1];
			const float gone = needed[place];
			needed[place] = peak <= MOST ? 1.0f : MOST / peak;
			jet2audio::FollowLowest(followed, gone, needed[place], needed);
			const float lowest = jet2audio::Lowest64(needed);
			REQUIRE(followed == lowest);
			place = (place + 1) % LOOK_AHEAD;
			const float to = follow ? followed : lowest;
			gain += (to - gain) * (to < gain ? 0.12f : 0.0002f);
			for (int side = 0; side < 2; side++) out[side] = fminf(fmaxf(out[side] * gain, -1.0f), 1.0f);
		}
	}
};

}  // namespace

TEST_CASE("a quiet frame of the limiter is the loop's, bit for bit, and a loud one is left to the loop") {
	Limiter plain, fast;
	int quiet = 0, loud = 0;
	for (int frame = 0; frame < 6000; frame++) {
		float mix[2][N], out[2 * N], fastOut[2 * N];
		const float size = frame % 500 < 20 ? 3.0f : 1.9f;   // loud now and then
		for (int c = 0; c < 2; c++)
			for (int i = 0; i < N; i++) mix[c][i] = Signal(size);
		plain.Run(mix, out, false);
		if (jet2audio::QuietLimiter(fastOut, mix, fast.held, fast.needed, fast.place, fast.gain, Limiter::LEVEL, Limiter::MOST)) {
			quiet++;
		} else {
			loud++;
			fast.Run(mix, fastOut, true);
		}
		REQUIRE(memcmp(out, fastOut, sizeof out) == 0);
		REQUIRE(plain.gain == fast.gain);
		REQUIRE(plain.place == fast.place);
		REQUIRE(memcmp(plain.needed, fast.needed, sizeof plain.needed) == 0);
		REQUIRE(memcmp(plain.held, fast.held, sizeof plain.held) == 0);
	}
	CHECK(quiet > 4000);
	CHECK(loud > 200);
}
