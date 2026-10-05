#pragma once
// The D3D default state (spec M3b-D7, §4.3): what the XDK's 0x001919C0 does at CreateDevice (facts §5), from the XDK's
// own tables in the mapped XBE (kD3DTablesBase..kD3DTablesEnd, reached through Services::d3d_tables).
#include <cstdint>

#include "device.h"

namespace xd3d8::detail {

constexpr DWORD kIdentityMatrix = 0x0019A170;        // 16 floats, the identity (facts §5, verified)
constexpr DWORD kDefaultStageStates = 0x0019A5A0;    // 32 bytes, one per texture-stage state
constexpr DWORD kDefaultRenderStates = 0x0019A5C0;   // 89 dwords, render states 57-145

// SetScreenSpaceOffset(0, 0), the last call of 0x001919C0, stores 0.53125 + 0 in both coordinates (0x0018E3C0; the
// constant at 0x0019A040): the NV2A pixel-centre bias that every pre-transformed position gets (facts §2). xd3d8 does
// not replace SetScreenSpaceOffset (xdk.csv row 0x0018E3C0), so this default is the value the vertex path uses
// (xyzrhw_to_clip, Task 7; c[-37], Task 10).
constexpr float kScreenSpaceOffset = 0.53125f;

// Where the tables are: the host address of guest kD3DTablesBase. set_services calls this.
void attach_default_state_tables(const uint8_t* base);

// Loads the default state into `d`, the current device. Called by Direct3D_CreateDevice only: the original runs
// 0x001919C0 from CreateDevice's init (FUN_00192090) alone, and D3DDevice_Reset (0x0018D040) leaves the state alone.
void load_default_state(Device& d);

}  // namespace xd3d8::detail
