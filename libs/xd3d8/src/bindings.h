#pragma once
// The setters whose writes to guest memory the game can read depend on what is bound (spec M26-D4): SetTexture,
// SetStreamSource, SetIndices, SetPixelShader and SetPixelShaderConstant. Each body is one function over a Bindings, so
// that the front's state block and the game thread's mirror run the same code. With `guest` false the function moves
// the bindings only: the front running a call whose guest writes (the shadow slots, the dirty bits, the resources'
// reference counts) the game thread made at the call.
#include "state.h"

namespace xd3d8::detail {

void bind_texture(Bindings& s, bool guest, DWORD stage, D3DBaseTexture* texture);
void bind_stream(Bindings& s, bool guest, UINT n, D3DVertexBuffer* buffer, UINT stride);
void bind_indices(Bindings& s, bool guest, D3DIndexBuffer* buffer);
void bind_pixel_shader(Bindings& s, bool guest, DWORD handle);
// SetPixelShaderConstant's range check (registers c0..c15), and its writes to the render-state slots the bound pixel
// shader maps its constants to (guest writes only: the constants themselves are the front's).
bool pixel_constants_in_range(DWORD reg, DWORD count);
void write_pixel_constant_states(const Bindings& s, DWORD reg, const float* constants, DWORD count);
// The dirty bits SetTransform ORs for a transform state (state.cpp).
DWORD transform_dirty(DWORD state);

}  // namespace xd3d8::detail
