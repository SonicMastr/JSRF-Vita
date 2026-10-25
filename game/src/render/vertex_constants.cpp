// The render library's vertex shader constant dispatcher, 0x0014DB70 (render.h), with the helpers it alone calls:
// 0x0014DA30 (the clip rows), 0x0014DB40 (three dot products and a normalization), 0x00186950 and 0x00186990 (the
// light block's products). Disassembly 0x0014DB70-0x0014E136, its jump tables 0x0014E13C (kinds 1-7), 0x0014E158 with
// the byte index 0x0014E17C (kinds 0x10-0x80; every other index of the byte table is the error entry 0x0014DCE5).
// The chain is whole: the transposed copy, the dot products and the normalization are C++ calls (no registry, no
// bridge); only the render context's virtual method and the XDK's SetVertexShaderConstant go through the guest-call
// registry.
#include "game/global.h"
#include "game/guest.h"
#include "game/sse_arithmetic.h"
#include "math/math.h"
#include "render/render.h"

namespace game::render {

namespace {

constexpr xmem::GuestAddr kClipRows = 0x00264C20;       // 0x0014DA30 writes the sixteen floats from here
constexpr xmem::GuestAddr kLightScaled = 0x00264C70;    // kind 0x200's vectors (0x00264C60-0x00264C9F)
constexpr xmem::GuestAddr kLightFactorA = 0x00264CA4;
constexpr xmem::GuestAddr kLightFactorB = 0x00264CB4;

// One D3DDevice_SetVertexShaderConstant(register, data, count): PUSH count; PUSH data; PUSH register; CALL 0x001905F0.
void set_constant(uint32_t reg, xmem::GuestAddr data, uint32_t count) {
    if (g_vertex_constant_sink) {
        g_vertex_constant_sink(int32_t(reg), data, count);
        return;
    }
    guest::call_stdcall(xdk::kSetVertexShaderConstant, {reg, data, count});
}

// MOV EAX,[0x002650D8]; MOV EDX,[EAX+0x64]; MOV EAX,[EDX]: the world matrix, reached through the context's link. Read
// afresh at every use, as the original does after each call.
xmem::GuestAddr world_matrix() {
    const xmem::GuestAddr context = global<xmem::GuestAddr>(kRenderContextPointer);
    const xmem::GuestAddr link = global<xmem::GuestAddr>(context + 0x64);
    return global<xmem::GuestAddr>(link);
}

// 0x00186950 (fastcall ECX = out, EDX = a, one stack argument b): out = a * b per component, `a` the destination
// operand of each MULSS (SSE's NaN rule takes the destination's NaN first).
void multiply3(xmem::GuestAddr out, xmem::GuestAddr a, xmem::GuestAddr b) {
    for (uint32_t i = 0; i < 3; ++i)
        global<float>(out + 4 * i) = sse_multiply(global<float>(a + 4 * i), global<float>(b + 4 * i));
}

// 0x00186990 (fastcall ECX = out, EDX = a, stack arguments b and c): out = a * b + c per component (MULSS, ADDSS).
void multiply_add3(xmem::GuestAddr out, xmem::GuestAddr a, xmem::GuestAddr b, xmem::GuestAddr c) {
    for (uint32_t i = 0; i < 3; ++i) {
        const float product = sse_multiply(global<float>(a + 4 * i), global<float>(b + 4 * i));
        global<float>(out + 4 * i) = sse_add(product, global<float>(c + 4 * i));
    }
}

// 0x0014DA30 (fastcall ECX = first, EDX = second; EAX stays 0x00264C20): result[4 * r + c] =
// second[4 * c + min(r, 2)] * first[{0, 5, 10, 11}[r]], and for r < 3 and c == 3 also + first[12 + r]. Each MULSS has
// the second matrix's cell as its destination operand; the fourth row multiplies the third column's cell
// (0x0014DA4A: MOVSS XMM3,XMM2 copies it before XMM2 is multiplied).
void compose_clip_rows(xmem::GuestAddr first, xmem::GuestAddr second) {
    constexpr uint32_t kDiagonal[4] = {0, 5, 10, 11};
    for (uint32_t row = 0; row < 4; ++row) {
        for (uint32_t column = 0; column < 4; ++column) {
            const float cell = global<float>(second + 4 * (4 * column + (row < 2 ? row : 2)));
            float value = sse_multiply(cell, global<float>(first + 4 * kDiagonal[row]));
            if (column == 3 && row < 3) value = sse_add(value, global<float>(first + 4 * (12 + row)));
            global<float>(kClipRows + 4 * (4 * row + column)) = value;
        }
    }
}

// 0x0014DB40 (registers: EDI the matrix, EBX the vector, ESI the destination): dest[i] = (float)dot(matrix row i,
// vector) for the rows at +0, +0x10 and +0x20, each dot product an x87 value stored as a float (FSTP dword), then the
// destination normalized in place (a tail jump to 0x0014C410).
void dots_normalized(xmem::GuestAddr matrix, xmem::GuestAddr vector, xmem::GuestAddr destination) {
    for (uint32_t row = 0; row < 3; ++row) {
        const double d = math::dot(xmem::host<Vector3>(matrix + 0x10 * row), xmem::host<Vector3>(vector));
        global<float>(destination + 4 * row) = float(d);
    }
    math::normalize(xmem::host<Vector3>(destination), xmem::host<Vector3>(destination));
}

// kinds 0x50 and 0x60: the dots against one vector, set in one register.
void set_dotted(uint32_t reg, xmem::GuestAddr vector) {
    dots_normalized(world_matrix(), vector, kConstantStaging);
    set_constant(reg, kConstantStaging, 1);
}

// kinds 0x1000-0x3000: a column of the world matrix, four cells, copied as dwords.
void set_column(uint32_t reg, uint32_t first_cell) {
    const xmem::GuestAddr matrix = world_matrix();
    for (uint32_t i = 0; i < 4; ++i)
        global<uint32_t>(kConstantStaging + 4 * i) = global<uint32_t>(matrix + 4 * (first_cell + 4 * i));
    set_constant(reg, kConstantStaging, 1);
}

// kinds 0x4000-0x6000: the first three cells of a column, normalized (the fourth staged dword is left as it was).
void set_column_normalized(uint32_t reg, uint32_t first_cell) {
    const xmem::GuestAddr matrix = world_matrix();
    for (uint32_t i = 0; i < 3; ++i)
        global<uint32_t>(kConstantStaging + 4 * i) = global<uint32_t>(matrix + 4 * (first_cell + 4 * i));
    math::normalize(xmem::host<Vector3>(kConstantStaging), xmem::host<Vector3>(kConstantStaging));
    set_constant(reg, kConstantStaging, 1);
}

// The context's slot +0x68 fills the staging with a matrix: (context, which, destination, flag).
void fetch_matrix(uint32_t which, uint32_t flag) {
    const xmem::GuestAddr context = global<xmem::GuestAddr>(kRenderContextPointer);
    const xmem::GuestAddr target = guest::virtual_target(context, 0x68);
    // Spec M22-R8: the slot holds get_transform (0x001542A0) in the shipped game; a C++ call of the same function skips
    // the registry. Any other target (a test's, another object's) goes through it as before.
    if (target == kGetTransformEntry) {
        get_transform(context, which, kConstantStaging, flag);
        return;
    }
    guest::call_stdcall(target, {context, which, kConstantStaging, flag});
}

uint32_t matrix_kind(uint32_t reg, uint32_t kind) {
    switch (kind) {
        case 1:
            // 0x0014DB9D-0x0014DBD8: the matrix, then the clip rows from it and the world matrix; four registers.
            fetch_matrix(1, 0);
            compose_clip_rows(kConstantStaging, world_matrix());
            set_constant(reg, kClipRows, 4);
            return 0;
        case 2:
            // 0x0014DBDB: the transposed world matrix (0x00154360 with the context as `self`).
            copy_transposed_transform(global<xmem::GuestAddr>(kRenderContextPointer),
                                      xmem::host<Matrix4>(kConstantStaging));
            set_constant(reg, kConstantStaging, 4);
            return 0;
        case 3: fetch_matrix(1, 1); break;
        case 4: fetch_matrix(6, 1); break;
        case 5: fetch_matrix(7, 1); break;
        case 6: fetch_matrix(8, 1); break;
        case 7: fetch_matrix(9, 1); break;
        default: return kInvalidArgument;
    }
    set_constant(reg, kConstantStaging, 4);
    return 0;
}

uint32_t vector_kind(uint32_t reg, uint32_t kind) {
    switch (kind) {
        case 0x10:
            set_constant(reg, kConstantPlaneA, 1);
            set_constant(reg + 1, kConstantPlaneB, 1);
            set_constant(reg + 2, kConstantPlaneC, 1);
            set_constant(reg + 3, kConstantPlaneD, 1);
            return 0;
        case 0x20:
            set_constant(reg, kConstantPlaneA, 1);
            set_constant(reg + 1, kConstantPlaneB, 1);
            dots_normalized(world_matrix(), kConstantPlaneC, kConstantStaging);
            set_constant(reg + 2, kConstantStaging, 1);
            dots_normalized(world_matrix(), kConstantPlaneD, kConstantStaging);
            set_constant(reg + 3, kConstantStaging, 1);
            return 0;
        case 0x30: set_constant(reg, kConstantPlaneC, 1); return 0;
        case 0x40: set_constant(reg, kConstantPlaneD, 1); return 0;
        case 0x50: set_dotted(reg, kConstantPlaneC); return 0;
        case 0x60: set_dotted(reg, kConstantPlaneD); return 0;
        case 0x70: set_constant(reg, kConstantPlaneA, 1); return 0;
        case 0x80: set_constant(reg, kConstantPlaneB, 1); return 0;
        default: return kInvalidArgument;
    }
}

uint32_t light_kind(uint32_t reg, uint32_t kind) {
    const xmem::GuestAddr block = global<xmem::GuestAddr>(kLightBlockPointer);
    if (kind == 0x100) {
        set_constant(reg, block, 5);
        return 0;
    }
    if (kind != 0x200) return kInvalidArgument;
    // 0x0014DE85-0x0014DEFC. The block is read through the pointer loaded once (ESI).
    multiply_add3(kConstantStaging, kConstantPlaneB, block + 0x10, block + 0x30);
    multiply3(kLightScaled, block, kLightFactorA);
    global<uint32_t>(0x00264C7C) = global<uint32_t>(block + 0xC);
    multiply3(0x00264C80, block + 0x20, kLightFactorB);
    global<uint32_t>(0x00264C90) = global<uint32_t>(block + 0x40);
    global<uint32_t>(0x00264C94) = global<uint32_t>(block + 0x44);
    global<uint32_t>(0x00264C98) = global<uint32_t>(block + 0x48);
    global<uint32_t>(0x00264C9C) = 0;
    set_constant(reg, kConstantStaging, 4);
    return 0;
}

uint32_t column_kind(uint32_t reg, uint32_t kind) {
    switch (kind) {
        case 0x1000: set_column(reg, 0); return 0;
        case 0x2000: set_column(reg, 1); return 0;
        case 0x3000: set_column(reg, 2); return 0;
        case 0x4000: set_column_normalized(reg, 0); return 0;
        case 0x5000: set_column_normalized(reg, 1); return 0;
        case 0x6000: set_column_normalized(reg, 2); return 0;
        default: return kInvalidArgument;
    }
}

}  // namespace

uint32_t set_vertex_constants(xmem::GuestAddr /*self*/, uint32_t first_register, xmem::GuestAddr data, uint32_t kind) {
    // 0x0014DB73-0x0014DB7B: a data pointer is passed to D3D as is, `kind` being the register count.
    if (data != 0) {
        set_constant(first_register, data, kind);
        return 0;
    }
    if ((kind & 0xF) != 0) return matrix_kind(first_register, kind);      // 0x0014DB84: TEST AL,0xF
    if ((kind & 0xF0) != 0) return vector_kind(first_register, kind);     // 0x0014DCF1: TEST AL,0xF0
    if ((kind & 0xF00) != 0) return light_kind(first_register, kind);     // 0x0014DE66: TEST AH,0xF
    if ((kind & 0xF000) != 0) return column_kind(first_register, kind);   // 0x0014DF25: TEST AH,0xF0
    return kInvalidArgument;
}

}  // namespace game::render
