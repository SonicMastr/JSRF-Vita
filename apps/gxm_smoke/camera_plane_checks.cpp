#include "camera_plane_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>
#include <xshader/xshader.h>

#include "microcode_builder.h"   // tests/xshader: NV2A microcode from field values (facts note §3)
#include "smoke_log.h"

namespace {
using namespace rhi;
namespace xt = xshader_test;

constexpr TextureId kTarget = 962000;   // apart from the other families' textures
constexpr double kWidth = 640, kHeight = 480;
// A fixed-function draw's viewport starts at the NV2A screen-space offset (xd3d8 draw_state.cpp viewport), as in the
// raster offset family.
constexpr double kScreenSpaceOffset = 0.53125;

// The camera: D3D's left-handed view space (x right, y up, z forward) with the eye at the origin, and a perspective
// projection with a 90-degree vertical field of view, aspect 4:3, near 0.5 and far 100 (D3DXMatrixPerspectiveFovLH's
// matrix, row vectors): clip = (0.75 x, y, q z - q n, z) with q = f / (f - n). The near plane is z = 0.5: a vertex at
// z < 0 is behind the camera and has w < 0.
constexpr double kNear = 0.5, kFar = 100.0;
constexpr double kQ = kFar / (kFar - kNear);

struct Clip {
    double x, y, z, w;
};
struct View {
    double x, y, z;
};
Clip project(const View& v) { return {0.75 * v.x, v.y, kQ * v.z - kQ * kNear, v.z}; }

// The floor y = -1 under the camera, two units either side and from 6 in front of the camera to 2 behind it, turned by
// `degrees` about the vertical axis. As a strip: far left, far right, near left, near right; its two triangles (strip
// order: 0 1 2, then 2 1 3) are clockwise on the screen seen from above, the side the camera sees.
std::array<View, 4> floor_corners(double degrees) {
    const double a = degrees * 3.14159265358979323846 / 180.0, c = std::cos(a), s = std::sin(a);
    const double local[4][2] = {{-2, 6}, {2, 6}, {-2, -2}, {2, -2}};   // (x, z) before the turn
    std::array<View, 4> out{};
    for (int i = 0; i < 4; ++i)
        out[i] = View{local[i][0] * c + local[i][1] * s, -1.0, -local[i][0] * s + local[i][1] * c};
    return out;
}

// The raster offset family's NV2A program (mov oPos, v0; mov oD0, c[-96]; mov oT0, v1), so the bank needs no new
// program: v0 is the window position and clip w the NV2A program leaves (facts note §2), c[-96] white.
std::vector<uint32_t> nv2a_words() {
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput; position.input = 0;
    position.out_mask = 15; position.out_address = xt::output_address(0);
    xt::Fields colour;
    colour.mac = xt::kMacMov; colour.a_mux = xt::kMuxConstant; colour.constant = 0;   // c[-96]
    colour.out_mask = 15; colour.out_address = xt::output_address(3);
    xt::Fields uv;
    uv.mac = xt::kMacMov; uv.a_mux = xt::kMuxInput; uv.input = 1;
    uv.out_mask = 15; uv.out_address = xt::output_address(9); uv.final = 1;
    return xt::program({xt::encode(position), xt::encode(colour), xt::encode(uv)});
}

enum class Path { Nv2a, PreTransformed, FixedFunction };
const char* path_name(Path path) {
    return path == Path::Nv2a ? "NV2A" : path == Path::PreTransformed ? "pre-transformed" : "fixed-function";
}
const char* cull_name(CullMode cull) {
    return cull == CullMode::None ? "no culling" : cull == CullMode::Back ? "back faces culled" : "front faces culled";
}

// Draws the floor in white on opaque black, into the back buffer (target 0) or the colour target, and reads the image.
bool draw_floor(SmokeRenderer& backend, const std::array<View, 4>& floor, Path path, CullMode cull, TextureId target,
                unsigned frame_number, ColorImage& image, std::string& err) {
    FrameList frame;
    frame.begin_frame(62000 + frame_number);
    ClearOp clear;
    clear.color = true;   // opaque black
    frame.begin_pass(Target{target, 0}, clear);
    DrawCall draw;
    float vertices[4][8];
    for (unsigned i = 0; i < 4; ++i) {
        const Clip c = project(floor[i]);
        float* v = vertices[i];
        if (path == Path::Nv2a) {
            // The window position the XDK's program tail leaves (facts note §2): clip / w through the 640x480 viewport,
            // with no screen-space offset and a depth scale of 1, and w itself. Behind the camera w < 0, so the window
            // position is the mirrored one; the renderer's tail multiplies it back by w (nv2a_vertex_cg.cpp).
            v[0] = float((c.x / c.w + 1.0) * kWidth / 2);
            v[1] = float((1.0 - c.y / c.w) * kHeight / 2);
            v[2] = float(c.z / c.w);
            v[3] = float(c.w);
        } else if (path == Path::PreTransformed) {
            v[0] = float(c.x); v[1] = float(c.y); v[2] = float(c.z); v[3] = float(c.w);   // D3D clip space
        } else {
            v[0] = float(floor[i].x); v[1] = float(floor[i].y); v[2] = float(floor[i].z); v[3] = 1.0f;   // view space
        }
        v[4] = 0; v[5] = 0; v[6] = 0; v[7] = 1;
    }
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.prim = Prim::TriangleStrip;
    draw.count = 4;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    draw.pipeline.cull = cull;   // front_face stays Clockwise, as xd3d8 sets it (draw_state.cpp map_cull)
    if (path == Path::Nv2a) {
        // The compact NV2A layout: v0 and v1 (M16-D3), the raster offset family's program and limits.
        draw.program.vertex = VertexMode::Nv2a;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
        xshader::VertexGlslLimits limits;
        limits.constants = 192;
        limits.relative_constants = true;
        limits.arithmetic = xshader::VertexArithmetic::Bounded;
        limits.declared_inputs = 0x0003;
        const std::vector<uint32_t> words = nv2a_words();
        std::string reason;
        auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
        if (!snapshot) { err = "GXM camera plane: NV2A program refused: " + reason; return false; }
        float constants[192][4] = {};
        for (float& lane : constants[0]) lane = 1.0f;   // c[-96]: white
        draw.vertex_data = VertexDrawData::create(snapshot, constants, float(kWidth), float(kHeight), 1.0f, reason, false);
        if (!draw.vertex_data) { err = "GXM camera plane: draw data refused: " + reason; return false; }
    } else {
        draw.program.vertex = path == Path::FixedFunction ? VertexMode::FixedFunction : VertexMode::PreTransformed;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        draw.layout.attributes[1] = {AttribSlot::Tex0, AttribType::Float4, 16};
        if (path == Path::FixedFunction) {
            // WORLD*VIEW*PROJECTION is the projection alone (view space is world space here), row-major for row vectors:
            // clip = (x, y, z, 1) * M.
            float* m = draw.vertex_uniforms.world_view_proj;
            for (unsigned k = 0; k < 16; ++k) m[k] = 0.0f;
            m[0] = 0.75f;
            m[5] = 1.0f;
            m[10] = float(kQ);
            m[11] = 1.0f;
            m[14] = float(-kQ * kNear);
            draw.viewport = Viewport{float(kScreenSpaceOffset), float(kScreenSpaceOffset), 640, 480, 0, 1};
        }
    }
    // Colour from the diffuse: white (the raster offset family's untextured draw).
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].alpha_op = StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = StageArg::Diffuse;
    draw.program.stages[0].alpha_arg1 = StageArg::Diffuse;
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    if (!backend.execute(frame, err)) return false;
    frame.reset();
    return backend.read_image(target, image, err);
}

// A convex polygon on the screen (pixels, y down) and where a point lies against it, with a margin.
enum class Side { Inside, Outside, Edge };
struct Polygon {
    std::vector<std::array<double, 2>> points;
    double signed_area = 0;   // positive: clockwise on the screen (y down)
};
Side classify(const Polygon& p, double x, double y, double margin) {
    if (p.points.size() < 3) return Side::Outside;
    const double sign = p.signed_area > 0 ? 1.0 : -1.0;
    double nearest = 1e300;
    for (size_t i = 0; i < p.points.size(); ++i) {
        const auto& a = p.points[i];
        const auto& b = p.points[(i + 1) % p.points.size()];
        const double ex = b[0] - a[0], ey = b[1] - a[1];
        const double length = std::sqrt(ex * ex + ey * ey);
        if (length == 0) continue;
        // Distance from the edge, positive on the polygon's inner side.
        const double distance = sign * (ex * (y - a[1]) - ey * (x - a[0])) / length;
        nearest = std::min(nearest, distance);
    }
    return nearest > margin ? Side::Inside : nearest < -margin ? Side::Outside : Side::Edge;
}
void finish(Polygon& p) {
    p.signed_area = 0;
    for (size_t i = 0; i < p.points.size(); ++i) {
        const auto& a = p.points[i];
        const auto& b = p.points[(i + 1) % p.points.size()];
        p.signed_area += 0.5 * (a[0] * b[1] - b[0] * a[1]);
    }
}
std::array<double, 2> to_screen(double x, double y, double w, double origin) {
    return {origin + (x / w + 1.0) * kWidth / 2, origin + (1.0 - y / w) * kHeight / 2};
}

// The reference: the floor (corners in order around it: 0, 1, 3, 2) clipped in homogeneous space against the near
// plane (D3D clip z >= 0), then projected. Everything else of the frustum is the screen's edge, which sampling covers.
Polygon clipped_floor(const std::array<View, 4>& floor, double origin) {
    const int order[4] = {0, 1, 3, 2};
    std::vector<Clip> in;
    for (int i : order) in.push_back(project(floor[i]));
    std::vector<Clip> out;
    for (size_t i = 0; i < in.size(); ++i) {
        const Clip& p = in[i];
        const Clip& q = in[(i + 1) % in.size()];
        if (p.z >= 0) out.push_back(p);
        if ((p.z >= 0) != (q.z >= 0)) {
            const double t = p.z / (p.z - q.z);
            out.push_back({p.x + t * (q.x - p.x), p.y + t * (q.y - p.y), 0.0, p.w + t * (q.w - p.w)});
        }
    }
    Polygon polygon;
    for (const Clip& c : out) polygon.points.push_back(to_screen(c.x, c.y, c.w, origin));
    finish(polygon);
    return polygon;
}

// What libgxm's W clamp makes of the floor (context.h, sceGxmSetViewport): each corner divided by max(w, 1e-5), so a
// corner behind the camera goes far out along its own (x, y) direction.
Polygon clamped_floor(const std::array<View, 4>& floor, double origin) {
    const int order[4] = {0, 1, 3, 2};
    Polygon polygon;
    for (int i : order) {
        const Clip c = project(floor[i]);
        polygon.points.push_back(to_screen(c.x, c.y, std::max(c.w, 1e-5), origin));
    }
    finish(polygon);
    return polygon;
}

bool drawn_with(const Polygon& p, CullMode cull) {
    if (cull == CullMode::None) return true;
    const bool clockwise = p.signed_area > 0;
    return cull == CullMode::Back ? clockwise : !clockwise;   // rhi Back removes counter-clockwise, Front clockwise
}

}  // namespace

bool camera_plane_checks(SmokeRenderer& backend, unsigned& frames, std::string& err) {
    frames = 0;
    {
        FrameList resources;
        resources.begin_frame(62000 + frames++);
        resources.create_texture(kTarget, {TextureFormat::RGBA8, 640, 480, 1, TextureUsage::ColorTarget});
        resources.present();
        if (!backend.execute(resources, err)) return false;
    }
    constexpr unsigned kStep = 4;          // every 4th pixel each way: 19,200 a frame
    constexpr double kMargin = 2.0;        // pixels from any edge of either placement are not compared
    unsigned checked = 0, wrong = 0;
    std::string first;
    for (const double degrees : {0.0, 30.0}) {
        const std::array<View, 4> floor = floor_corners(degrees);
        // The wedge pixels (the two placements disagree): how many the GPU drew as the clipped floor says.
        unsigned wedge = 0, as_clipped = 0, as_clamped = 0;
        for (Path path : {Path::Nv2a, Path::PreTransformed, Path::FixedFunction}) {
            const double origin = path == Path::FixedFunction ? kScreenSpaceOffset : 0.0;
            const Polygon clipped = clipped_floor(floor, origin), clamped = clamped_floor(floor, origin);
            for (CullMode cull : {CullMode::None, CullMode::Back, CullMode::Front})
                for (TextureId target : {TextureId(0), kTarget}) {
                    ColorImage image;
                    if (!draw_floor(backend, floor, path, cull, target, frames++, image, err)) return false;
                    if (!backend.compares()) continue;   // collecting: nothing was drawn (smoke_renderer.h)
                    if (image.width != 640 || image.height != 480) {
                        err = "GXM camera plane: the image read back is not 640x480";
                        return false;
                    }
                    const std::string what = std::string(path_name(path)) + ", floor turned " +
                                             std::to_string(int(degrees)) + " degrees, " + cull_name(cull) + ", " +
                                             (target ? "colour target" : "back buffer");
                    unsigned case_wrong = 0;
                    for (unsigned j = kStep / 2; j < 480; j += kStep)
                        for (unsigned i = kStep / 2; i < 640; i += kStep) {
                            const double x = i + 0.5, y = j + 0.5;
                            const Side t = classify(clipped, x, y, kMargin), c = classify(clamped, x, y, kMargin);
                            if (t == Side::Edge || c == Side::Edge) continue;
                            const bool by_clip = t == Side::Inside && drawn_with(clipped, cull);
                            const bool by_clamp = c == Side::Inside && drawn_with(clamped, cull);
                            const uint8_t* px = image.rgba.data() + (size_t(j) * 640 + i) * 4;
                            const bool white = px[0] == 255 && px[1] == 255 && px[2] == 255;
                            const bool black = px[0] == 0 && px[1] == 0 && px[2] == 0;
                            if (by_clip != by_clamp) {
                                ++wedge;
                                as_clipped += white == by_clip;
                                as_clamped += white == by_clamp;
                                continue;
                            }
                            ++checked;
                            if (by_clip ? white : black) continue;
                            if (!case_wrong++ && !wrong) {
                                first = what + ": pixel " + std::to_string(i) + "," + std::to_string(j) + " expected " +
                                        (by_clip ? "white" : "black") + " got " + std::to_string(px[0]) + "," +
                                        std::to_string(px[1]) + "," + std::to_string(px[2]);
                            }
                        }
                    if (case_wrong) {
                        smoke_log("GXM camera plane: %s: %u pixels differ\n", what.c_str(), case_wrong);
                        wrong += case_wrong;
                    }
                }
        }
        if (backend.compares())
            smoke_log("GXM camera plane: floor turned %d degrees: %u pixels where clipping and the clamp's placement "
                      "disagree; drawn as clipped %u, as the clamp places it %u\n",
                      int(degrees), wedge, as_clipped, as_clamped);
    }
    FrameList release;
    release.begin_frame(62000 + frames++);
    release.destroy_texture(kTarget);
    release.present();
    if (!backend.execute(release, err)) return false;
    if (wrong) {
        err = std::to_string(wrong) + " of " + std::to_string(checked) + " camera-plane pixels differ; first: " + first;
        return false;
    }
    smoke_log("GXM camera plane PASS: %u pixels of a floor running behind the camera, NV2A, pre-transformed and "
              "fixed-function, culling off, back and front, back buffer and colour target; %u frames\n", checked, frames);
    return true;
}
