// Draws (spec M3a §4.3, §5.4; spec M3b §4.3 "Vertex path"). Each entry point is validated, counted and logged once per
// kind as in M3a, then planned as an rhi draw (draw_plan.cpp). The originals only fill the push buffer (notes §1:
// DrawVertices 0x00199300, DrawIndexedVertices 0x001993A0, DrawVerticesUP 0x00199060, DrawIndexedVerticesUP
// 0x001991C0, Begin 0x001996A0, End 0x001996E0, SetVertexData2f 0x00199600, SetVertexData4f 0x00199640); none writes
// a shadow or dirty bit (notes §2.2).
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>

#include "device.h"
#include "draw_plan.h"
#include "guest_ptr.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {

namespace detail {

uint32_t AllocationSizes::size_of(DWORD data) {
    // The generation first: a block made or freed after this read moves it, so the entry written below is asked again
    // next time (spec M18-D4.1; xkrnl::arena_block_generation).
    const uint64_t generation = xkrnl::arena_block_generation();
    Entry& e = entries[(data >> 12) & 255];
    if (e.generation == generation && e.data == data) return e.size;
    e.size = xkrnl::MmQueryAllocationSize(data);
    e.data = data;
    e.generation = generation;
    return e.size;
}

}  // namespace detail

namespace {

constexpr DWORD kMaxPrimitive = 10;   // XDK D3DPRIMITIVETYPE: 1 point list ... 10 polygon (notes §2.4, facts §9)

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

// Stream 0, the only stream the game uses (survey §2.2). Every vertex buffer is one MmAllocateContiguousMemoryEx
// block starting at Data (resources.cpp), so MmQueryAllocationSize(Data) is how much may be read (page-rounded). For a
// Data that is not an allocation start it is 0, and the draw is skipped (reason range) rather than read blind. The answer
// comes from the device's remembered ones while the arena's blocks stay as they were (device.h AllocationSizes).
detail::VertexSource stream_zero(detail::Device& d) {
    const detail::StreamSlot& s = d.state.streams[0];
    if (!s.buffer) return {};
    void* data = detail::guest_ptr<void>(s.buffer->Data);
    detail::VertexSource source{static_cast<const uint8_t*>(data), 0, s.stride};
    // Spec M18-D4.11: only a buffer D3D created may be named in place; its memory is freed through destroy_resource,
    // which drops its resident record, so the record also keeps its size.
    if (s.buffer->Common & kCommonD3DCreated) {
        source.buffer = s.buffer->Data;
        source.readable =
            d.resident_buffers.readable(s.buffer->Data, [&d](uint32_t a) { return d.allocation_sizes.size_of(a); });
    } else {
        source.readable = d.allocation_sizes.size_of(s.buffer->Data);
    }
    return source;
}

// The D3DVSDE registers (facts §8 item 9): -1 (VERTEX) writes the position and emits a vertex (NV097_SET_VERTEX4F);
// the others write one attribute (NV097_SET_VERTEX_DATA4F_M + 16 * reg): 0 POSITION, 3 DIFFUSE, 4 SPECULAR,
// 9-12 TEXCOORD0-3. Values are taken as given: DIFFUSE is (r, g, b, a), not BGRA.
void write_register(detail::ImmediateDraw& im, INT reg, const float v[4], const char* function) {
    detail::ImmediateVertex& c = im.current;
    switch (reg) {
        case -1:
            std::copy(v, v + 4, c.position);
            im.vertices.push_back(c);
            break;
        case 0: std::copy(v, v + 4, c.position); break;
        case 3: std::copy(v, v + 4, c.diffuse); break;
        case 4: std::copy(v, v + 4, c.specular); break;
        case 9:
        case 10:
        case 11:
        case 12:
            c.tex[reg - 9][0] = v[0];
            c.tex[reg - 9][1] = v[1];
            break;
        default:
            xkrnl::warn_once(function, DWORD(reg), "a vertex-data register the vertex path does not use; ignored");
    }
}

}  // namespace

void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount) {
    detail::check_front_entry();
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawVertices")) return;
    count(detail::kDrawVertices, PrimitiveType, VertexCount);
    if (detail::discard_recording()) return;   // spec M18-D1: after the counters, nothing (xd3d8.h)
    detail::Device& d = detail::device();
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = stream_zero(d);
    r.first_vertex = StartVertex;
    r.vertex_count = VertexCount;
    detail::plan_draw(d, r);
}

void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, GuestPtr<const uint16_t> pIndexData) {
    detail::check_front_entry();
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVertices")) return;
    count(detail::kDrawIndexedVertices, PrimitiveType, VertexCount);
    if (detail::discard_recording()) return;
    if (!pIndexData) {
        xkrnl::warn_once("D3DDevice_DrawIndexedVertices", 0, "no index data; nothing drawn");
        return;
    }
    detail::Device& d = detail::device();
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = stream_zero(d);
    // VertexCount counts indices; each is offset by SetIndices' BaseVertexIndex (the game passes the index buffer's
    // Data + start * 2, notes §A).
    r.first_vertex = d.state.base_vertex;
    r.indices = pIndexData.get();
    r.index_count = VertexCount;
    detail::plan_draw(d, r);
}

void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, GuestPtr<const BYTE> pVertexStreamZeroData,
                                      UINT VertexStreamZeroStride) {
    detail::check_front_entry();
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawVerticesUP")) return;
    count(detail::kDrawVerticesUP, PrimitiveType, VertexCount);
    if (detail::discard_recording()) return;
    // The *UP draws hand their vertices over: the call itself bounds what is read (the game never uses them, survey
    // §2.2).
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = detail::VertexSource{pVertexStreamZeroData.get(), VertexCount * VertexStreamZeroStride,
                                    VertexStreamZeroStride};
    r.vertex_count = VertexCount;
    detail::plan_draw(detail::device(), r);
}

void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, GuestPtr<const uint16_t> pIndexData,
                                             GuestPtr<const BYTE> pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    detail::check_front_entry();
    if (!valid_primitive(PrimitiveType, "D3DDevice_DrawIndexedVerticesUP")) return;
    count(detail::kDrawIndexedVerticesUP, PrimitiveType, VertexCount);
    if (detail::discard_recording()) return;
    if (!pIndexData || VertexCount == 0) return;
    const uint16_t* indices = pIndexData.get();
    // D3D reads up to the largest index, so that is the extent the call vouches for.
    const uint32_t largest = *std::max_element(indices, indices + VertexCount);
    detail::DrawRequest r;
    r.primitive = PrimitiveType;
    r.source = detail::VertexSource{pVertexStreamZeroData.get(), (largest + 1) * VertexStreamZeroStride,
                                    VertexStreamZeroStride};
    r.indices = indices;
    r.index_count = VertexCount;
    detail::plan_draw(detail::device(), r);
}

void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    if (d.immediate.active) xkrnl::warn_once("D3DDevice_Begin", PrimitiveType, "Begin inside Begin/End; restarted");
    d.immediate = detail::ImmediateDraw{};
    d.immediate.active = true;
    d.immediate.primitive = PrimitiveType;
}

void XBOXAPI D3DDevice_SetVertexData2f(INT Register, float a, float b) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData2f", 0, "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
    const float v[4] = {a, b, 0.0f, 1.0f};   // the 2-component form leaves z = 0, w = 1
    write_register(d.immediate, Register, v, "D3DDevice_SetVertexData2f");
}

void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float a, float b, float c, float dd) {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_SetVertexData4f", DWORD(Register), "vertex data outside Begin/End; ignored");
        return;
    }
    ++d.immediate.data_calls;
    const float v[4] = {a, b, c, dd};
    write_register(d.immediate, Register, v, "D3DDevice_SetVertexData4f");
}

void XBOXAPI D3DDevice_End() {
    detail::check_front_entry();
    detail::Device& d = detail::device();
    if (!d.immediate.active) {
        xkrnl::warn_once("D3DDevice_End", 0, "End without Begin; ignored");
        return;
    }
    // The "d3d: first Begin/End" line keeps M3a's count of SetVertexData calls.
    if (valid_primitive(d.immediate.primitive, "D3DDevice_End")) {
        count(detail::kDrawBeginEnd, d.immediate.primitive, d.immediate.data_calls);
        if (!detail::discard_recording()) detail::plan_immediate(d);
    }
    d.immediate = detail::ImmediateDraw{};
}

}  // namespace xd3d8
