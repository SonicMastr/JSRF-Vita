// The fixture of the target and scene shim tests (plan Task 29): a Device built by hand the way Task 26 will build it.
// Included by target_surface_tests.cpp and, through scene_fixture.h, scene_tests.cpp.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "gxm/m17/vita/render_targets_vita.h"
#include "gxm/m17/vita/target_sizes.h"
#include "gxm/m17/vita/texture_arena_vita.h"
#include "shim_test_util.h"

namespace scene_test {

using namespace rhi::gxm::m17;

// What Task 26 builds, as far as targets, scenes and clears need it.
struct World {
    Session session;
    Device device;
    std::unique_ptr<GxmNotifications> notifications;
    std::unique_ptr<TargetSurfaces> targets;
    std::vector<std::string> log;

    LogFn logger() {
        return [this](const std::string& line) { log.push_back(line); };
    }

    // `pool_bytes`: Device::target_pool. `scenes_per_frame`: the 640x480 size's.
    explicit World(uint32_t pool_bytes = 8 * kMiB, uint32_t scenes_per_frame = 2) {
        session.open();
        device.context = session.context;
        device.patcher = session.patcher;
        device.serials.word = sceGxmGetNotificationRegion() + 4;
        device.serials.vertex_word = device.serials.word + vita::kVertexWordOffset;
        device.target_pool = alloc_cdram("target pool", pool_bytes);
        device.sequential_indices = alloc_cdram("indices", 256 * 1024);
        uint16_t* indices = static_cast<uint16_t*>(device.sequential_indices.base);
        for (uint32_t i = 0; i < 65536; ++i) indices[i] = uint16_t(i);

        device.back_color = alloc_cdram("back colour", 2 * kMiB);
        require(sceGxmColorSurfaceInit(&device.back_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                       SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 640,
                                       480, 640, device.back_color.base) == SCE_OK,
                "back buffer colour surface");
        device.back_depth.memory = alloc_cdram("back depth", 2 * kMiB);
        std::string err;
        require(init_depth_surface(device.back_depth, static_cast<uint8_t*>(device.back_depth.memory.base), 640,
                                   480, err),
                "back buffer depth surface: " + err);
        require(create_target_size(device, 640, 480, scenes_per_frame, logger(), err),
                "the 640x480 render target: " + err);

        notifications = std::make_unique<GxmNotifications>(device.serials.word);
        targets = std::make_unique<TargetSurfaces>(device, *notifications, logger());
    }

    // Teardown in the order the SDK documents (spec M17-D2), for the objects this fixture made.
    void close() {
        sceGxmFinish(device.context);
        for (TargetSize& size : device.sizes) {
            require(sceGxmDestroyRenderTarget(size.target) == SCE_OK, "destroy render target");
            free_span(size.driver_memory);
        }
        free_span(device.back_depth.memory);
        free_span(device.back_color);
        free_span(device.sequential_indices);
        free_span(device.target_pool);
        session.close();
    }
};

}  // namespace scene_test
