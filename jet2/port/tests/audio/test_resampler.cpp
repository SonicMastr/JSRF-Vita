// The resampler's kernel (audio/resampler.h): what a 22.05 kHz effect keeps and loses through it, and that it fits the
// Cortex-A9's L1 data cache. The table here has the numbers of the one the mixer makes (host/sound.cpp's KernelFor).
#include "doctest.h"
#include <math.h>
#include <stdint.h>

#include <numeric>
#include <vector>

#include "resampler.h"

using namespace jet2audio;

namespace {

constexpr double kPi = 3.14159265358979323846;

double sinc(double x) { return x == 0.0 ? 1.0 : sin(kPi * x) / (kPi * x); }

// The modified Bessel function of order zero, from its integral: the mean of exp(x cos t) over half a turn. The
// trapezoid rule converges as fast as the machine's precision allows for such a periodic function.
double bessel0(double x) {
	constexpr int kParts = 64;
	double mean = (exp(x) + exp(-x)) / 2;
	for (int part = 1; part < kParts; part++) mean += exp(x * cos(kPi * part / kParts));
	return mean / kParts;
}

// Kaiser's window, from -1 to 1.
double window(double at) {
	return fabs(at) >= 1.0 ? 0.0 : bessel0(RESAMPLER_BETA * sqrt(1.0 - at * at)) / bessel0(RESAMPLER_BETA);
}

// The mixer's kernel for a voice that takes `stretch` of its frames for one of the output: a low pass at the lower of
// the two rates, with the weights of each phase adding up to 1.
struct Table {
	int half, taps;
	std::vector<float> weights;

	explicit Table(double stretch) : half(ResamplerHalf(RESAMPLER_TAPS, stretch)), taps(2 * half) {
		const double cutoff = RESAMPLER_CUTOFF / stretch;
		for (int phase = 0; phase <= RESAMPLER_PHASES; phase++) {
			std::vector<double> of_phase(taps);
			for (int tap = 0; tap < taps; tap++) {
				const double from_position = tap + 1 - half - (double)phase / RESAMPLER_PHASES;
				of_phase[tap] = sinc(from_position * cutoff) * window(from_position / half);
			}
			const double sum = std::accumulate(of_phase.begin(), of_phase.end(), 0.0);
			for (const double weight : of_phase) weights.push_back((float)(weight / sum));
		}
	}

	// The weight at x frames from the position, with the interpolation between two phases that the mixer does.
	double at(double x) const {
		const double from = x + half - 1;   // tap - fraction
		const int tap = (int)ceil(from);
		const double scaled = (tap - from) * RESAMPLER_PHASES;
		const int phase = (int)scaled < RESAMPLER_PHASES ? (int)scaled : RESAMPLER_PHASES - 1;
		if (tap < 0 || tap >= taps) return 0.0;
		const double now = weights[(size_t)phase * taps + tap], next = weights[(size_t)(phase + 1) * taps + tap];
		return now + (next - now) * (scaled - phase);
	}

	// The kernel's gain, in decibels, for `frequency` of a source at `rate`.
	double decibels(double frequency, double rate) const {
		constexpr int kSteps = 1024;   // a frame; the kernel is a continuous function of the position
		double sum = 0.0;
		for (int i = -half * kSteps; i <= half * kSteps; i++)
			sum += at((double)i / kSteps) * cos(2.0 * kPi * frequency / rate * i / kSteps) / kSteps;
		return 20.0 * log10(fabs(sum) + 1e-12);
	}
};

}  // namespace

TEST_CASE("a 22.05 kHz effect keeps its band and leaves no mirror image") {
	const Table table(1.0);
	CHECK(table.taps == RESAMPLER_TAPS);
	CHECK(fabs(table.decibels(1000.0, 22050.0)) < 0.1);
	CHECK(fabs(table.decibels(7000.0, 22050.0)) < 0.5);
	for (double image = 12000.0; image < 24000.0; image += 500.0) {
		CAPTURE(image);
		CHECK(table.decibels(image, 22050.0) < -50.0);
	}
}

TEST_CASE("the music at 48 kHz keeps what a Vita's speaker plays") {
	const Table table(1.0);
	CHECK(fabs(table.decibels(15000.0, 48000.0)) < 0.5);
}

TEST_CASE("a voice pitched up leaves nothing folded back, and its taps are whole vectors") {
	for (double stretch : {1.0 + 1 / 32.0, 1.5, 2.0, 4.0}) {
		CAPTURE(stretch);
		const Table table(stretch);
		CHECK(table.taps % 4 == 0);
		CHECK(table.taps <= 256);   // half of the mixer's history of 512
		// frequencies of the source above the output's Nyquist, with the transition the longer kernel narrows
		CHECK(table.decibels(0.5 * 1.2 / stretch, 1.0) < -40.0);
		CHECK(table.decibels(0.5 * 1.35 / stretch, 1.0) < -50.0);
	}
}

TEST_CASE("the kernel fits a quarter of the first level cache") {
	CHECK((RESAMPLER_PHASES + 1) * RESAMPLER_TAPS * sizeof(float) <= 8 * 1024);
}

TEST_CASE("a volume register's gain is the one computed, asked once or again") {
	Attenuations gains;
	for (int turn = 0; turn < 2; turn++)
		for (int value : {0, 1, 64, 65, 129, 640, 0xFFE, 0xFFF, 0x1000, 0xFFFF}) {
			CAPTURE(value);
			const float expected = value >= 0xFFF ? 0.0f : powf(10.0f, value / (64.0f * -20.0f));
			CHECK(gains.of((uint16_t)value) == expected);
		}
}
