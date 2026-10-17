// Fixtures of the scene and clear shim tests (plan Task 29): the scene runner on top of target_fixture.h's World, plans,
// the clear programs and a stand-in for the frame slot.
#pragma once

#include "gxm/m17/vita/scene_vita.h"
#include "gxm/m17/vita/device_vita.h"
#include "target_fixture.h"

namespace scene_test {

using rhi::gxm::m17::ClearVertex;   // defined once, in vertex_inputs.h (it is also what the clear program reads)

constexpr uint32_t kRegionClipOutside = 0x80000000u;   // SCE_GXM_REGION_CLIP_OUTSIDE

// The depth/stencil surface handed to the n-th sceGxmBeginScene.
inline SceGxmDepthStencilSurface scene_depth(size_t scene) {
    const std::vector<size_t> begins = find_all("sceGxmBeginScene");
    require(scene < begins.size(), "that many scenes were begun");
    return blob_as<SceGxmDepthStencilSurface>(shim_calls()[begins[scene]], 7);
}

inline SceGxmColorSurface scene_color(size_t scene) {
    const std::vector<size_t> begins = find_all("sceGxmBeginScene");
    require(scene < begins.size(), "that many scenes were begun");
    return blob_as<SceGxmColorSurface>(shim_calls()[begins[scene]], 6);
}

// A World with the scene runner, the state shadow and the statistics it reports into.
struct SceneWorld : World {
    StateShadow shadow;
    BackendStats stats;
    std::unique_ptr<SceneRunner> scenes;

    explicit SceneWorld(uint32_t pool_bytes = 8 * kMiB, uint32_t scenes_per_frame = 2) : World(pool_bytes, scenes_per_frame) {
        scenes = std::make_unique<SceneRunner>(device, *targets, shadow, stats, logger());
    }
};

// ---- plans --------------------------------------------------------------------------------------------------------

inline PassPlan back_buffer_plan(size_t pass_index = 0) {
    PassPlan plan;
    plan.pass_index = pass_index;
    plan.surface = SurfaceKey{};   // the back buffer: 0, 0, 640x480, not scratch
    return plan;
}

// A colour clear is a plan.clear_draws entry (pass_plan.cpp make_clear_draw): exact bytes, the whole target.
inline ClearDraw clear_draw(uint32_t width, uint32_t height, bool color, bool depth, bool stencil, float z = 1.0f, uint8_t ref = 0,
                     uint8_t r = 0, uint8_t g = 0, uint8_t b = 0, uint8_t a = 255) {
    ClearDraw draw;
    draw.color = color;
    draw.depth = depth;
    draw.stencil = stencil;
    draw.z = z;
    draw.stencil_ref = ref;
    draw.rgba[0] = r;
    draw.rgba[1] = g;
    draw.rgba[2] = b;
    draw.rgba[3] = a;
    draw.viewport = rhi::Viewport{0, 0, float(width), float(height), 0, 1};
    draw.region_clip = RegionClip{true, 0, 0, uint16_t(width - 1), uint16_t(height - 1)};
    return draw;
}

// Marks the plan's surface as already handled the way the planner does after a first scene, so tests that do not look at
// first use can start anywhere: a leading clear of colour, and the background planes.
inline PassPlan first_use_plan(size_t pass_index = 0) {
    PassPlan plan = back_buffer_plan(pass_index);
    plan.color_first_use_black = true;
    plan.background_depth = 1.0f;
    plan.background_stencil = uint8_t(0);
    ClearDraw black = clear_draw(640, 480, true, false, false);
    black.clear_command = -1;
    plan.clear_draws.push_back(black);
    return plan;
}

// ---- programs and the clear vertex slot ---------------------------------------------------------------------------

// The clear programs, made through the shader patcher the way Task 30's program cache will make them: a vertex program
// with the two float4 attributes of shaders/clear.vert.cg in one 32-byte stream, and a fragment program without blending.
struct ClearProgramSet {
    rhi::gxm::m17::vita::Device* device = nullptr;
    SceGxmShaderPatcher* patcher = nullptr;
    SceGxmShaderPatcherId vertex_id = nullptr, fragment_id = nullptr;
    SceGxmVertexProgram* vertex = nullptr;
    SceGxmFragmentProgram* fragment = nullptr;

    explicit ClearProgramSet(rhi::gxm::m17::vita::Device& device_in) : device(&device_in), patcher(device_in.patcher) {
        ShimProgramSpec vertex_spec;
        vertex_spec.type = SCE_GXM_VERTEX_PROGRAM;
        vertex_spec.size_bytes = 64;
        ShimProgramSpec fragment_spec;
        fragment_spec.type = SCE_GXM_FRAGMENT_PROGRAM;
        fragment_spec.size_bytes = 64;
        const SceGxmProgram* vertex_gxp = shim_make_program(vertex_spec);
        const SceGxmProgram* fragment_gxp = shim_make_program(fragment_spec);
        require(sceGxmShaderPatcherRegisterProgram(patcher, vertex_gxp, &vertex_id) == SCE_OK, "register clear vertex");
        require(sceGxmShaderPatcherRegisterProgram(patcher, fragment_gxp, &fragment_id) == SCE_OK, "register clear fragment");
        SceGxmVertexAttribute attributes[2]{};
        attributes[0].streamIndex = 0;
        attributes[0].offset = 0;
        attributes[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        attributes[0].componentCount = 4;
        attributes[0].regIndex = 0;
        attributes[1] = attributes[0];
        attributes[1].offset = 16;
        attributes[1].regIndex = 4;
        SceGxmVertexStream stream{sizeof(ClearVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
        require(sceGxmShaderPatcherCreateVertexProgram(patcher, vertex_id, attributes, 2, &stream, 1, &vertex) == SCE_OK,
                "create clear vertex program");
        require(sceGxmShaderPatcherCreateFragmentProgram(patcher, fragment_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                         SCE_GXM_MULTISAMPLE_NONE, nullptr, vertex_gxp, &fragment) == SCE_OK,
                "create clear fragment program");
    }

    ClearPrograms programs() const { return ClearPrograms{vertex, fragment}; }

    void release() {
        // The SDK's rule (graphics guide 4.6): the GPU is done with the programs and they are unbound before the release.
        rhi::gxm::m17::vita::finish_device(*device);
        sceGxmSetVertexProgram(device->context, nullptr);
        sceGxmSetFragmentProgram(device->context, nullptr);
        require(sceGxmShaderPatcherReleaseVertexProgram(patcher, vertex) == SCE_OK, "release vertex");
        require(sceGxmShaderPatcherReleaseFragmentProgram(patcher, fragment) == SCE_OK, "release fragment");
        require(sceGxmShaderPatcherUnregisterProgram(patcher, vertex_id) == SCE_OK, "unregister vertex");
        require(sceGxmShaderPatcherUnregisterProgram(patcher, fragment_id) == SCE_OK, "unregister fragment");
    }
};

// The frame slot's stand-in: a block of mapped memory that hands out ranges, and remembers where the recording stood
// when each range was handed out (so a test can say "before the draw").
struct TestSlot final : ClearVertexSlot {
    Span memory;
    size_t cursor = 0;
    bool full = false;
    std::vector<ClearVertex*> reserved;
    std::vector<size_t> calls_at_reserve;

    TestSlot() { memory = alloc_cdram("clear slot", 256 * 1024); }
    void release() { free_span(memory); }

    void* reserve(size_t bytes, size_t align, std::string& err) override {
        if (full) {
            err = "test slot is full";
            return nullptr;
        }
        cursor = (cursor + align - 1) / align * align;
        require(cursor + bytes <= memory.bytes, "the test slot has room");
        void* at = static_cast<uint8_t*>(memory.base) + cursor;
        cursor += bytes;
        calls_at_reserve.push_back(shim_calls().size());
        reserved.push_back(static_cast<ClearVertex*>(at));
        return at;
    }
};

}  // namespace scene_test
