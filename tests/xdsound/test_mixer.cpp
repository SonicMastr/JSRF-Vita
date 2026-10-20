// The mixer core (spec M6-D2-D6): the output clock, gains, the read lead, resampling, loops, one-shot ends, formats.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "adpcm.h"
#include "mixer.h"

using namespace xdsound::detail;

namespace {

constexpr float kS16 = 1.0f / 32768.0f;   // one step of a 16-bit sample
constexpr int kLead48k = 1440;            // the 30 ms lead in frames at 48000 Hz

// A 16-bit PCM stream (a buffer with its own memory, so read with the 30 ms lead) whose frame k holds k (mono), or
// (k, -k) (stereo), playing from byte 0 at clock time 0.
struct RampVoice {
    std::vector<int16_t> samples;
    VoiceState state;
    RampVoice(uint32_t frames, uint16_t channels, uint32_t rate) {
        for (uint32_t k = 0; k < frames; ++k) {
            samples.push_back(int16_t(k));
            if (channels == 2) samples.push_back(int16_t(-int(k)));
        }
        state.data = reinterpret_cast<const uint8_t*>(samples.data());
        state.bytes = uint32_t(samples.size() * 2);
        state.format_tag = kFormatPcm;
        state.channels = channels;
        state.bits = 16;
        state.block_align = uint16_t(2 * channels);
        state.rate = rate;
        state.playing = true;
        state.streamed = true;
    }
};

// Renders `count` frames from `first` of one voice into a fresh buffer.
std::vector<float> render_one(const VoiceState& v, uint64_t first, uint32_t count) {
    Mixer m;
    m.set(&v, v);
    std::vector<float> out(size_t(count) * 2, 0.0f);
    m.render(first, count, out.data());
    return out;
}

}  // namespace

TEST_CASE("output frames tile the clock: frame j plays at j * 10^7 / 48000 ticks") {
    CHECK(output_frame_at(0) == 0);
    CHECK(output_frame_at(10'000'000) == 48000);
    CHECK(output_frame_at(208) == 0);   // 208 * 48000 / 10^7 = 0.998
    CHECK(output_frame_at(209) == 1);   // 1.003
    // Ticks of 10 ms render 480 frames each, and ticks of any length add up to the same frames.
    CHECK(output_frame_at(100'000) - output_frame_at(0) == 480);
    CHECK(output_frame_at(1'234'567) - output_frame_at(0) ==
          (output_frame_at(1'234'567) - output_frame_at(777'777)) + (output_frame_at(777'777) - output_frame_at(0)));
}

TEST_CASE("millibels: 10^(mB / 2000), and -10000 is silence") {
    CHECK(millibels_to_gain(0) == doctest::Approx(1.0f));
    CHECK(millibels_to_gain(-2000) == doctest::Approx(0.1f));
    CHECK(millibels_to_gain(-600) == doctest::Approx(0.50119f).epsilon(1e-4));
    CHECK(millibels_to_gain(-9990) > 0.0f);   // the game's "silent" -9990 is tiny but not zero
    CHECK(millibels_to_gain(-10000) == 0.0f);
    CHECK(millibels_to_gain(-20000) == 0.0f);
}

TEST_CASE("a stream is read 30 ms ahead of its play cursor (spec M6-D3)") {
    RampVoice v(4000, 1, 48000);
    const std::vector<float> out = render_one(v.state, 0, 4);
    // Frame 0 plays at clock 0, where the cursor is at frame 0: the mixer reads frame 0 + 1440.
    CHECK(out[0] == doctest::Approx(1440 * kS16));
    CHECK(out[1] == doctest::Approx(1440 * kS16));   // mono goes to both channels
    CHECK(out[6] == doctest::Approx(1443 * kS16));
}

TEST_CASE("a sound-bank voice is read at its play cursor, so nothing of its start is lost (spec M6-D3)") {
    RampVoice v(4000, 1, 48000);
    v.state.streamed = false;
    v.state.position_time = 208;   // played between output frames 0 and 1
    const std::vector<float> out = render_one(v.state, 0, 3);
    CHECK(out[0] == 0.0f);                         // before Play
    CHECK(out[2] == doctest::Approx(0.0f));        // frame 1 plays at 208.33 ticks: cursor frame 0.0016, sample ~0
    CHECK(out[4] == doctest::Approx(1.0016f * kS16).epsilon(1e-3));   // frame 2: cursor 1.0016
}

TEST_CASE("resampling is linear: a 24000 Hz voice advances half a frame per output frame") {
    RampVoice v(4000, 1, 24000);
    const std::vector<float> out = render_one(v.state, 0, 3);
    CHECK(out[0] == doctest::Approx(720 * kS16));      // the lead at 24000 Hz is 720 frames
    CHECK(out[2] == doctest::Approx(720.5f * kS16));   // halfway between frames 720 and 721
    CHECK(out[4] == doctest::Approx(721 * kS16));
}

TEST_CASE("a 22050 Hz voice moved at an odd time reads frame (t - time) * 22050 / 10^7 + lead at every output frame") {
    // The cursor of output frame j is position + (j * 10^7 / 48000 - position_time) * rate / 10^7 + lead; the mixer
    // computes it as one multiply-add a frame (origin + j * rate / 48000), which agrees with this to the last bits.
    RampVoice v(30000, 1, 22050);
    v.state.position = 37 * 2;
    v.state.position_time = 1'234'567;
    const uint64_t first = 6000;
    const std::vector<float> out = render_one(v.state, first, 480);
    for (uint32_t j = 0; j < 480; j += 53) {
        const double t = double(first + j) * 1e7 / 48000.0;
        const double pos = 37.0 + (t - 1'234'567.0) * 22050.0 / 1e7 + 22050.0 * 0.03;
        CAPTURE(j);
        CHECK(out[2 * j] == doctest::Approx(pos * kS16).epsilon(1e-6));   // the ramp's value at a cursor is the cursor
    }
}

TEST_CASE("a one-shot is silent past its end, and a looping voice wraps at its loop region") {
    SUBCASE("one-shot") {
        RampVoice v(2000, 1, 48000);
        const std::vector<float> out = render_one(v.state, 558, 3);
        CHECK(out[0] == doctest::Approx(1998 * kS16));   // frame 558 reads 558 + 1440 = 1998
        CHECK(out[2] == doctest::Approx(1999 * kS16));   // the last frame (no next frame to blend with)
        CHECK(out[4] == 0.0f);                           // past the end
    }
    SUBCASE("loop region") {
        RampVoice v(3000, 1, 48000);
        v.state.looping = true;
        v.state.loop_start = 1000 * 2;   // bytes
        v.state.loop_length = 1000 * 2;
        const std::vector<float> out = render_one(v.state, 600, 1);
        CHECK(out[0] == doctest::Approx(1040 * kS16));   // 600 + 1440 = 2040 wraps to 1000 + 40
    }
    SUBCASE("the whole buffer loops when the region is empty") {
        RampVoice v(1000, 1, 48000);
        v.state.looping = true;
        const std::vector<float> out = render_one(v.state, 0, 1);
        CHECK(out[0] == doctest::Approx(440 * kS16));   // 1440 wraps to 440
    }
}

TEST_CASE("a voice starts at its position and time, and nothing plays before it") {
    RampVoice v(10000, 1, 48000);
    v.state.position = 100 * 2;            // the cursor was moved to frame 100 ...
    v.state.position_time = 1'000'000;     // ... at 100 ms: output frame 4800
    std::vector<float> out = render_one(v.state, 4800 - kLead48k, 2);
    CHECK(out[0] == doctest::Approx(100 * kS16));   // 30 ms before the play time the read reaches the start position
    CHECK(out[2] == doctest::Approx(101 * kS16));
    out = render_one(v.state, 4800 - kLead48k - 1, 1);
    CHECK(out[0] == 0.0f);                          // before that it is silent
}

TEST_CASE("stereo goes left and right, each channel at its gain; voices add; a stopped voice adds nothing") {
    RampVoice a(4000, 2, 48000);
    a.state.gain_left = 0.5f;
    a.state.gain_right = 0.25f;
    RampVoice b(4000, 1, 48000);
    RampVoice stopped(4000, 1, 48000);
    stopped.state.playing = false;
    Mixer m;
    m.set(&a, a.state);
    m.set(&b, b.state);
    m.set(&stopped, stopped.state);
    std::vector<float> out(2, 0.0f);
    m.render(0, 1, out.data());
    CHECK(out[0] == doctest::Approx((0.5f * 1440 + 1440) * kS16));
    CHECK(out[1] == doctest::Approx((0.25f * -1440 + 1440) * kS16));
    m.remove(&b);
    CHECK(m.voice_count() == 2);
}

TEST_CASE("8-bit PCM is unsigned around 128") {
    std::vector<uint8_t> data(4000, 192);   // (192 - 128) / 128 = 0.5
    VoiceState v;
    v.data = data.data();
    v.bytes = uint32_t(data.size());
    v.format_tag = kFormatPcm;
    v.channels = 1;
    v.bits = 8;
    v.block_align = 1;
    v.rate = 48000;
    v.playing = true;
    CHECK(render_one(v, 0, 1)[0] == doctest::Approx(0.5f));
}

TEST_CASE("an Xbox ADPCM voice reads its frames from 64-frame blocks") {
    // 30 mono blocks whose header predictors are 1000 + block and whose nibbles are 0 at step index 0 (delta 0): every
    // frame of block b is 1000 + b.
    std::vector<uint8_t> data(30 * kAdpcmBlockBytes, 0);
    for (int b = 0; b < 30; ++b) {
        const int16_t predictor = int16_t(1000 + b);
        std::memcpy(&data[b * kAdpcmBlockBytes], &predictor, 2);
    }
    VoiceState v;
    v.data = data.data();
    v.bytes = uint32_t(data.size());
    v.format_tag = kFormatXboxAdpcm;
    v.channels = 1;
    v.bits = 4;
    v.block_align = kAdpcmBlockBytes;
    v.rate = 48000;
    v.playing = true;
    v.streamed = true;
    const std::vector<float> out = render_one(v, 0, 1);
    CHECK(out[0] == doctest::Approx((1000 + 1440 / 64) * kS16));   // frame 1440 is in block 22
    v.position = 2 * kAdpcmBlockBytes;   // a cursor at block 2 is frame 128
    CHECK(render_one(v, 0, 1)[0] == doctest::Approx((1000 + (128 + 1440) / 64) * kS16));
    // A cursor inside a block counts its bytes in proportion: 18 of 36 bytes into block 3 is frame 3 * 64 + 32.
    v.streamed = false;
    v.position = 3 * kAdpcmBlockBytes + 18;
    CHECK(render_one(v, 0, 1)[0] == doctest::Approx(1003 * kS16));
    v.position = 3 * kAdpcmBlockBytes + 35;   // still in block 3 (frame 254)
    CHECK(render_one(v, 0, 1)[0] == doctest::Approx(1003 * kS16));
}

TEST_CASE("a stereo Xbox ADPCM voice reads its left and right channels from 72-byte blocks") {
    // 4 stereo blocks: left predictor 1000 + block, right -1000 - block, nibbles 0 (delta 0 at step index 0).
    std::vector<uint8_t> data(4 * 2 * kAdpcmBlockBytes, 0);
    for (int b = 0; b < 4; ++b) {
        const int16_t left = int16_t(1000 + b), right = int16_t(-1000 - b);
        std::memcpy(&data[b * 72], &left, 2);
        std::memcpy(&data[b * 72 + 4], &right, 2);
    }
    VoiceState v;
    v.data = data.data();
    v.bytes = uint32_t(data.size());
    v.format_tag = kFormatXboxAdpcm;
    v.channels = 2;
    v.bits = 4;
    v.block_align = 2 * kAdpcmBlockBytes;
    v.rate = 48000;
    v.playing = true;
    v.position = 2 * 72;   // block 2
    const std::vector<float> out = render_one(v, 0, 1);
    CHECK(out[0] == doctest::Approx(1002 * kS16));
    CHECK(out[1] == doctest::Approx(-1002 * kS16));
}

TEST_CASE("formats the mixer cannot read are not mixable") {
    RampVoice v(10, 1, 48000);
    CHECK(mixable(v.state));
    VoiceState bad = v.state;
    bad.format_tag = 0x0002;   // MS ADPCM
    CHECK_FALSE(mixable(bad));
    bad = v.state;
    bad.channels = 6;
    CHECK_FALSE(mixable(bad));
    bad = v.state;
    bad.bits = 24;
    CHECK_FALSE(mixable(bad));
    CHECK(render_one(bad, 0, 1)[0] == 0.0f);
}
