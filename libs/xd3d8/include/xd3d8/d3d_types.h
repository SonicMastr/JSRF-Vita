#pragma once
// Xbox D3D8 structures (XDK 4134): the layouts both halves of xd3d8 share (xd3d8_back/d3d_layouts.h, spec M18-D4.1),
// and what needs guest memory, which only the front sees.
#include <xkrnl/callconv.h>
#include <xmem/guest.h>

#include <xd3d8_back/d3d_layouts.h>

namespace xd3d8 {

// The guest callback's address: void cdecl (D3DVBLANKDATA*); 0x0015F9D0 ends in a plain RET.
using D3DVBLANKCALLBACK = xmem::GuestAddr;

}  // namespace xd3d8
