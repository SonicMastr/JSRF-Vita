// Vertex and pixel shaders (spec M3a §4.3). The XDK formats below were read in Ghidra for plan Task 9, Step 1.
//
// CreateVertexShader (0x0018FF90):
//  * The declaration is parsed by 0x0018FCF0 and measured/copied by 0x0018FE90. Both walk D3DVSD tokens until the token
//    0xFFFFFFFF (D3DVSD_END: its top three bits, 0xE0000000, match no handled token type, so 0x0018FCF0 returns). A
//    D3DVSD_CONST token (top three bits 0x80000000, a constant count in bits 25-28) is followed by count * 4 data
//    dwords, which both walkers skip without looking at them.
//  * The program: its first dword is a header, type in the low 16 bits (0x2078 = a normal XVS program, 0x7378 = a
//    "screen-space" one) and instruction count in the high 16 bits. The original copies count * 4 dwords starting
//    after the header (0x0018FC80, source pFunction + 4). Each instruction is 16 bytes. xd3d8 keeps the header too, so
//    a record's microcode is 1 + count * 4 dwords.
//
// CreatePixelShader (0x00199B70): a 0xFC-byte block {refcount = 1, flag = 1, pointer to +0xC, 0x3C dwords (0xF0 bytes)
// of the D3DPIXELSHADERDEF at +0xC}; *pHandle is the block address. xd3d8 record holds the same 0xF0 bytes.
//
// SetPixelShader (0x00199BE0), for a non-zero handle: device+0x374 = def[0x24] | def[0x20], device+0x378 = def[0xEC] &
// 0x100, device+0x37C = def[0xD8], ORs dirty 0x4000, then, if device flag 0x10 is clear, copies 0x39 dwords of the
// definition to 0x0019E0E0 (D3D_g_RenderState[0..0x38]) and writes [0x0019E2B4] = def[0xD8]. Nothing in the image sets
// device flag 0x10: byte-pattern searches for OR [reg+8],0x10 (83 /1, 80 /1 and 81 /1 forms) find only a data
// address (0x001ADA6F), so xd3d8, which never creates the original device structure, always does the copy.
// For handle 0 it ORs 0x4800 (+0x2000 while device+0x374 is non-zero) and re-issues SetRenderState_TextureFactor with
// [0x0019E2E4] (0x0018ECC0, which with the NULL shader rewrites the same value: no shadow change).
//
// SetVertexShader (0x00190490) always ORs 0x70; it ORs 0x400 only when the new shader +0x10 (the declaration
// texture-coordinate format bits) differs from the old one, and 0x1200 only when its +4 flags differ. xd3d8 does not
// build those fields, so it ORs all three every time. The game own writes to 0x0019DED8 only OR bits in, and the
// readers are the (replaced) draw paths, so the surplus bits are harmless.
#include "shaders.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <cstring>
#include <new>
#include <set>

#include "device.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

constexpr DWORD kDeclarationEnd = 0xFFFFFFFF;        // D3DVSD_END
constexpr DWORD kDeclarationTypeMask = 0xE0000000;   // the top three bits of a token give its type
constexpr DWORD kDeclarationConstType = 0x80000000;  // D3DVSD_CONST: count (bits 25-28) * 4 data dwords follow
constexpr size_t kMaxDeclarationDwords = 1024;       // a bound for a corrupt declaration; real ones are short

constexpr DWORD kVertexShaderTag = 1;                // bit 0 marks a shader handle, as opposed to an FVF code

// Every handle xd3d8 issued, so a stale or foreign handle is caught instead of dereferenced.
std::set<DWORD> g_vertex_handles;
std::set<DWORD> g_pixel_handles;

template <typename T>
T* new_in_pool() {
    void* p = xkrnl::ExAllocatePool(sizeof(T));
    return p ? new (p) T() : nullptr;
}

template <typename T>
void delete_in_pool(T* p) {
    p->~T();
    xkrnl::ExFreePool(p);
}

// The XVS program length in dwords: the header, then its instructions of 4 dwords each. The instruction count is
// the header high 16 bits (Ghidra 0x0018FF90).
size_t program_dwords(const DWORD* program) {
    return 1 + size_t(program[0] >> 16) * 4;
}

// The declaration length in dwords, D3DVSD_END included (the walk of 0x0018FE90).
size_t declaration_dwords(const DWORD* declaration) {
    size_t i = 0;
    while (i < kMaxDeclarationDwords) {
        const DWORD token = declaration[i++];
        if (token == kDeclarationEnd) return i;
        if ((token & kDeclarationTypeMask) == kDeclarationConstType) i += size_t((token >> 25) & 0xF) * 4;
    }
    xkrnl::warn_once("D3DDevice_CreateVertexShader", DWORD(i), "declaration without D3DVSD_END; truncated");
    return kMaxDeclarationDwords;
}

}  // namespace

VertexShaderRecord* vertex_shader(DWORD handle) {
    if ((handle & kVertexShaderTag) == 0) return nullptr;
    if (!g_vertex_handles.count(handle)) {
        xkrnl::warn_once("vertex_shader", handle, "a vertex-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    return guest_ptr<VertexShaderRecord>(handle & ~kVertexShaderTag);
}

PixelShaderRecord* pixel_shader(DWORD handle) {
    if (handle == 0) return nullptr;
    if (!g_pixel_handles.count(handle)) {
        xkrnl::warn_once("pixel_shader", handle, "a pixel-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    return guest_ptr<PixelShaderRecord>(handle);
}

void forget_shaders() {
    for (DWORD handle : g_vertex_handles) delete_in_pool(guest_ptr<VertexShaderRecord>(handle & ~kVertexShaderTag));
    for (DWORD handle : g_pixel_handles) delete_in_pool(guest_ptr<PixelShaderRecord>(handle));
    g_vertex_handles.clear();
    g_pixel_handles.clear();
}

}  // namespace detail

HRESULT XBOXAPI D3DDevice_CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle,
                                             DWORD Usage) {
    auto* rec = detail::new_in_pool<detail::VertexShaderRecord>();
    if (!rec) return kOutOfMemory;
    if (pDeclaration) rec->declaration.assign(pDeclaration, pDeclaration + detail::declaration_dwords(pDeclaration));
    if (pFunction) rec->microcode.assign(pFunction, pFunction + detail::program_dwords(pFunction));
    rec->usage = Usage;
    const DWORD handle = detail::guest_address(rec) | detail::kVertexShaderTag;   // bit 0: a shader, not an FVF code
    detail::g_vertex_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle) {
    if (detail::VertexShaderRecord* rec = detail::vertex_shader(Handle)) {
        detail::g_vertex_handles.erase(Handle);
        detail::delete_in_pool(rec);
    }
}

void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle) {
    detail::device().state.vertex_shader = Handle;
    detail::shadows().or_dirty(0x70 | 0x400 | 0x1200);   // 0x00190490 ORs the last two conditionally (see the top)
}

void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, const void* pConstantData, DWORD ConstantCount) {
    detail::StateBlock& s = detail::device().state;
    const INT first = Register + 96;   // c[-96..95] are stored at index 0..191 (umbrella spec §9.3)
    if (first < 0 || first >= 192 || ConstantCount > DWORD(192 - first)) {
        xkrnl::warn_once("D3DDevice_SetVertexShaderConstant", DWORD(Register), "constants outside c[-96..95]; ignored");
        return;
    }
    std::memcpy(s.vs_constants[first], pConstantData, ConstantCount * 16);
}

HRESULT XBOXAPI D3DDevice_CreatePixelShader(const void* pPSDef, DWORD* pHandle) {
    auto* rec = detail::new_in_pool<detail::PixelShaderRecord>();
    if (!rec) return kOutOfMemory;
    std::memcpy(rec->definition, pPSDef, sizeof rec->definition);
    const DWORD handle = detail::guest_address(rec);   // pixel-shader handles are the plain address (notes §D)
    detail::g_pixel_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle) {
    if (detail::PixelShaderRecord* rec = detail::pixel_shader(Handle)) {
        detail::g_pixel_handles.erase(Handle);
        detail::delete_in_pool(rec);
    }
}

void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle) {
    detail::StateBlock& s = detail::device().state;
    s.pixel_shader = Handle;
    const detail::PixelShaderRecord* rec = detail::pixel_shader(Handle);
    if (!rec) {
        detail::shadows().or_dirty(0x4800 | (s.pixel_shader_flags ? 0x2000 : 0));   // 0x00199BFC-0x00199C1F
        return;
    }
    auto definition_dword = [rec](DWORD offset) {
        DWORD v;
        std::memcpy(&v, rec->definition + offset, sizeof v);
        return v;
    };
    s.pixel_shader_flags = definition_dword(0x24) | definition_dword(0x20);   // device+0x374 (0x00199C5B-0x00199C65)
    detail::shadows().or_dirty(0x4000);
    // 0x00199D84-0x00199D9E: the definition first 0x39 dwords become D3D_g_RenderState[0..0x38], which the game can
    // read back through GetRenderState (0x001507C0), and [0x0019E2B4] gets the dword at offset 0xD8 (notes §2.2).
    for (DWORD i = 0; i < 0x39; ++i) detail::shadows().write(detail::kRenderStateBase + i * 4, definition_dword(i * 4));
    detail::shadows().write(0x0019E2B4, definition_dword(0xD8));
}

void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount) {
    detail::StateBlock& s = detail::device().state;
    if (Register >= 16 || ConstantCount > 16 - Register) {
        xkrnl::warn_once("D3DDevice_SetPixelShaderConstant", Register, "constants past c15; ignored");
        return;
    }
    std::memcpy(s.ps_constants[Register], pConstantData, ConstantCount * 16);
}

}  // namespace xd3d8
