#pragma once
// Four animated channels (0x00067030-0x00067306 of the stage file): each channel is an animation object with two lists of
// keys, a time that advances by one on each update, and the last pair of values it gave the device. What the values
// animate is not known yet [I] (the device receives them as a rectangle: slot 0x50 of the object the caller passes).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::stage {

using xmem::GuestAddr;

// A channel's animation: +0 how many frames it lasts, +4 and +8 the two key lists. A key is 4 bytes: two 16-bit values
// (a time and a value); the lists end at a key whose time is not below the channel's time.
struct KeyframeAnimation {
    uint32_t frames;       // +0x00
    GuestAddr keys_a;      // +0x04
    GuestAddr keys_b;      // +0x08
};
static_assert(offsetof(KeyframeAnimation, keys_a) == 4 && offsetof(KeyframeAnimation, keys_b) == 8, "0x00067090");

struct KeyframeChannels {
    GuestAddr animation[4];   // +0x00: a KeyframeAnimation, or 0
    float time[4];            // +0x10
    uint32_t last[4];         // +0x20: the pair of values last given to the device (0 for none)
};
static_assert(offsetof(KeyframeChannels, time) == 0x10 && offsetof(KeyframeChannels, last) == 0x20, "0x00067220");

// The tables 0x00067030 picks an animation from, and the channel it uses for a slot of 4.
constexpr GuestAddr kAnimationTable = 0x001FB93C;    // dwords, indexed by the second argument
constexpr GuestAddr kDefaultChannel = 0x00251F20;    // the channel an index of 4 means

// 0x00067030 (thiscall, RET 0xC): when the progress object's option C is set, channel `channel` (4 means the one at
// *(0x00251F20)) gets the animation `animation` selects (3 means the third argument itself, else the entry of the table
// at 0x001FB93C) and its time is reset to 0.
void set_channel_animation(KeyframeChannels* self, uint32_t channel, uint32_t animation, uint32_t animation_pointer);
// 0x00067090 (thiscall, RET 4): the channel's two interpolated values at its time, (first << 16) | second, each the
// truncated linear blend of two keys (the x87 at 53 bits, then _ftol); a missing list gives 0.
uint32_t channel_values(const KeyframeChannels* self, uint32_t channel);
// 0x000671D0 (thiscall, RET 4): the channel's time goes up by one (stored as a float); when it reaches the last frame
// (time + 1 >= frames - 1, with frames read as an unsigned) the animation is dropped and the time reset.
void advance_channel(KeyframeChannels* self, uint32_t channel);
// 0x00067220 (thiscall, RET 0xC): gives the device the channel's values when they changed: with an animation, if
// channel_values differs from `last`, slot 0x50 of `target` gets (the interface 0x001E1874, a rectangle record with
// `extent`, the high and the low value), then the channel advances; without one, if `last` is not 0, the same call with
// zeros, and `last` is cleared. Every call is virtual, so the row is lockstep-only.
void update_channel(KeyframeChannels* self, uint32_t channel, uint32_t extent, GuestAddr target);

}  // namespace game::stage
