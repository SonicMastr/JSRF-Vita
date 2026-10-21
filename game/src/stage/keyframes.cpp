// The animated channels (keyframes.h).
#include "stage/keyframes.h"

#include "game/convert.h"
#include "game/global.h"
#include "game/guest.h"
#include "progress/progress.h"

namespace game::stage {
namespace {

constexpr GuestAddr kChannelInterface = 0x001E1874;   // pushed with the rectangle record to slot 0x50

uint32_t load16(GuestAddr address) {
    return *xmem::host<uint16_t>(address);   // MOVZX EAX,WORD PTR [..]
}

// One list's value at `time` (0x00067090, twice): the key list is walked while the next key's time is below `time`
// (x87 FILD and FCOMP at 53 bits: a double compare, false for NaN), then the two keys around `time` are blended in
// double precision: (1 - f) * y0 + y1 * f with f = (time - x0) / (x1 - x0) (the difference an int32, FIDIV), and the sum
// goes through the CRT's _ftol, whose low dword is the result.
uint32_t blend(GuestAddr keys, float time) {
    GuestAddr key = keys;
    while (double(load16(key + 4)) < double(time)) key += 4;
    const uint32_t x0 = load16(key), y0 = load16(key + 2), x1 = load16(key + 4), y1 = load16(key + 6);
    const double fraction = (double(time) - double(x0)) / double(int32_t(x1 - x0));
    const double one_minus = 1.0 - fraction;   // FLD [0x001C4578] (1.0f); FSUB ST(1)
    const double sum = one_minus * double(int32_t(y0)) + double(int32_t(y1)) * fraction;
    return uint32_t(truncate_to_int64(sum));
}

}  // namespace

// 0x00067030..0x0006707E.
void set_channel_animation(KeyframeChannels* self, uint32_t channel, uint32_t animation, uint32_t animation_pointer) {
    if (progress::option_c(&global<progress::Progress>(progress::kProgress)) == 0) return;   // CALL 0x0003A4F0
    if (channel == 4) channel = global<uint32_t>(kDefaultChannel);
    const uint32_t value = animation == 3 ? animation_pointer : global<uint32_t>(kAnimationTable + animation * 4);
    // Both stores go to the channel's slots without a bound on its number, as the originals' [ESI+EAX*4] do.
    reinterpret_cast<uint32_t*>(self)[channel] = value;
    reinterpret_cast<uint32_t*>(self)[channel + 4] = 0;   // the time, +0x10
}

// 0x00067090..0x000671C6.
uint32_t channel_values(const KeyframeChannels* self, uint32_t channel) {
    const KeyframeAnimation* animation = xmem::host<KeyframeAnimation>(self->animation[channel]);
    const float time = self->time[channel];
    uint32_t first = 0, second = 0;
    if (animation->keys_a != 0) first = blend(animation->keys_a, time);
    if (animation->keys_b != 0) second = blend(animation->keys_b, time);
    return ((first & 0xFFFF) << 16) | (second & 0xFFFF);   // MOVZX; SHL 16; MOVZX BP; OR
}

// 0x000671D0..0x0006721A.
void advance_channel(KeyframeChannels* self, uint32_t channel) {
    const double next_time = double(self->time[channel]) + 1.0;   // FADD [0x001C4578]
    self->time[channel] = float(next_time);                       // FST DWORD
    const uint32_t frames = xmem::host<KeyframeAnimation>(self->animation[channel])->frames;
    // FILD reads the dword signed; a negative one gets 2^32 added (FADD [0x001C4558]); the last frame is one before.
    double count = double(int32_t(frames));
    if (int32_t(frames) < 0) count += 4294967296.0;
    const double last_frame = count - 1.0;
    // FCOMPP; TEST AH,1; JNE: C0 is set for "less" and for unordered, so only next_time >= last_frame resets.
    if (next_time >= last_frame) {
        self->animation[channel] = 0;
        self->time[channel] = 0.0f;
    }
}

// 0x00067220..0x00067307.
void update_channel(KeyframeChannels* self, uint32_t channel, uint32_t extent, GuestAddr target) {
    if (self->animation[channel] != 0) {
        const uint32_t values = channel_values(self, channel);
        if (values != self->last[channel]) {
            // A 24-byte record on the original's stack: 0x18, 0x10, the extent, 0, then the two values. Slot 0x50 of the
            // target takes (the target, the interface, a pointer to it).
            uint32_t record[6] = {0x18, 0x10, extent, 0, values >> 16, values & 0xFFFF};
            guest::call_stdcall(guest::virtual_target(target, 0x50), {target, kChannelInterface, 0},
                                {guest::Scratch{2, record, sizeof record}});
            self->last[channel] = values;
        }
        advance_channel(self, channel);
    } else if (self->last[channel] != 0) {
        uint32_t record[6] = {0x18, 0x10, extent, 0, 0, 0};
        guest::call_stdcall(guest::virtual_target(target, 0x50), {target, kChannelInterface, 0},
                            {guest::Scratch{2, record, sizeof record}});
        self->last[channel] = 0;
    }
}

}  // namespace game::stage
