#pragma once
// The D3D front's address map is rhi's (rhi/address_map.h), which the GXM renderer's per-draw maps share.
#include <rhi/address_map.h>

namespace xd3d8::detail {
using rhi::AddressMap;
}  // namespace xd3d8::detail
