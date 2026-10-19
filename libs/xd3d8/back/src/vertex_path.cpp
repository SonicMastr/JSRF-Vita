// The CPU side of the vertex path (spec M3b §4.3; facts §1, §2, §6, §9; rulings R5, R7).
#include "xd3d8_back/vertex_path.h"

#include <xshader/xshader.h>
#include <xshader/vertex_output.h>

#include <cmath>
#include <cstddef>
#include <cstring>

#include "xd3d8_back/render_state_ids.h"

namespace xd3d8::detail {
namespace {

// FVF bits (XDK 4134, parser 0x0018FA90; Cxbx X_D3DFVF_*; facts §6).
constexpr DWORD kFvfPositionMask = 0x00E;   // 0x002 XYZ, 0x004 XYZRHW, 0x006-0x00E XYZB1-B5
constexpr DWORD kFvfXyz = 0x002;
constexpr DWORD kFvfXyzrhw = 0x004;
constexpr DWORD kFvfXyzb1 = 0x006;
constexpr DWORD kFvfNormal = 0x010;
constexpr DWORD kFvfDiffuse = 0x040;
constexpr DWORD kFvfSpecular = 0x080;
constexpr DWORD kFvfTexCountMask = 0xF00;
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexSizes = 0xFFFF0000;   // 2 bits per set at 16 + 2i
// Bits the XDK's parser never tests (0x1000 is on FVF 0x1118; facts §6, spec amendment 2): ignored like it does.
constexpr DWORD kFvfIgnored = 0x1000 | 0x020 | 0x001;
constexpr DWORD kFvfKnown =
    kFvfPositionMask | kFvfNormal | kFvfDiffuse | kFvfSpecular | kFvfTexCountMask | kFvfTexSizes | kFvfIgnored;
constexpr uint32_t kMaxTexSets = 4;           // v9-v12
// Floats per texture-coordinate set by its 2-bit size code: the table at 0x0019A488 (facts §6).
constexpr uint32_t kTexCoordFloats[4] = {2, 3, 4, 1};

rhi::AttribType float_type(uint32_t floats) {
    switch (floats) {
        case 1: return rhi::AttribType::Float1;
        case 2: return rhi::AttribType::Float2;
        case 3: return rhi::AttribType::Float3;
        default: return rhi::AttribType::Float4;
    }
}

void add(rhi::VertexLayout& l, rhi::AttribSlot slot, rhi::AttribType type, uint32_t offset) {
    l.attributes[l.count++] = rhi::VertexAttribute{slot, type, uint16_t(offset)};
}

float read_float(const uint8_t* p) {
    float v;
    std::memcpy(&v, p, sizeof v);   // vertex data has no alignment guarantee
    return v;
}

// D3DCOLOR bytes B, G, R, A to (R, G, B, A) in 0..1.
void read_color(const uint8_t* p, float out[4]) {
    out[0] = p[2] / 255.0f;
    out[1] = p[1] / 255.0f;
    out[2] = p[0] / 255.0f;
    out[3] = p[3] / 255.0f;
}

void set4(float out[4], float a, float b, float c, float d) {
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = d;
}

}  // namespace

rhi::VertexLayout clip_vertex_layout() {
    rhi::VertexLayout l;
    l.stride = uint16_t(sizeof(ClipVertex));
    add(l, rhi::AttribSlot::Position, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, position)));
    add(l, rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, diffuse)));
    add(l, rhi::AttribSlot::Specular, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, specular)));
    add(l, rhi::AttribSlot::Tex0, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, uv)));
    add(l, rhi::AttribSlot::Tex1, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, uv) + 16));
    add(l, rhi::AttribSlot::Tex2, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, uv) + 32));
    add(l, rhi::AttribSlot::Tex3, rhi::AttribType::Float4, uint32_t(offsetof(ClipVertex, uv) + 48));
    return l;
}

bool fvf_info(DWORD fvf, FvfInfo& info, const BackLog& log) {
    info = FvfInfo{};
    if ((fvf & ~kFvfKnown) != 0) {
        log.warn_once("fvf_layout", fvf, "an FVF with bits that are not FVF bits; draws are skipped (reason fvf)");
        return false;
    }
    const DWORD position = fvf & kFvfPositionMask;
    uint32_t offset = 0;
    if (position == kFvfXyz) {
        offset = 12;
    } else if (position == kFvfXyzrhw) {
        info.xyzrhw = true;
        offset = 16;
    } else if (position >= kFvfXyzb1) {
        // XYZB1-B4 (and 0x00E, five weights): a FLOAT3 position, then n weight floats, n = ((p - 6) >> 1) + 1. They
        // stay unused: VERTEXBLEND is always 0 in this game (facts §8).
        offset = 12 + 4 * (((position - kFvfXyzb1) >> 1) + 1);
    } else {
        log.warn_once("fvf_layout", fvf, "an FVF without a position; draws are skipped (reason fvf)");
        return false;
    }
    if (fvf & kFvfNormal) {
        info.normal = int(offset);
        offset += 12;
    }
    if (fvf & kFvfDiffuse) {
        info.diffuse = int(offset);
        offset += 4;
    }
    if (fvf & kFvfSpecular) {
        info.specular = int(offset);
        offset += 4;
    }
    info.tex_count = (fvf & kFvfTexCountMask) >> kFvfTexCountShift;
    if (info.tex_count > kMaxTexSets) {
        log.warn_once("fvf_layout", fvf, "an FVF with more than four texture-coordinate sets; draws are skipped "
                                            "(reason fvf)");
        return false;
    }
    for (uint32_t i = 0; i < info.tex_count; ++i) {
        info.tex_offset[i] = offset;
        info.tex_floats[i] = kTexCoordFloats[(fvf >> (16 + 2 * i)) & 3];
        offset += 4 * info.tex_floats[i];
    }
    info.stride = offset;
    return true;
}

rhi::VertexLayout fvf_vertex_layout(const FvfInfo& info) {
    rhi::VertexLayout l;
    l.stride = uint16_t(info.stride);
    add(l, rhi::AttribSlot::Position, info.xyzrhw ? rhi::AttribType::Float4 : rhi::AttribType::Float3, 0);
    if (info.normal >= 0) add(l, rhi::AttribSlot::Normal, rhi::AttribType::Float3, uint32_t(info.normal));
    if (info.diffuse >= 0) add(l, rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, uint32_t(info.diffuse));
    if (info.specular >= 0) add(l, rhi::AttribSlot::Specular, rhi::AttribType::UByte4Norm, uint32_t(info.specular));
    // Sets 0-3 into Tex0-Tex3. The fixed vertex program picks stages 0 and 1's coordinates from Tex0/Tex1 by their
    // TexSource; stages 2 and 3 read Tex2 and Tex3 as they are (spec M5-D5).
    const rhi::AttribSlot uv_slots[4] = {rhi::AttribSlot::Tex0, rhi::AttribSlot::Tex1, rhi::AttribSlot::Tex2,
                                         rhi::AttribSlot::Tex3};
    for (uint32_t i = 0; i < info.tex_count && i < 4; ++i)
        add(l, uv_slots[i], float_type(info.tex_floats[i]), info.tex_offset[i]);
    return l;
}

bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout, const BackLog& log) {
    FvfInfo info;
    if (!fvf_info(fvf, info, log)) return false;
    layout = fvf_vertex_layout(info);
    return true;
}

void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4]) {
    // w away from 0 and infinity by its sign, -0 to -2^-64 (xemu clampAwayZeroInf; facts §2, §4): the interpreter's
    // own rule, so rcc and oPos.w can never disagree. NaN stays NaN: garbage vertices (survey §7) may draw garbage,
    // never crash.
    // The NV2A's subpixel grid: window x and y are truncated to 1/16 pixel (xemu roundScreenCoords,
    // trunc(pos * 16) / 16; facts §2). With the 0.53125 bias, an integer D3D x lands exactly on x + 0.5, the pixel
    // centre on D3D12 as on the NV2A.
    xshader::window_to_clip(hw, width, height, zscale, clip);
}

void xyzrhw_to_clip(const float xyzrhw[4], float width, float height, float zscale, float clip[4]) {
    // The XDK's pass-through program (0x0019A3C8, facts §1): rcp of rhw (unclamped; hw_to_clip clamps like xemu), and
    // (x, y) * aa + sso with aa = 1 (no multisampling) and sso = 0.53125.
    const float hw[4] = {xyzrhw[0] + kScreenSpaceOffset, xyzrhw[1] + kScreenSpaceOffset, xyzrhw[2] * zscale,
                         1.0f / xyzrhw[3]};
    hw_to_clip(hw, width, height, zscale, clip);
}

float depth_scale_for(DWORD code) {
    switch (code) {
        case 0x2A: case 0x2E: return 16777215.0f;   // D24S8, LIN_D24S8: 0x4B7FFFFF
        // FUN_00192D90 jumps through an 8-entry table at 0x00192DD8 indexed by code - 0x2A: the four swizzled codes
        // 0x2A-0x2D and their linear twins 0x2E-0x31 share one handler each.
        case 0x2C: case 0x30: return 65535.0f;      // D16, LIN_D16: 0x477FFF00
        case 0x2B: case 0x2F: return 1.0e30f;       // F24S8, LIN_F24S8: 0x7149F2CA
        case 0x2D: case 0x31: return 511.9375f;     // F16, LIN_F16: 0x43FFF800 = 2^8 x 1.99975586
        default:
            // No depth target, or a format FUN_00192D90 has no entry for here: the D24S8 scale. XYZRHW depth does not
            // depend on it (z_hw / zscale = z).
            return 16777215.0f;
    }
}

void xyzrhw_vertex(const uint8_t* vertex, const FvfInfo& info, const uint32_t tex_set[4], float width, float height,
                   float zscale, ClipVertex& out) {
    const float xyzrhw[4] = {read_float(vertex), read_float(vertex + 4), read_float(vertex + 8),
                             read_float(vertex + 12)};
    xyzrhw_to_clip(xyzrhw, width, height, zscale, out.position);
    if (info.diffuse >= 0) read_color(vertex + info.diffuse, out.diffuse);
    else set4(out.diffuse, 1, 1, 1, 1);
    if (info.specular >= 0) read_color(vertex + info.specular, out.specular);
    else set4(out.specular, 0, 0, 0, 0);
    for (int n = 0; n < 4; ++n) {
        float* uv = out.uv[n];
        set4(uv, 0, 0, 0, 1);
        const uint32_t set = tex_set[n];
        if (set >= info.tex_count) continue;
        for (uint32_t k = 0; k < info.tex_floats[set] && k < 4; ++k)
            uv[k] = read_float(vertex + info.tex_offset[set] + 4 * k);
    }
}

PrimConversion convert_primitive(DWORD d3dpt, rhi::Prim& prim) {
    switch (d3dpt) {
        case 1: prim = rhi::Prim::PointList; return PrimConversion::Direct;       // drawn as points of size 1
        case 2: prim = rhi::Prim::LineList; return PrimConversion::Direct;
        case 3: prim = rhi::Prim::LineStrip; return PrimConversion::LineLoopToStrip;
        case 4: prim = rhi::Prim::LineStrip; return PrimConversion::Direct;
        case 5: prim = rhi::Prim::TriangleList; return PrimConversion::Direct;
        case 6: prim = rhi::Prim::TriangleStrip; return PrimConversion::Direct;
        case 7: prim = rhi::Prim::TriangleList; return PrimConversion::FanToTriangles;
        case 8: prim = rhi::Prim::TriangleList; return PrimConversion::QuadListToTriangles;
        case 9: prim = rhi::Prim::TriangleList; return PrimConversion::QuadStripToTriangles;
        case 10: prim = rhi::Prim::TriangleList; return PrimConversion::FanToTriangles;
        default: return PrimConversion::Unsupported;
    }
}

void converted_indices(PrimConversion conversion, uint32_t count, std::vector<uint16_t>& out,
                       const uint16_t* source, uint16_t base) {
    out.clear();
    const auto index = [source, base](uint32_t position) {
        return source ? uint16_t(source[position] - base) : uint16_t(position);
    };
    // OpenGL 1.3 §2.6.1, mapped to NV097 opcodes in M3b facts §9. Map each 32-bit input position before
    // narrowing; narrowing positions first would wrap a long indexed loop/fan/quad list at input65536.
    if (conversion == PrimConversion::LineLoopToStrip) {
        if (count < 2) return;
        for (uint32_t i = 0; i < count; ++i) out.push_back(index(i));
        out.push_back(index(0));
    } else if (conversion == PrimConversion::FanToTriangles) {
        if (count < 3) return;
        for (uint32_t i = 1; i < count - 1; ++i) out.insert(out.end(), {index(0), index(i), index(i + 1)});
    } else if (conversion == PrimConversion::QuadListToTriangles ||
               conversion == PrimConversion::QuadStripToTriangles) {
        if (count < 4) return;
        const bool strip = conversion == PrimConversion::QuadStripToTriangles;
        const uint32_t step = strip ? 2 : 4;
        for (uint32_t i = 0; i <= count - 4; i += step) {
            const uint16_t a = index(i), b = index(i + 1);
            const uint16_t c = index(i + (strip ? 3 : 2)), d = index(i + (strip ? 2 : 3));
            out.insert(out.end(), {a, b, c, a, c, d});
        }
    }
}

uint32_t converted_index_count(PrimConversion conversion, uint32_t count) {
    // converted_indices's loops, counted: a loop closes with its first index again; a fan has a triangle per vertex
    // past the second; quads (every 4 inputs) and quad strips (every 2, from 4) make two triangles each.
    switch (conversion) {
        case PrimConversion::Direct: return count;
        case PrimConversion::LineLoopToStrip: return count < 2 ? 0 : count + 1;
        case PrimConversion::FanToTriangles: return count < 3 ? 0 : 3 * (count - 2);
        case PrimConversion::QuadListToTriangles: return count < 4 ? 0 : 6 * ((count - 4) / 4 + 1);
        case PrimConversion::QuadStripToTriangles: return count < 4 ? 0 : 6 * ((count - 4) / 2 + 1);
        case PrimConversion::Unsupported: break;
    }
    return 0;
}

void quad_list_indices(uint32_t vertex_count, std::vector<uint16_t>& out) {
    converted_indices(PrimConversion::QuadListToTriangles, vertex_count, out);
}

void fan_indices(uint32_t vertex_count, std::vector<uint16_t>& out) {
    converted_indices(PrimConversion::FanToTriangles, vertex_count, out);
}

uint32_t drawable_count(rhi::Prim prim, uint32_t count) {
    switch (prim) {
        case rhi::Prim::TriangleList: return count - count % 3;
        case rhi::Prim::LineList: return count - count % 2;
        case rhi::Prim::TriangleStrip: return count >= 3 ? count : 0;
        case rhi::Prim::LineStrip: return count >= 2 ? count : 0;
        case rhi::Prim::PointList: return count;
    }
    return 0;
}

}  // namespace xd3d8::detail
