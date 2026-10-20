#include "mixer.h"
#include <xplat/profile.h>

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
    // The game commits its 3D settings every frame (0x00168596), so a set must not search hundreds of voices.
    const auto found = index_.find(key);
    if (found != index_.end()) {
        Voice& v = voices_[found->second];
        // New data or a new format invalidates the decoded block.
        if (v.state.data != state.data || v.state.format_tag != state.format_tag) v.decoded_block = -1;
        v.state = state;
        return;
    }
    Voice v;
    v.key = key;
    v.state = state;
    index_[key] = voices_.size();
    voices_.push_back(v);
}

void Mixer::remove(const void* key) {
    const auto found = index_.find(key);
    if (found == index_.end()) return;
    // Erasing keeps the mixing order (and so the float sums) of the other voices.
    voices_.erase(voices_.begin() + ptrdiff_t(found->second));
    index_.clear();
    for (size_t i = 0; i < voices_.size(); ++i) index_[voices_[i].key] = i;
}

const VoiceState* Mixer::find(const void* key) const {
    const auto found = index_.find(key);
    return found == index_.end() ? nullptr : &voices_[found->second].state;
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
    const double lead = s.streamed ? double(s.rate) * double(kLeadTicks) / double(kClockHz) : 0.0;
    double loop_start = 0, loop_end = double(total);
    if (s.loop_length != 0) {
        loop_start = frames_of_bytes(s, s.loop_start);
        loop_end = std::min(double(total), frames_of_bytes(s, s.loop_start + s.loop_length));
    }
    const bool loops = s.looping && loop_end > loop_start;
    // The voice's cursor at output frame f, which plays at clock time t = f * kClockHz / kMixRate, is
    // base + (t - position_time) * rate / kClockHz + lead (a stream's lead, M6-D3); that is origin + f * step. One
    // multiply-add a frame instead of two divisions: the Cortex-A9's VDIV.F64 takes about 29 cycles and does not
    // pipeline, and the mix clock's DPC shares CPU2 with the overlapped draw thread (spec M19). The cursor agrees with
    // the two-division form to its last bits.
    const double step = double(s.rate) / double(kMixRate);
    const double origin = base - double(s.position_time) * double(s.rate) / double(kClockHz) + lead;
    // A one-shot whose whole tick lies past its end (the game reads its status lazily, so the voice can stay
    // "playing" here long after) costs nothing.
    const double last_pos = origin + double(first + count) * step;
    if (!loops && last_pos < base) return;
    const double first_pos = origin + double(first) * step;
    if (!loops && first_pos >= double(total)) return;
    for (uint32_t j = 0; j < count; ++j) {
        double pos = origin + double(first + j) * step;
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
    const xplat::ProfileScope profile("Audio mixer render");
    for (Voice& v : voices_) render_voice(v, first, count, out);
}

}  // namespace xdsound::detail
