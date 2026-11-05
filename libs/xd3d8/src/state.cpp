// State setters (spec M3a §4.3, M3a-D5). Each writes the shadow slot and dirty bits the original writes (notes §2.2),
// and records the value in the device's state block for M3b. None touches a push buffer: there is none.
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>

#include "device.h"
#include "bindings.h"
#include "front_log.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "surfaces.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

using detail::shadows;

// Writes one shadow slot. (No host record: nothing read the state block's copy, spec M24's front cost.)
void write_slot(DWORD slot, DWORD value) {
    shadows().write(slot, value);
}

// A complex render state: one D3D_g_ComplexRenderState slot plus dirty bits (notes §2.2).
void set_complex(DWORD slot, DWORD value, DWORD dirty) {
    write_slot(slot, value);
    shadows().or_dirty(dirty);
}

DWORD float_bits(float f) {
    DWORD v;
    std::memcpy(&v, &f, sizeof v);
    return v;
}

// The index of the D3D_g_RenderState slot ZBias derives from `Value` is the state number (SetRenderStateNotInline,
// 0x0018E960: states below 0x52 store to 0x0019E0E0 + state*4 after pushing their NV2A method).
constexpr DWORD render_state_slot(DWORD state) { return detail::kRenderStateBase + state * 4; }

}  // namespace

// The dirty bits SetTransform ORs per transform state: the byte table at 0x0019A108, read from the XBE (notes §2.2).
DWORD detail::transform_dirty(DWORD state) {
    if (state == 0) return 0x1200;
    if (state >= 2 && state <= 5) return 0x400;
    return 0x200;   // PROJECTION (1) and the world matrices (6-9)
}

void XBOXAPI D3DDevice_SetRenderState_PSTextureModes(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2B4, v, 0x4000); }
void XBOXAPI D3DDevice_SetRenderState_VertexBlend(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2B8, v, 0x200); }
void XBOXAPI D3DDevice_SetRenderState_FogColor(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2BC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_FillMode(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2C0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_BackFillMode(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2C4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_TwoSidedLighting(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2C8, v, 0x1000); }
void XBOXAPI D3DDevice_SetRenderState_NormalizeNormals(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2CC, v, 0x200); }
void XBOXAPI D3DDevice_SetRenderState_ZEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2D0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2D4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilFail(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2D8, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_FrontFace(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2DC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_CullMode(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2E0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_TextureFactor(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2E4, v, 0); }

void XBOXAPI D3DDevice_SetRenderState_ZBias(DWORD v) {
    detail::check_front_entry();
    // 0x0018EE10: five SetRenderStateNotInline calls, then the slot. Value is read as unsigned (the original adds 2^32
    // when the signed integer is negative, constant 0x4F800000 at 0x001C4558) and converted to float:
    //   state 0x4D = -(float)Value * 0.25 (constant 0x3E800000 at 0x001CA59C), state 0x4E = -(float)Value,
    //   states 0x4F, 0x50, 0x51 = (Value != 0).
    // The NV2A methods those states push have no counterpart here; the D3D_g_RenderState slots are what the game can
    // read back (GetRenderState has no range check).
    const float as_float = static_cast<float>(v);
    const DWORD nonzero = v != 0 ? 1 : 0;
    write_slot(render_state_slot(0x4D), float_bits(-as_float * 0.25f));
    write_slot(render_state_slot(0x4E), float_bits(-as_float));
    write_slot(render_state_slot(0x4F), nonzero);
    write_slot(render_state_slot(0x50), nonzero);
    write_slot(render_state_slot(0x51), nonzero);
    set_complex(0x0019E2E8, v, 0);
}

void XBOXAPI D3DDevice_SetRenderState_LogicOp(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2EC, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_EdgeAntiAlias(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2F0, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_MultiSampleAntiAlias(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2F4, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMask(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E2F8, v, 0); }

void XBOXAPI D3DDevice_SetRenderState_MultiSampleMode(DWORD v) {
    detail::check_front_entry();
    // 0x0018E8A0: stores the slot, then re-runs SetRenderTarget(current target, current depth) only when the current
    // target is the back buffer. SetRenderTarget's tail resets the viewport and ORs 0x100 (targets.cpp).
    set_complex(0x0019E2FC, v, 0);
    detail::Device& d = detail::device();
    if (d.render_target == d.back[0])
        D3DDevice_SetRenderTarget(detail::as_guest(d.render_target), detail::as_guest(d.depth_target));
}

void XBOXAPI D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD v) {
    detail::check_front_entry();
    // 0x0018E8D0: the mirror image of MultiSampleMode: re-runs SetRenderTarget only when an offscreen target is bound.
    set_complex(0x0019E300, v, 0);
    detail::Device& d = detail::device();
    if (d.render_target != d.back[0])
        D3DDevice_SetRenderTarget(detail::as_guest(d.render_target), detail::as_guest(d.depth_target));
}

void XBOXAPI D3DDevice_SetRenderState_ShadowFunc(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E304, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_LineWidth(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E308, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_Dxt1NoiseEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E30C, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_YuvEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E310, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_OcclusionCullEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E314, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_StencilCullEnable(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E318, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_RopZCmpAlwaysRead(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E31C, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_RopZRead(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E320, v, 0); }
void XBOXAPI D3DDevice_SetRenderState_DoNotCullUncompressed(DWORD v) {
    detail::check_front_entry(); set_complex(0x0019E324, v, 0); }

void XFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value) {
    detail::check_front_entry();
    // The original only appends (Method, Value) to the push buffer (0x0018E930, notes §2.1); the game writes the
    // matching D3D_g_RenderState mirror itself right after the call, and the draw snapshot reads that slot. So this
    // writes nothing: no shadow slot, and no host record (nothing read one; spec M24's front cost).
    (void)Method;
    (void)Value;
}

void XBOXAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value) {
    detail::check_front_entry();
    // 0x0018F060: [Stage*0x80 + 0x19DF50] = Value (D3D_g_DeferredTextureState[Stage*32 + 0x1C]). It also writes a byte
    // at 0x0022E55D + Stage that only D3D's own push-buffer code reads, and sets a bit of a device word; neither
    // exists here. The dirty bits are 0x47F: the branch that would add 0x200 (notes §2.2 "0x67F") tests flags left by
    // an OR of the stage bit into that device word, which is zero only when the stage bit is zero too, so it never
    // fires.
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1C * 4, Value);
    shadows().or_dirty(0x47F);
}

void XBOXAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value) {
    detail::check_front_entry();
    shadows().write(detail::kTextureStateBase + (Stage * 32 + Type) * 4, Value);   // 0x0018F180
}

void XBOXAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value) {
    detail::check_front_entry();
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1D * 4, Value);   // 0x0018F1F0
}

void XBOXAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value) {
    detail::check_front_entry();
    shadows().write(detail::kTextureStateBase + Stage * detail::kTextureStageStride + 0x1E * 4, Value);   // 0x0018F230
}

void detail::set_transform(DWORD State, const D3DMATRIX& matrix) {
    detail::StateBlock& s = detail::device().state;
    if (State >= s.transforms.size()) {
        xkrnl::warn_once("D3DDevice_SetTransform", State, "transform state past WORLD3; ignored");
        return;
    }
    s.transforms[State] = matrix;
    // Spec M18-D4.1: production reads the transforms from the back's copy; batched with the next calls (M24-D3).
    detail::device().recorder.send_transform(State, matrix);
    shadows().or_dirty(detail::transform_dirty(State));
}

void XBOXAPI D3DDevice_SetTransform(DWORD State, GuestPtr<const D3DMATRIX> pMatrix) {
    detail::check_front_entry();
    detail::set_transform(State, *pMatrix);
}

void XBOXAPI D3DDevice_GetTransform(DWORD State, GuestPtr<D3DMATRIX> pMatrix) {
    detail::check_front_entry();
    const detail::StateBlock& s = detail::device().state;
    *pMatrix = State < s.transforms.size() ? s.transforms[State] : D3DMATRIX{};
}

void XBOXAPI D3DDevice_SetMaterial(GuestPtr<const D3DMATERIAL8> pMaterial) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    d.state.material = *pMaterial;
    detail::MaterialPacket packet;
    packet.material = d.state.material;
    d.recorder.send(packet);
    shadows().or_dirty(0x1000);
}

void XBOXAPI D3DDevice_SetLight(DWORD Index, GuestPtr<const D3DLIGHT8> pLight) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    d.state.lights[Index].light = *pLight;
    detail::LightPacket packet;
    packet.index = Index;
    packet.light = d.state.lights[Index].light;
    d.recorder.send(packet);
    shadows().or_dirty(0x1000);
}

void XBOXAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    d.state.lights[Index].enabled = Enable != 0;
    detail::LightEnablePacket packet;
    packet.index = Index;
    packet.enabled = Enable != 0;
    d.recorder.send(packet);
    shadows().or_dirty(0x1000);
}

void detail::set_viewport(const D3DVIEWPORT8& viewport) {
    // 0x0018DAA0: the stored rectangle is clipped to the current render target (X and Y as given, the far edges at the
    // target's size). SetRenderTarget passes {0, 0, 0x7FFFFFFF, 0x7FFFFFFF, 0, 1} to mean "the whole target".
    detail::Device& d = detail::device();
    DWORD target_width = 0, target_height = 0;
    detail::surface_extent(*d.render_target, target_width, target_height);
    const DWORD right = std::min<DWORD>(viewport.X + viewport.Width, target_width);
    const DWORD bottom = std::min<DWORD>(viewport.Y + viewport.Height, target_height);
    D3DVIEWPORT8& stored = d.state.viewport;
    stored.X = viewport.X;
    stored.Y = viewport.Y;
    stored.Width = right - viewport.X;
    stored.Height = bottom - viewport.Y;
    stored.MinZ = viewport.MinZ;
    stored.MaxZ = viewport.MaxZ;
    detail::ViewportPacket packet;
    packet.viewport = stored;
    d.recorder.send(packet);
    shadows().or_dirty(0x100);
}

void XBOXAPI D3DDevice_SetViewport(GuestPtr<const D3DVIEWPORT8> pViewport) {
    detail::check_front_entry();
    detail::set_viewport(*pViewport);
}

HRESULT XBOXAPI D3DDevice_SetGammaRamp(DWORD, GuestPtr<const D3DGAMMARAMP> pRamp) {
    detail::check_front_entry();
    detail::device().state.gamma = *pRamp;   // the RAMDAC programming (0x0018E584) has nothing to talk to
    return kS_OK;
}

void XBOXAPI D3DDevice_GetGammaRamp(GuestPtr<D3DGAMMARAMP> pRamp) {
    detail::check_front_entry();
    *pRamp = detail::device().state.gamma;
}

void detail::bind_texture(Bindings& s, bool guest, DWORD Stage, D3DBaseTexture* pTexture) {
    if (Stage >= s.textures.size()) {
        xkrnl::warn_once("D3DDevice_SetTexture", Stage, "stage past 3; ignored");
        return;
    }
    D3DBaseTexture* old = s.textures[Stage];
    // The original has no same-texture check; rebinding the same non-NULL texture changes nothing observable (its format
    // bits match, so no dirty bit), so that case returns early. NULL never does: below it always sets -1 and ORs 0x4800.
    if (pTexture && pTexture == old) return;
    // 0x0018DF10: the old texture loses D3D's reference first (and is destroyed if that was its last), then the new
    // one gains one.
    if (old && guest) detail::drop_internal_ref(reinterpret_cast<D3DResource*>(old));
    s.textures[Stage] = pTexture;
    if (!pTexture) {
        // 0x0018DF59-0x0018DF9B: device+0xC[Stage] = -1 and 0x4800, unconditionally (also NULL -> NULL).
        s.texture_format_bits[Stage] = 0xFFFFFFFFu;
        if (guest) shadows().or_dirty(0x4800);
        return;
    }
    if (guest) detail::add_internal_ref(reinterpret_cast<D3DResource*>(pTexture));
    // 0x0018E02B-0x0018E07A: 0x4000 only when Format & 0xF4 differs from the stage's last texture, and then 0x800 as
    // well when the OLD texture was NULL (the TEST EAX,EAX at 0x0018E04E is on the local saved at 0x0018DF2D, not on
    // device+0x370).
    const DWORD format_bits = pTexture->Format & 0xF4;
    if (format_bits != s.texture_format_bits[Stage]) {
        s.texture_format_bits[Stage] = format_bits;
        if (guest) shadows().or_dirty(old ? 0x4000 : 0x4800);
    }
}

void XBOXAPI D3DDevice_SetTexture(DWORD Stage, GuestPtr<D3DBaseTexture> texture) {
    detail::check_front_entry();
    detail::bind_texture(detail::device().state, !detail::front_replaying(), Stage, texture.get());
}

HRESULT XBOXAPI D3DDevice_GetTexture2(DWORD Stage, GuestSlot pp) {
    detail::check_front_entry();
    const detail::StateBlock& s = detail::device().state;
    D3DBaseTexture* t = Stage < s.textures.size() ? s.textures[Stage] : nullptr;
    if (t) t->Common += 1;   // D3DResource_AddRef (0x00192950)
    *pp = t ? detail::guest_address(t) : 0;
    return kS_OK;
}

void detail::bind_stream(Bindings& s, bool guest, UINT n, D3DVertexBuffer* pVB, UINT Stride) {
    if (n >= s.streams.size()) {
        xkrnl::warn_once("D3DDevice_SetStreamSource", n, "stream past 15; ignored");
        return;
    }
    detail::StreamSlot& slot = s.streams[n];
    const bool same_stride = slot.stride == Stride;
    if (pVB != slot.buffer) {
        if (pVB && guest) detail::add_internal_ref(pVB);
        if (slot.buffer && guest) detail::drop_internal_ref(slot.buffer);
        slot.buffer = pVB;
    }
    slot.stride = Stride;
    if (!guest) return;
    // D3D_g_Stream (0x001900D0): Stride at +0, the buffer at +8, 12 bytes per stream.
    shadows().write(detail::kStreamShadow + n * detail::kStreamStride, Stride);
    shadows().write(detail::kStreamShadow + n * detail::kStreamStride + 8, pVB ? detail::guest_address(pVB) : 0);
    shadows().or_dirty(same_stride ? 0x40 : 0x70);
}

void XBOXAPI D3DDevice_SetStreamSource(UINT n, GuestPtr<D3DVertexBuffer> buffer, UINT Stride) {
    detail::check_front_entry();
    detail::bind_stream(detail::device().state, !detail::front_replaying(), n, buffer.get(), Stride);
}

void detail::bind_indices(Bindings& s, bool guest, D3DIndexBuffer* pIB) {
    if (pIB != s.indices) {
        if (pIB && guest) detail::add_internal_ref(pIB);
        if (s.indices && guest) detail::drop_internal_ref(s.indices);
        s.indices = pIB;
    }
    // The game reads this right after (0x00155F1A) and passes it, plus start*2, back to DrawIndexedVertices (notes §A).
    if (guest) shadows().write(detail::kIndexDataShadow, pIB ? pIB->Data : 0);
}

void XBOXAPI D3DDevice_SetIndices(GuestPtr<D3DIndexBuffer> buffer, UINT BaseVertexIndex) {
    detail::check_front_entry();
    detail::StateBlock& s = detail::device().state;
    detail::bind_indices(s, !detail::front_replaying(), buffer.get());
    s.base_vertex = BaseVertexIndex;
}

void XBOXAPI D3DDevice_SetShaderConstantMode(DWORD Mode) {
    detail::check_front_entry();
    detail::device().state.shader_constant_mode = Mode;
    shadows().or_dirty(0x1600);
}

}  // namespace xd3d8
