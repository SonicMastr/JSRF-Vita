#pragma once
// The game's globals (spec M7-D1, M9-D2): the XBE's data, at its own addresses in guest memory. global<T>(address)
// is the object at that address, through xmem's base (0 on the hybrid host, a test buffer in unit tests).
#include <xmem/guest.h>

#include <cstdint>

namespace game {

// The game global at XBE address `address`.
template <typename T>
T& global(xmem::GuestAddr address) {
    return *xmem::host<T>(address);
}

}  // namespace game
