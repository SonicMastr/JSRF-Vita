// Draws (spec M3a §4.3, §5.4): validated, counted, logged once per kind, and otherwise ignored. M3b turns them into
// rhi draws. The originals only fill the push buffer (notes §1: DrawVertices 0x00199300, DrawIndexedVertices
// 0x001993A0, DrawVerticesUP 0x00199060, DrawIndexedVerticesUP 0x001991C0, Begin 0x001996A0, End 0x001996E0,
// SetVertexData2f 0x00199600, SetVertexData4f 0x00199640); none writes a shadow or dirty bit (notes §2.2).
#include <xkrnl/log.h>

#include "device.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

constexpr DWORD kMaxPrimitive = 10;   // XDK D3DPRIMITIVETYPE: 1 point list ... 10 polygon (notes §2.4)

const char* const kKindNames[detail::kDrawKinds] = {"DrawVertices", "DrawIndexedVertices", "DrawVerticesUP",
                                                    "DrawIndexedVerticesUP", "Begin/End"};

bool valid_primitive(DWORD prim, const char* function) {
    if (prim >= 1 && prim <= kMaxPrimitive) return true;
    xkrnl::warn_once(function, prim, "unknown primitive type; nothing drawn");
    return false;
}

void count(detail::DrawKind kind, DWORD prim, DWORD vertices) {
    detail::DrawCounters& c = detail::device().draws;
    if (c.by_kind[kind]++ == 0)
        xkrnl::log(xkrnl::LogLevel::Info, "d3d: first %s (prim %u, %u)", kKindNames[kind], prim, vertices);
    c.vertices += vertices;
}

}  // namespace

void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT, UINT VertexCount) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawVertices")) count(detail::kDrawVertices, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const uint16_t*) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVertices"))
        count(detail::kDrawIndexedVertices, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void*, UINT) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawVerticesUP"))
        count(detail::kDrawVerticesUP, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void*, const void*, UINT) {
    if (valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVerticesUP"))
        count(detail::kDrawIndexedVerticesUP, PrimitiveType, VertexCount);
}

void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType) {
    detail::Device& d = detail::device();
    if (d.immediate.active) xkrnl::warn_once("D3DDevice_Begin", PrimitiveType, "Begin inside Begin/End; restarted");
    d.immediate = {true, PrimitiveType, 0};
}

void XBOXAPI D3DDevice_SetVertexData2f(INT, float, float) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData2f", 0, "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
}

void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float, float, float, float) {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData4f", DWORD(Register), "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
}

void XBOXAPI D3DDevice_End() {
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_End", 0, "End without Begin; ignored");
        return;
    }
    // Without a vertex declaration a vertex size is unknown in M3a; each SetVertexData call stands for one vertex
    // attribute write, and the count logged is the number of such calls.
    if (valid_primitive(d.immediate.primitive, "D3DDevice_End"))
        count(detail::kDrawBeginEnd, d.immediate.primitive, d.immediate.data_calls);
    d.immediate = {};
}

}  // namespace xd3d8
