#pragma once
// The mixer core (spec M6-D1, D3-D6): pure C++, no kernel and no device. It renders the voices the API layer
// publishes into 48 kHz stereo float. Positions are a function of the clock alone, so a render is deterministic.
#include <cstdint>
#include <vector>

namespace xdsound::detail {

constexpr uint32_t kMixRate = 48000;           // output frames per second
constexpr uint64_t kClockHz = 10'000'000;      // the kernel clock: 100 ns ticks (KeQueryInterruptTime)
constexpr uint64_t kLeadTicks = 300'000;       // 30 ms: how far ahead of its play cursor a voice is read (M6-D3)
constexpr uint16_t kFormatPcm = 0x0001;

// The output frame that plays at clock time t: floor(t * 48000 / 10^7). A tick that renders (t0, t1] renders the
// frames [output_frame_at(t0), output_frame_at(t1)), so ticks of any length tile the output exactly (M6-D2).
uint64_t output_frame_at(uint64_t t);

// A volume or headroom in millibels as a linear gain, 10^(mB / 2000); -10000 or below is silence (M6-D6).
float millibels_to_gain(int32_t millibels);

// What the mixer needs of one buffer, copied by the API layer under its lock (M6-D1).
struct VoiceState {
    const uint8_t* data = nullptr;
    uint32_t bytes = 0;
    uint16_t format_tag = 0;          // kFormatPcm or kFormatXboxAdpcm (adpcm.h); anything else is not mixed
    uint16_t channels = 0;            // 1 or 2
    uint16_t bits = 0;                // PCM: 8 (unsigned) or 16 (signed)
    uint16_t block_align = 0;
    uint32_t rate = 0;                // frames per second: SetFrequency's, or the format's nSamplesPerSec
    bool playing = false;
    bool looping = false;
    uint32_t loop_start = 0;          // bytes
    uint32_t loop_length = 0;         // bytes; 0 = the whole buffer
    uint32_t position = 0;            // bytes: the play cursor at position_time (Buffer::position)
    uint64_t position_time = 0;       // clock ticks
    float gain_left = 1.0f;           // volume, headroom and 3D, already applied (M6-D6)
    float gain_right = 1.0f;
};

// Whether the mixer can read a voice's format: PCM 8 or 16 bits, or Xbox ADPCM, mono or stereo.
bool mixable(const VoiceState& v);

class Mixer {
public:
    // Adds or replaces the voice `key` (the buffer it belongs to). Voices are mixed in the order they were added.
    void set(const void* key, const VoiceState& state);
    void remove(const void* key);
    size_t voice_count() const { return voices_.size(); }

    // Adds every playing voice's samples for output frames [first, first + count) to `out`, `count` interleaved
    // left/right pairs.
    void render(uint64_t first, uint32_t count, float* out);

private:
    struct Voice {
        const void* key = nullptr;
        VoiceState state;
        int64_t decoded_block = -1;   // the ADPCM block `block` holds, or -1
        int16_t block[128] = {};      // 64 frames of up to 2 channels
    };
    float sample(Voice& v, int64_t frame, int channel);
    void render_voice(Voice& v, uint64_t first, uint32_t count, float* out);

    std::vector<Voice> voices_;
};

}  // namespace xdsound::detail
