// Plan Task 29: the RHI target surfaces (spec M8-D3, M17-D3), checked against the libgxm shim.
#include "target_fixture.h"

using namespace scene_test;

// ---- target surfaces ----------------------------------------------------------------------------------------------

GXM_TEST("target layouts: linear colour at an 8-pixel stride, DF32_S8 at a 32-sample stride with border tiles") {
    require(color_target_layout(640, 480).stride_pixels == 640 && color_target_layout(640, 480).bytes == 1228800, "640x480 colour");
    require(color_target_layout(17, 13).stride_pixels == 24 && color_target_layout(17, 13).bytes == 1280,
            "17x13: stride 24, 1,248 bytes rounded to the 256-byte granule (notes/2026-10-10-m16-gxm-targets.md)");
    const DepthLayout back = depth_target_layout(640, 480);
    require(back.stride_samples == 640 && back.stencil_offset == 1228800 && back.bytes == 1536000,
            "640x480: 1,228,800 + 307,200 = 1,536,000 bytes (spec M17-D3)");
    const DepthLayout small = depth_target_layout(17, 13);
    require(small.stride_samples == 32 && small.stencil_offset == 4096 && small.bytes == 5120,
            "17x13: 5,120 bytes with the stencil plane at 4,096 (notes/2026-10-10-m16-gxm-targets.md)");
}

GXM_TEST("RHI targets are sub-allocated from the pool, 256-byte aligned, disjoint, and ids are checked") {
    shim_reset();
    World world;
    std::string err;
    require(world.targets->create_color(1, 640, 480, err) && world.targets->create_depth(2, 640, 480, err) &&
                world.targets->create_color(3, 17, 13, err),
            err);
    const ColorTarget* a = world.targets->color(1);
    const DepthTarget* d = world.targets->depth(2);
    const ColorTarget* c = world.targets->color(3);
    require(a && d && c && !world.targets->color(2) && !world.targets->depth(1), "keyed by id and kind");
    require(a->offset % kTargetPoolGranule == 0 && d->offset % kTargetPoolGranule == 0 && c->offset % kTargetPoolGranule == 0, "aligned");
    require(a->offset + a->bytes <= d->offset || d->offset + d->bytes <= a->offset, "disjoint");
    require(a->pixels == static_cast<uint8_t*>(world.device.target_pool.base) + a->offset, "inside the pool");
    require(sceGxmColorSurfaceGetStrideInPixels(&a->surface) == 640 && sceGxmColorSurfaceGetData(&a->surface) == a->pixels &&
                sceGxmColorSurfaceGetFormat(&a->surface) == SCE_GXM_COLOR_FORMAT_A8B8G8R8,
            "the colour surface");
    require(sceGxmColorSurfaceGetStrideInPixels(&c->surface) == 24, "17 pixels wide: stride 24");
    require(sceGxmDepthStencilSurfaceGetStrideInSamples(&d->depth.surface) == 640 && !d->depth.written && !d->depth.stored,
            "the depth surface, first use pending");
    require(find_target_size(world.device, 17, 13) >= 0, "the first colour target of a size creates the size");
    require(!world.targets->create_color(1, 640, 480, err) && contains(err, "1"), "a duplicate id: " + err);
    require(!world.targets->create_depth(1, 640, 480, err), "a colour id is not a depth id either");
    require(!world.targets->destroy(77, err), "an unknown id");
    world.close();
    require_clean();
}

GXM_TEST("a destroyed target's bytes are reusable at once when no scene used it, and only after its scene when one did") {
    shim_reset();
    World world;
    std::string err;
    require(world.targets->create_color(1, 640, 480, err), err);
    const uint32_t offset = world.targets->color(1)->offset;
    const uint32_t bytes = world.targets->color(1)->bytes;
    const uint32_t free_with = world.targets->free_bytes();
    require(world.targets->destroy(1, err) && world.targets->free_bytes() == free_with + bytes && world.targets->parked_bytes() == 0,
            "never used: freed at once");
    require(world.targets->create_color(2, 640, 480, err) && world.targets->color(2)->offset == offset, "and reused");

    // Used by a scene that has not finished: parked until the notification word reaches the scene's serial.
    world.targets->note_use(2, 5);
    require(world.targets->destroy(2, err) && world.targets->parked_bytes() == bytes && world.targets->free_bytes() == free_with,
            "in flight: parked");
    world.targets->retire();
    require(world.targets->parked_bytes() == bytes, "the word has not reached serial 5");
    *world.device.serials.word = 4;
    world.targets->retire();
    require(world.targets->parked_bytes() == bytes, "nor 4");
    *world.device.serials.word = 5;
    world.targets->retire();
    require(world.targets->parked_bytes() == 0 && world.targets->free_bytes() == free_with + bytes, "reached: freed");
    world.close();
    require_clean();
}

GXM_TEST("a full target pool fails naming the pool and the bytes, and waits for nothing that was not submitted") {
    shim_reset();
    // 2 MiB pool: one 640x480 colour target (1,228,800 bytes) fits, two do not.
    World world(2 * kMiB);
    std::string err;
    require(world.targets->create_color(1, 640, 480, err), err);
    const uint32_t bytes = world.targets->color(1)->bytes;

    // Nothing to wait for: no parked bytes, so no wait and an error with the numbers.
    require(!world.targets->create_color(2, 640, 480, err), "full");
    require(contains(err, "target pool") && contains(err, std::to_string(bytes).c_str()) && shim_wait_calls() == 0,
            "names the pool and the bytes, and waits for nothing: " + err);
    require(world.targets->color(2) == nullptr, "nothing changed");

    // A parked target behind a scene that was never submitted cannot be waited for either.
    world.targets->note_use(1, world.device.serials.next);
    require(world.targets->destroy(1, err), err);
    require(!world.targets->create_color(3, 640, 480, err) && shim_wait_calls() == 0 && contains(err, "parked"),
            "a scene still being built has no notification to wait for: " + err);
    world.close();
    require_clean();
}
