#pragma once
// The render device wrapper's cached state, as the stage's passes set it (internal to game/src/stage).
#include "game/global.h"
#include "game/guest.h"
#include "stage/stage.h"

namespace game::stage {

// The device wrapper's current object, *(0x00251D6C).
inline GuestAddr device_wrapper() {
    return global<GuestAddr>(kDeviceWrapperPointer);
}

// One cached device state: when the game global `cache` differs from `value`, the wrapper is read, the global stores
// `value` and the wrapper's vtable slot `slot` is called (stdcall, the wrapper first). The originals read the wrapper
// before the store and its vtable after; nothing between them writes either.
inline void set_cached_state(GuestAddr cache, uint32_t slot, uint32_t value) {
    if (global<uint32_t>(cache) == value) return;
    const GuestAddr wrapper = device_wrapper();
    global<uint32_t>(cache) = value;
    guest::call_stdcall(guest::virtual_target(wrapper, slot), {wrapper, value});
}

}  // namespace game::stage
