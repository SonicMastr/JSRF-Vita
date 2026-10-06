#include "mixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "adpcm.h"

namespace xdsound::detail {
namespace {

constexpr int32_t kSilenceMillibels = -10000;   // DSBVOLUME_MIN

// A byte offset in the voice's frames. Xbox ADPCM blocks hold 64 frames; a cursor inside a block (Buffer::update
// moves in whole blocks, so only a game-set position can be) counts the block's bytes in proportion.
double frames_of_bytes(const VoiceState& v, uint32_t bytes) {
    if (v.format_tag == kFormatXboxAdpcm) {
        const uint32_t blocks = bytes / v.block_align, rest = bytes % v.block_align;
        return double(blocks) * kAdpcmFramesPerBlock + double(rest) * kAdpcmFramesPerBlock / v.block_align;
    }
    return double(bytes / v.block_align);
}

// The voice's whole frames: an ADPCM tail shorter than a block is not played.
int64_t total_frames(const VoiceState& v) {
    if (v.format_tag == kFormatXboxAdpcm) return int64_t(v.bytes / v.block_align) * kAdpcmFramesPerBlock;
    return int64_t(v.bytes / v.block_align);
}

}  // namespace

uint64_t output_frame_at(uint64_t t) {
    // t is at most about 2^47 for a day of 100 ns ticks, so t * 48000 fits in 64 bits.
    return t * kMixRate / kClockHz;
}

float millibels_to_gain(int32_t millibels) {
    if (millibels <= kSilenceMillibels) return 0.0f;
    return float(std::pow(10.0, double(millibels) / 2000.0));
}

bool mixable(const VoiceState& v) {
    if (v.channels != 1 && v.channels != 2) return false;
    if (v.block_align == 0 || v.rate == 0) return false;
    if (v.format_tag == kFormatXboxAdpcm) return v.block_align == kAdpcmBlockBytes * v.channels;
    if (v.format_tag == kFormatPcm) return (v.bits == 8 || v.bits == 16) && v.block_align == v.channels * v.bits / 8;
    return false;
}

void Mixer::set(const void* key, const VoiceState& state) {
    for (Voice& v : voices_) {
        if (v.key != key) continue;
        // New data or a new format invalidates the decoded block.
        if (v.state.data != state.data || v.state.format_tag != state.format_tag) v.decoded_block = -1;
        v.state = state;
        return;
    }
    Voice v;
    v.key = key;
    v.state = state;
    voices_.push_back(v);
}

void Mixer::remove(const void* key) {
    voices_.erase(std::remove_if(voices_.begin(), voices_.end(), [key](const Voice& v) { return v.key == key; }),
                  voices_.end());
}

float Mixer::sample(Voice& v, int64_t frame, int channel) {
    const VoiceState& s = v.state;
    if (s.format_tag == kFormatXboxAdpcm) {
        const int64_t block = frame / kAdpcmFramesPerBlock;
        if (block != v.decoded_block) {
            decode_xbox_adpcm_block(s.data + size_t(block) * s.block_align, s.channels, v.block);
            v.decoded_block = block;
        }
        return float(v.block[(frame % kAdpcmFramesPerBlock) * s.channels + channel]) / 32768.0f;
    }
    const uint8_t* at = s.data + size_t(frame) * s.block_align;
    if (s.bits == 8) return (float(at[channel]) - 128.0f) / 128.0f;   // 8-bit PCM is unsigned
    int16_t value;
    std::memcpy(&value, at + 2 * channel, 2);
    return float(value) / 32768.0f;
}

void Mixer::render_voice(Voice& v, uint64_t first, uint32_t count, float* out) {
    const VoiceState& s = v.state;
    if (!s.playing || !s.data || !mixable(s)) return;
    const int64_t total = total_frames(s);
    if (total == 0) return;
    const double base = frames_of_bytes(s, s.position);
    const double lead = double(s.rate) * double(kLeadTicks) / double(kClockHz);
    double loop_start = 0, loop_end = double(total);
    if (s.loop_length != 0) {
        loop_start = frames_of_bytes(s, s.loop_start);
        loop_end = std::min(double(total), frames_of_bytes(s, s.loop_start + s.loop_length));
    }
    const bool loops = s.looping && loop_end > loop_start;
    for (uint32_t j = 0; j < count; ++j) {
        // The clock time of output frame first + j, and the voice's cursor then, plus the lead (M6-D3).
        const double t = double(first + j) * double(kClockHz) / double(kMixRate);
        double pos = base + (t - double(s.position_time)) * double(s.rate) / double(kClockHz) + lead;
        if (pos < base) continue;   // before the voice's current segment began
        if (loops && pos >= loop_end) pos = loop_start + std::fmod(pos - loop_start, loop_end - loop_start);
        if (pos >= double(total)) continue;   // a one-shot past its end
        const int64_t k = int64_t(pos);
        const float frac = float(pos - double(k));
        // The next frame for the linear blend: the loop start after the loop's last frame, silence after a one-shot's.
        int64_t next = k + 1;
        if (loops && double(next) >= loop_end) next = int64_t(loop_start);
        const bool has_next = next < total;
        for (int c = 0; c < 2; ++c) {
            const int channel = s.channels == 2 ? c : 0;
            const float a = sample(v, k, channel);
            const float b = has_next && frac != 0.0f ? sample(v, next, channel) : 0.0f;
            const float value = frac != 0.0f ? a + (b - a) * frac : a;
            out[2 * j + c] += value * (c == 0 ? s.gain_left : s.gain_right);
        }
    }
}

void Mixer::render(uint64_t first, uint32_t count, float* out) {
    for (Voice& v : voices_) render_voice(v, first, count, out);
}

}  // namespace xdsound::detail
