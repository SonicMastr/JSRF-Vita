#include "gxm/m17/vita/display_vita.h"
#include "gxm/m17/vita/target_sizes.h"

#include <psp2/display.h>

#include <chrono>
#include <cstdio>

#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17::vita {

void FragmentLog::push(const Record& record) {
    const uint32_t head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) == kSlots) {   // full: the render thread has not drained it
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    records_[head % kSlots] = record;
    head_.store(head + 1, std::memory_order_release);   // the record is written before the reader may see it
}

bool FragmentLog::pop(Record& record) {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire)) return false;
    record = records_[tail % kSlots];
    tail_.store(tail + 1, std::memory_order_release);   // the slot is read before the writer may reuse it
    return true;
}

namespace {

// The GPU-limit signal's clock (spec M18-D1): the same steady clock the render thread stamps the submission with.
uint64_t steady_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// plan_types.h's raster enums carry the SDK's values; the present passes them straight through.
static_assert(uint32_t(DepthFunc::Always) == SCE_GXM_DEPTH_FUNC_ALWAYS, "DepthFunc values are SceGxmDepthFunc's");
static_assert(uint32_t(CullMode::None) == SCE_GXM_CULL_NONE, "CullMode values are SceGxmCullMode's");
static_assert(uint32_t(PolygonMode::TriangleFill) == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, "PolygonMode values are SDK's");
static_assert(uint32_t(StencilOp::Keep) == SCE_GXM_STENCIL_OP_KEEP, "StencilOp values are SceGxmStencilOp's");
// The stencil compare uses the depth compare names (state_shadow.h) but SceGxmStencilFunc has its own values: the depth
// function shifted left by 3 (gxm.h: LESS 0x00400000 -> 0x02000000, ALWAYS 0x01C00000 -> 0x0E000000).
static_assert((uint32_t(DepthFunc::Always) << 3) == SCE_GXM_STENCIL_FUNC_ALWAYS, "stencil function encoding");
static_assert((uint32_t(DepthFunc::Less) << 3) == SCE_GXM_STENCIL_FUNC_LESS, "stencil function encoding");
static_assert((uint32_t(DepthFunc::Never) << 3) == SCE_GXM_STENCIL_FUNC_NEVER, "stencil function encoding");

bool gxm_ok(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char message[128];
    std::snprintf(message, sizeof message, "GXM %s failed: 0x%08X", operation, unsigned(status));
    err = message;
    return false;
}

SceDisplayFrameBuf frame_buffer(void* base) {
    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame;
    frame.base = base;
    frame.pitch = kDisplayTargetWidth;   // pixels, A8B8G8R8 (spec M17-D13)
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kDisplayTargetWidth;
    frame.height = kDisplayTargetHeight;
    return frame;
}

// The present draw's state, from present_plan.h's BoundState. libgxm keeps depth, stencil, cull and polygon mode across
// scenes (M17-D4), so every field is set, whatever the previous scene left.
void set_present_raster(SceGxmContext* context, const BoundState& state) {
    sceGxmSetFrontDepthFunc(context, SceGxmDepthFunc(state.depth.func));
    sceGxmSetFrontDepthWriteEnable(context, state.depth.write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(context, SceGxmStencilFunc(uint32_t(state.stencil.func) << 3), SceGxmStencilOp(state.stencil.fail),
                              SceGxmStencilOp(state.stencil.depth_fail), SceGxmStencilOp(state.stencil.pass),
                              state.stencil.read_mask, state.stencil.write_mask);
    sceGxmSetFrontStencilRef(context, state.stencil.ref);
    sceGxmSetCullMode(context, SceGxmCullMode(state.cull));
    sceGxmSetFrontPolygonMode(context, SceGxmPolygonMode(state.polygon));
    sceGxmSetFrontFragmentProgramEnable(context,
                                        state.fragment_enabled ? SCE_GXM_FRAGMENT_PROGRAM_ENABLED : SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
    // M17-D4: (x + w/2, w/2, y + h/2, -h/2, (max_z + min_z)/2, (max_z - min_z)/2). The y scale is negative and the
    // programs emit unnegated clip y, so clip y +1 is row 0.
    const Viewport& v = state.viewport;
    sceGxmSetViewport(context, v.x + v.width / 2, v.width / 2, v.y + v.height / 2, -v.height / 2,
                      (v.max_z + v.min_z) / 2, (v.max_z - v.min_z) / 2);
}

}  // namespace

void display_queue_callback(const void* entry) {
    // Only these two SceDisplay calls (spec M17-D13): the callback runs on libgxm's display thread, where any libgxm
    // call fails with SCE_GXM_ERROR_INVALID_THREAD. The wait makes the old display buffer free for the GPU again once the
    // new one is on screen (SDK gxm/display_queue.h). A failure is left for the next present() to report.
    const DisplayEntry& queued = *static_cast<const DisplayEntry*>(entry);
    // M18-D1: libgxm calls this once the frame's sync object says its fragment work is done (and the previous entry's
    // callback has returned), so its start is the frame's end, unless the display thread was still busy (gpu_limit.h).
    const uint64_t callback_ns = queued.fragments ? steady_ns() : 0;
    const SceDisplayFrameBuf frame = frame_buffer(queued.base);
    int status = sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    if (status >= 0) status = sceDisplayWaitSetFrameBuf();
    if (status < 0 && queued.error) {
        int none = 0;
        queued.error->compare_exchange_strong(none, status);
    }
    if (queued.fragments) {
        FragmentLog& log = *queued.fragments;
        log.push(FragmentLog::Record{queued.frame, queued.submit_ns, callback_ns, log.previous_end_ns});
        log.previous_end_ns = steady_ns();
    }
}

bool start_display(Device& device, std::string& err) {
    if (device.display_started) return true;
    if (!device.back_color.base || !device.display[0].memory.base) {
        err = "GXM display: the device has no back buffer or display buffers";
        return false;
    }
    // The back buffer, sampled with the hardware bilinear filter and clamped (M17-D13). A linear texture of 640x480 A8B8G8R8
    // has no mip levels: the SDK allows mipCount 0 then (gxm/texture.h).
    SceGxmTexture& source = device.present_source;
    if (!gxm_ok(sceGxmTextureInitLinear(&source, device.back_color.base, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8,
                                        kBackBufferWidth, kBackBufferHeight, 0),
                "initialize present texture", err) ||
        !gxm_ok(sceGxmTextureSetMinFilter(&source, SCE_GXM_TEXTURE_FILTER_LINEAR), "present min filter", err) ||
        !gxm_ok(sceGxmTextureSetMagFilter(&source, SCE_GXM_TEXTURE_FILTER_LINEAR), "present mag filter", err) ||
        !gxm_ok(sceGxmTextureSetMipFilter(&source, SCE_GXM_TEXTURE_MIP_FILTER_DISABLED), "present mip filter", err) ||
        !gxm_ok(sceGxmTextureSetUAddrMode(&source, SCE_GXM_TEXTURE_ADDR_CLAMP), "present U clamp", err) ||
        !gxm_ok(sceGxmTextureSetVAddrMode(&source, SCE_GXM_TEXTURE_ADDR_CLAMP), "present V clamp", err) ||
        !gxm_ok(sceGxmDepthStencilSurfaceInitDisabled(&device.present_depth), "present depth surface", err))
        return false;

    // Scan out display buffer 0, which was zeroed at allocation: the screen is black until the first present.
    const SceDisplayFrameBuf first = frame_buffer(device.display[0].memory.base);
    if (!gxm_ok(sceDisplaySetFrameBuf(&first, SCE_DISPLAY_SETBUF_NEXTFRAME), "initial framebuffer", err) ||
        !gxm_ok(sceDisplayWaitSetFrameBuf(), "initial flip", err))
        return false;
    device.display_front = 0;
    device.display_back = 1 % kDisplayBuffers;
    device.display_started = true;
    return true;
}

bool present(Device& device, const PresentPrograms& programs, BackendStats& stats, std::string& err,
             FragmentLog* fragments, uint64_t frame) {
    if (!device.display_started) {
        err = "GXM present: start_display has not run";
        return false;
    }
    if (!programs.vertex || !programs.fragment) {
        err = "GXM present: the present programs are missing";
        return false;
    }
    if (const int callback_status = device.display_error->load(); callback_status < 0) {
        gxm_ok(callback_status, "display queue callback", err);
        return false;
    }
    TargetSize* target = device.find_size(kDisplayTargetWidth, kDisplayTargetHeight);
    if (!target || !target->target) {
        err = "GXM present: no 960x544 render target";
        return false;
    }

    // The present is a scene on its size like any other: it counts against the object's scenesPerFrame, and a frame that
    // needs more is counted in the one overflow statistic (the CPU would wait in sceGxmBeginScene).
    count_scene(*target, stats);

    const uint32_t back = device.display_back, front = device.display_front;
    DisplayBuffer& next = device.display[back];
    SceGxmContext* context = device.context;

    // The buffer's sync object makes the fragment stage wait until the buffer is off the screen (SDK guide, display
    // queue). The depth surface is disabled: the scene writes colour only.
    if (!gxm_ok(sceGxmBeginScene(context, 0, target->target, nullptr, nullptr, next.sync, &next.surface,
                                 &device.present_depth),
                "begin present scene", err))
        return false;

    set_present_raster(context, present_raster_state());
    sceGxmSetVertexProgram(context, programs.vertex);
    sceGxmSetFragmentProgram(context, programs.fragment);
    // The present programs read no uniform (shaders/present.*.cg), so no default uniform buffer is reserved; a program
    // that did would fail the draw, so say so instead of letting libgxm report it.
    const bool no_uniforms = sceGxmProgramGetDefaultUniformBufferSize(sceGxmVertexProgramGetProgram(programs.vertex)) == 0 &&
                             sceGxmProgramGetDefaultUniformBufferSize(sceGxmFragmentProgramGetProgram(programs.fragment)) == 0;
    bool drawn = false;
    if (!no_uniforms) {
        err = "GXM present: a present program has a default uniform buffer";
    } else {
        drawn = gxm_ok(sceGxmSetVertexStream(context, 0, device.present_vertices), "present stream", err) &&
                gxm_ok(sceGxmSetFragmentTexture(context, 0, &device.present_source), "present texture", err) &&
                gxm_ok(sceGxmDraw(context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, device.present_indices, 6),
                       "present draw", err);
    }
    const std::string draw_error = err;

    // Every scene ends with the vertex and fragment notifications {vertex_word, next} and {word, next}, then
    // submitted = next++ (spec M17-D2, D5, D5a). The present is a frame's last scene: its vertex notification is the
    // frame's arena fence.
    SceGxmNotification vertex_done;
    vertex_done.address = device.serials.vertex_word;
    vertex_done.value = device.serials.next;
    SceGxmNotification fragment_done;
    fragment_done.address = device.serials.word;
    fragment_done.value = device.serials.next;
    if (!gxm_ok(sceGxmEndScene(context, &vertex_done, &fragment_done), "end present scene", err)) return false;
    // M18-D1: the frame's last scene is submitted; its display callback marks the end of its fragment work.
    const uint64_t submit_ns = fragments ? steady_ns() : 0;
    device.serials.submitted = device.serials.next++;
    if (!drawn) {
        err = draw_error;
        return false;
    }

    // Under Razor the heartbeat comes after the frame's last scene and before the display queue entry (gxm/context.h).
    // The CPU frame boundary comes first: a Razor CPU capture stops only at sceRazorCpuSync, which vitaGL's swap used
    // to make and this renderer otherwise never does, so CPU captures of a gxm build timed out (M18 T6.0,
    // notes/2026-10-18-m18-t6-profile.md section 9; run d's relink called it here, once a displayed frame). A
    // GPU-timing build has no profile_frame (razor_vita.h, choose_profile_hooks): it makes the heartbeat alone.
    if (device.razor.active()) {
        if (device.profile_frame) device.profile_frame();
        if (!gxm_ok(sceGxmPadHeartbeat(&next.surface, next.sync), "pad heartbeat", err)) return false;
    }
    DisplayEntry entry;
    entry.base = next.memory.base;
    entry.error = device.display_error.get();
    entry.fragments = fragments;
    entry.frame = frame;
    entry.submit_ns = submit_ns;
    if (!gxm_ok(sceGxmDisplayQueueAddEntry(device.display[front].sync, next.sync, &entry), "display queue entry", err))
        return false;
    device.display_front = back;
    device.display_back = (back + 1) % kDisplayBuffers;
    return true;
}

}  // namespace rhi::gxm::m17::vita
