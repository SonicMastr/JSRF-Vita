// The primitive batch's methods: its stream and shader setup, and the draws (render.h). Disassembly
// 0x00155B20-0x00156042. Every draw adds to the statistics block at [0x002650EC] first (+8 the primitives, +0xC one
// draw) and then calls the XDK, so a draw that is stopped in the XDK has already been counted, as in the original.
#include "game/global.h"
#include "game/guest.h"
#include "render/render.h"

namespace game::render {

namespace {

PrimitiveBatch* batch(xmem::GuestAddr self) {
    return xmem::host<PrimitiveBatch>(self);
}

// MOV ECX,[0x002650EC]; ADD [ECX+8],primitives; MOV ECX,[0x002650EC]; INC [ECX+0xC]. The pointer is read again for
// the second update, as the original does.
void count_draw(uint32_t primitives) {
    xmem::host<Statistics>(global<xmem::GuestAddr>(kStatisticsPointer))->primitives += primitives;
    xmem::host<Statistics>(global<xmem::GuestAddr>(kStatisticsPointer))->draws += 1;
}

// D3DDevice_DrawVertices(type, 0, count): PUSH count; PUSH 0; PUSH type; CALL 0x00199300.
void draw_vertices(uint32_t type, uint32_t count) {
    guest::call_stdcall(xdk::kDrawVertices, {type, 0, count});
}

// SetIndices(index_buffer, 0), then DrawIndexedVertices(type, count, data): the index data is the address D3D's
// SetIndices left at 0x0019DED4 (read after the SetIndices call, as the original reads it), plus `data_offset` bytes.
void draw_indexed(xmem::GuestAddr index_buffer, uint32_t type, uint32_t count, uint32_t data_offset) {
    guest::call_stdcall(xdk::kSetIndices, {index_buffer, 0});
    const uint32_t data = global<uint32_t>(kIndexDataShadow) + data_offset;
    guest::call_stdcall(xdk::kDrawIndexedVertices, {type, count, data});
}

}  // namespace

// 0x00155B20: MOV EAX,[ESP+4]; MOV ECX,[EAX+0x10]; MOV EDX,[EAX+4]; MOV EAX,[ESP+8]; PUSH ECX; PUSH EDX; PUSH EAX;
// CALL 0x001900D0 (D3DDevice_SetStreamSource(stream, buffer, stride)); XOR EAX,EAX.
uint32_t set_stream_source(xmem::GuestAddr self, uint32_t stream) {
    const PrimitiveBatch* b = batch(self);
    const uint32_t stride = b->stride;
    const xmem::GuestAddr buffer = b->vertex_buffer;
    guest::call_stdcall(xdk::kSetStreamSource, {stream, buffer, stride});
    return 0;
}

// 0x00155B40: [0x00264C18] != 0 returns 1 (0x00155B6F). Otherwise the current shader (0x00264C1C) is read before the
// batch's, and a different one is set and recorded, the batch's shader read again for the record.
uint32_t set_vertex_shader(xmem::GuestAddr self) {
    if (global<uint32_t>(kVertexShaderBlocked) != 0) return 1;
    const uint32_t current = global<uint32_t>(kCurrentVertexShader);
    const uint32_t wanted = batch(self)->vertex_shader;
    if (current != wanted) {
        guest::call_stdcall(xdk::kSetVertexShader, {wanted});
        global<uint32_t>(kCurrentVertexShader) = batch(self)->vertex_shader;
    }
    return 0;
}

// 0x00155B80: n = vertex_count - 2 triangles of a strip (ADD [stats+8],n), then DrawVertices(6, 0, n + 2).
uint32_t draw_triangle_strip_all(xmem::GuestAddr self) {
    const uint32_t triangles = batch(self)->vertex_count - 2;
    count_draw(triangles);
    draw_vertices(kTriangleStrip, triangles + 2);
    return 0;
}

// 0x00155BC0: MOV EAX,0xAAAAAAAB; MUL [self+0x14]; SHR EDX,1: the vertex count divided by 3, rounded down (the high
// word of count * 0xAAAAAAAB, halved, is count / 3 for every 32-bit count). The vertices sent are triangles * 3.
uint32_t draw_triangle_list_all(xmem::GuestAddr self) {
    const uint32_t triangles = uint32_t((uint64_t(batch(self)->vertex_count) * 0xAAAAAAABull) >> 33);
    count_draw(triangles);
    draw_vertices(kTriangleList, triangles * 3);
    return 0;
}

// 0x00155C00: n triangles of a strip are n + 2 vertices.
uint32_t draw_triangle_strip_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kTriangleStrip, n + 2);
    return 0;
}

// 0x00155C30: n triangles of a list are n * 3 vertices (LEA EAX,[EAX+EAX*2]).
uint32_t draw_triangle_list_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kTriangleList, n * 3);
    return 0;
}

// 0x00155C70: the quads are vertex_count >> 2 (the statistics), and the vertex count is sent as the batch holds it,
// read again after the statistics are updated (MOV EAX,[EAX+0x14] at 0x00155C92).
uint32_t draw_quad_list_all(xmem::GuestAddr self) {
    count_draw(batch(self)->vertex_count >> 2);
    draw_vertices(kQuadList, batch(self)->vertex_count);
    return 0;
}

// 0x00155CB0: n quads are n * 4 vertices (LEA EAX,[ECX*4]).
uint32_t draw_quad_list_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kQuadList, n * 4);
    return 0;
}

// 0x00155CE0: vertex_count - 1 lines of a strip, then all vertex_count vertices.
uint32_t draw_line_strip_all(xmem::GuestAddr self) {
    const uint32_t lines = batch(self)->vertex_count - 1;
    count_draw(lines);
    draw_vertices(kLineStrip, lines + 1);
    return 0;
}

// 0x00155D20: vertex_count >> 1 lines; the vertices sent are lines * 2 (LEA ECX,[EAX+EAX]), so an odd last vertex is
// not sent.
uint32_t draw_line_list_all(xmem::GuestAddr self) {
    const uint32_t lines = batch(self)->vertex_count >> 1;
    count_draw(lines);
    draw_vertices(kLineList, lines * 2);
    return 0;
}

// 0x00155D60: one point per vertex.
uint32_t draw_point_list_all(xmem::GuestAddr self) {
    const uint32_t points = batch(self)->vertex_count;
    count_draw(points);
    draw_vertices(kPointList, points);
    return 0;
}

// 0x00155DA0: n lines of a strip are n + 1 vertices.
uint32_t draw_line_strip_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kLineStrip, n + 1);
    return 0;
}

// 0x00155DD0: n lines of a list are n * 2 vertices.
uint32_t draw_line_list_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kLineList, n * 2);
    return 0;
}

// 0x00155E00: n points.
uint32_t draw_point_list_n(xmem::GuestAddr /*self*/, uint32_t n) {
    count_draw(n);
    draw_vertices(kPointList, n);
    return 0;
}

// 0x00155EF0: list_triangle_count triangles from the start of the index data.
uint32_t draw_indexed_list_all(xmem::GuestAddr self) {
    const uint32_t triangles = batch(self)->list_triangle_count;
    count_draw(triangles);
    draw_indexed(batch(self)->index_buffer, kTriangleList, triangles * 3, 0);
    return 0;
}

// 0x00155F90: strip_index_count - 2 triangles of a strip (the indices sent are strip_index_count).
uint32_t draw_indexed_strip_all(xmem::GuestAddr self) {
    const uint32_t triangles = batch(self)->strip_index_count - 2;
    count_draw(triangles);
    draw_indexed(batch(self)->index_buffer, kTriangleStrip, triangles + 2, 0);
    return 0;
}

// 0x00155F40: n triangles of a list, from index `start` (two bytes an index: [0x0019DED4] + start * 2).
uint32_t draw_indexed_list_n(xmem::GuestAddr self, uint32_t n, uint32_t start) {
    count_draw(n);
    draw_indexed(batch(self)->index_buffer, kTriangleList, n * 3, start * 2);
    return 0;
}

// 0x00155FE0: n triangles of a strip are n + 2 indices from `start`.
uint32_t draw_indexed_strip_n(xmem::GuestAddr self, uint32_t n, uint32_t start) {
    count_draw(n);
    draw_indexed(batch(self)->index_buffer, kTriangleStrip, n + 2, start * 2);
    return 0;
}

// 0x00155E30: PUSH flags; MOV EAX,[self+4]; PUSH data; PUSH 0; PUSH 0; PUSH EAX; CALL 0x001997C0
// (D3DVertexBuffer_Lock(buffer, 0, 0, data, flags)); XOR EAX,EAX.
uint32_t lock_vertex_buffer(xmem::GuestAddr self, uint32_t data, uint32_t flags) {
    guest::call_stdcall(xdk::kVertexBufferLock, {batch(self)->vertex_buffer, 0, 0, data, flags});
    return 0;
}

// 0x00156030: *out = [[self + 8] + 4]. It returns 0 and pops 0xC bytes (three stack dwords, the third unused).
uint32_t read_index_buffer_word(xmem::GuestAddr self, xmem::GuestAddr out, uint32_t /*unused*/) {
    const xmem::GuestAddr index_buffer = batch(self)->index_buffer;
    *xmem::host<uint32_t>(out) = *xmem::host<uint32_t>(index_buffer + 4);
    return 0;
}

}  // namespace game::render
