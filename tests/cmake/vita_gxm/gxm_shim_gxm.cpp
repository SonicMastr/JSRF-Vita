// The libgxm recording shim: initialization, notifications, the display queue, contexts, scenes, draws and surfaces
// (plan Task 25). Rules and error codes follow Sony's gxm/*.h documentation; a rule the SDK states without an error
// code is recorded as a violation.
#include <algorithm>
#include <chrono>

#include "gxm_shim_internal.h"

namespace shim {

namespace {
constexpr unsigned kMaxScenesPerRenderTarget = 8;   // SCE_GXM_MAX_SCENES_PER_RENDERTARGET (Sony's gxm/defs.h)
constexpr size_t kMaxRenderTargets = 48;            // SCE_GXM_MAX_RENDER_TARGETS
constexpr unsigned kTileSize = SCE_GXM_TILE_SIZEX;
constexpr size_t kGuardBytes = 16;                  // after a reserved default uniform buffer, checked at draw
constexpr uint8_t kGuardPattern = 0xA5;
constexpr unsigned kMaxTextureUnits = SCE_GXM_MAX_TEXTURE_UNITS;
constexpr unsigned kMaxUniformBuffers = SCE_GXM_MAX_UNIFORM_BUFFERS;
constexpr unsigned kMaxVertexStreams = SCE_GXM_MAX_VERTEX_STREAMS;

struct Reserved {
    size_t bytes = 0;
};

bool in_region(const volatile unsigned int* address) {
    const State& s = state();
    if (s.notifications.empty()) return false;
    const volatile unsigned int* first = s.notifications.data();
    const volatile unsigned int* last = first + s.notifications.size();
    return address >= first && address < last;
}

ContextRec* find_context(const SceGxmContext* context) {
    State& s = state();
    auto it = s.contexts.find(context);
    return it == s.contexts.end() ? nullptr : &it->second;
}

// The checks every context call shares: a known context, and not from the display queue callback.
int check_context(const SceGxmContext* context, ContextRec** record) {
    *record = find_context(context);
    if (!*record) return SCE_GXM_ERROR_INVALID_POINTER;
    if (in_display_callback()) return kShimErrorInvalidThread;
    return SCE_OK;
}

void queue_notification(std::deque<PendingNotification>& queue, const SceGxmNotification* notification, const char* who) {
    if (!notification) return;
    if (!in_region(notification->address)) {
        violation(std::string(who) + ": the notification address is not inside the region sceGxmGetNotificationRegion returned");
        return;
    }
    PendingNotification pending;
    pending.address = notification->address;
    pending.value = notification->value;
    queue.push_back(pending);
}

const ProgramModel* model_of(const SceGxmProgram* program) {
    State& s = state();
    auto it = s.programs.find(program);
    return it == s.programs.end() ? nullptr : &it->second;
}

const PatchedRec* patched_of(const void* handle) {
    State& s = state();
    auto it = s.patched.find(handle);
    return it == s.patched.end() ? nullptr : it->second;
}

// The bytes of default uniform buffer the program declares, or 0 when the shim knows nothing about the program.
unsigned default_buffer_bytes(const PatchedRec* patched) {
    if (!patched || !patched->registered) return 0;
    const ProgramModel* model = model_of(patched->registered->program);
    return model ? model->spec.default_uniform_buffer_bytes : 0;
}

// The surface's embedded background texture holds four control words the shim uses for its own data: the clip
// rectangle (x | y << 16 for min, then max) and the size. A real surface keeps other data there.
uint32_t surface_word(const SceGxmColorSurface* surface, size_t index) {
    uint32_t word;
    std::memcpy(&word, reinterpret_cast<const uint8_t*>(&surface->backgroundTex) + index * 4, 4);
    return word;
}
void set_surface_word(SceGxmColorSurface* surface, size_t index, uint32_t word) {
    std::memcpy(reinterpret_cast<uint8_t*>(&surface->backgroundTex) + index * 4, &word, 4);
}

// The shim's private encoding of SceGxmColorSurface, kept in the struct so a copy keeps its meaning. emit[0] is the
// data pointer's interned id, [1] the stride, [2] the type, [3] the scale mode, [4] gamma and dither, [5] a marker.
constexpr unsigned kEnabledMarker = 0xC01;

bool surface_enabled(const SceGxmColorSurface* surface) { return surface->pbeEmitWords[5] == kEnabledMarker; }

// SceGxmDepthStencilSurface.backgroundControl: bit 0 enabled, bits 1 and 2 the force load and store bits (the SDK's
// enum values), bit 3 tiled, bits 8-15 the stencil, bits 16-31 the stride in samples divided by 32.
constexpr unsigned kDepthEnabled = 1;
constexpr unsigned kForceLoadBit = SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED;
constexpr unsigned kForceStoreBit = SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED;
constexpr unsigned kTiledBit = 8;   // the surface type; zlsControl keeps the format alone

}  // namespace

namespace behavior {

int sceGxmInitialize(const SceGxmInitializeParams* params) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (s.initialized) return SCE_GXM_ERROR_ALREADY_INITIALIZED;
    if (!params) return SCE_GXM_ERROR_INVALID_POINTER;
    constexpr unsigned known = SCE_GXM_INITIALIZE_FLAG_PB_LPDDR | SCE_GXM_INITIALIZE_FLAG_SHARED_SYNC |
                               SCE_GXM_INITIALIZE_FLAG_SHAREDPB_CREATE | SCE_GXM_INITIALIZE_FLAG_SHAREDPB_OPEN |
                               SCE_GXM_INITIALIZE_FLAG_EXTENDED_FORMAT |
                               SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_1 |
                               SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;
    if ((params->flags & ~known) != 0 ||
        ((params->flags & SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_1) &&
         (params->flags & SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2)))
        return SCE_GXM_ERROR_INVALID_VALUE;
    if (params->displayQueueMaxPendingCount == 0 || params->parameterBufferSize < 0x40000)
        return SCE_GXM_ERROR_INVALID_VALUE;   // VitaSDK's note: the parameter buffer is 0x40000 bytes or more
    s.initialized = true;
    s.init_params = *params;
    s.notifications.assign(kShimNotificationCount, 0);   // "initialized to zero" (Sony's gxm/init.h)
    return SCE_OK;
}

int sceGxmTerminate(void) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    // libgxm must be idle and every object released first (Sony's gxm/init.h and the objects' own destroy notes).
    if (!s.contexts.empty()) violation("sceGxmTerminate: " + std::to_string(s.contexts.size()) + " context(s) not destroyed");
    if (!s.render_targets.empty())
        violation("sceGxmTerminate: " + std::to_string(s.render_targets.size()) + " render target(s) not destroyed");
    if (!s.patchers.empty()) violation("sceGxmTerminate: a shader patcher was not destroyed");
    if (!s.sync_objects.empty()) violation("sceGxmTerminate: sync object(s) not destroyed");
    if (!s.display_queue.empty()) violation("sceGxmTerminate: display queue entries still pending (call sceGxmDisplayQueueFinish)");
    if (!s.vertex_pending.empty() || !s.fragment_pending.empty())
        violation("sceGxmTerminate: submitted work has not completed (call sceGxmFinish)");
    if (!s.mappings.empty()) violation("sceGxmTerminate: " + std::to_string(s.mappings.size()) + " range(s) still mapped");
    s.initialized = false;
    s.notifications.clear();
    return SCE_OK;
}

volatile unsigned int* sceGxmGetNotificationRegion(void) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    return s.notifications.empty() ? nullptr : s.notifications.data();
}

int sceGxmNotificationWait(const SceGxmNotification* notification) {
    std::unique_lock<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!notification) return SCE_GXM_ERROR_INVALID_POINTER;
    if (in_display_callback()) {
        violation("sceGxmNotificationWait: called from the display queue callback");
        return kShimErrorInvalidThread;
    }
    if (!in_region(notification->address)) return SCE_GXM_ERROR_INVALID_VALUE;
    ++s.wait_calls;
    volatile const unsigned int* address = notification->address;
    const unsigned value = notification->value;
    if (*address == value) return SCE_OK;
    if (s.auto_complete) {
        // The test asked for the GPU to finish at once: complete the queued notification this wait is for.
        for (auto* queue : {&s.fragment_pending, &s.vertex_pending}) {
            for (const PendingNotification& pending : *queue) {
                if (pending.address == address && pending.value == value) {
                    complete_queue(*queue, value);
                    return SCE_OK;
                }
            }
        }
        violation("sceGxmNotificationWait: no submitted work will ever write this notification");
        return SCE_GXM_ERROR_DRIVER;
    }
    ++s.waiting;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(s.wait_timeout_ms);
    // "A notification is considered to be completed when *address == value" (Sony's gxm/init.h). Spin with the lock
    // released, so the test thread can complete it.
    while (*address != value) {
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::microseconds(100));
        lock.lock();
        if (std::chrono::steady_clock::now() > deadline) {
            --s.waiting;
            violation("sceGxmNotificationWait: timed out; nothing completed the notification");
            return SCE_GXM_ERROR_DRIVER;
        }
    }
    --s.waiting;
    return SCE_OK;
}

int sceGxmDisplayQueueAddEntry(SceGxmSyncObject* old_buffer, SceGxmSyncObject* new_buffer, const void* callback_data) {
    std::unique_lock<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized || !s.init_params.displayQueueCallback) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!old_buffer || !new_buffer || !callback_data) return SCE_GXM_ERROR_INVALID_POINTER;
    if (!s.sync_objects.count(old_buffer) || !s.sync_objects.count(new_buffer)) {
        violation("sceGxmDisplayQueueAddEntry: a sync object was not created by sceGxmSyncObjectCreate");
        return SCE_GXM_ERROR_INVALID_POINTER;
    }
    // A full queue blocks the caller until the display thread retires an entry. The shim's display thread is whoever
    // pumps, so a full queue pumps one entry here.
    while (s.display_queue.size() >= s.init_params.displayQueueMaxPendingCount) {
        lock.unlock();
        const size_t ran = shim_pump_display_queue(1);
        lock.lock();
        if (ran == 0) break;
    }
    DisplayEntry entry;
    const uint8_t* data = static_cast<const uint8_t*>(callback_data);
    entry.data.assign(data, data + s.init_params.displayQueueCallbackDataSize);   // copied during the call
    s.display_queue.push_back(std::move(entry));
    return SCE_OK;
}

int sceGxmDisplayQueueFinish(void) {
    {
        std::lock_guard<std::recursive_mutex> lock(mutex());
        State& s = state();
        if (!s.initialized || !s.init_params.displayQueueCallback) return SCE_GXM_ERROR_UNINITIALIZED;
        if (in_display_callback()) {
            violation("sceGxmDisplayQueueFinish: called from the display queue callback");
            return kShimErrorInvalidThread;
        }
    }
    shim_pump_display_queue();
    return SCE_OK;
}

int sceGxmPadHeartbeat(const SceGxmColorSurface* display_surface, SceGxmSyncObject* display_sync) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!display_surface || !display_sync) return SCE_GXM_ERROR_INVALID_POINTER;
    return SCE_OK;
}

int sceGxmSyncObjectCreate(SceGxmSyncObject** sync) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!sync) return SCE_GXM_ERROR_INVALID_POINTER;
    void* handle = new_handle();
    s.sync_objects.insert(handle);
    *sync = static_cast<SceGxmSyncObject*>(handle);
    return SCE_OK;
}

int sceGxmSyncObjectDestroy(SceGxmSyncObject* sync) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!sync || !s.sync_objects.count(sync)) return SCE_GXM_ERROR_INVALID_POINTER;
    s.sync_objects.erase(sync);
    free_handle(sync);
    return SCE_OK;
}

int sceGxmCreateContext(const SceGxmContextParams* params, SceGxmContext** context) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!params || !context) return SCE_GXM_ERROR_INVALID_POINTER;
    if (!params->hostMem || !params->vdmRingBufferMem || !params->vertexRingBufferMem || !params->fragmentRingBufferMem ||
        !params->fragmentUsseRingBufferMem)
        return SCE_GXM_ERROR_INVALID_POINTER;
    if (params->hostMemSize < SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE || params->vdmRingBufferMemSize == 0 ||
        params->vertexRingBufferMemSize == 0 || params->fragmentRingBufferMemSize == 0 ||
        params->fragmentUsseRingBufferMemSize == 0)
        return SCE_GXM_ERROR_INVALID_VALUE;
    if (!s.contexts.empty()) violation("sceGxmCreateContext: a second immediate context (one per process, libgxm overview)");
    // The ring buffers are GPU memory: the SDK's samples map them before creating the context.
    if (!is_mapped(params->vdmRingBufferMem, params->vdmRingBufferMemSize) ||
        !is_mapped(params->vertexRingBufferMem, params->vertexRingBufferMemSize) ||
        !is_mapped(params->fragmentRingBufferMem, params->fragmentRingBufferMemSize))
        violation("sceGxmCreateContext: a ring buffer is not mapped with sceGxmMapMemory");
    void* handle = new_handle();
    s.contexts[handle] = ContextRec();
    *context = static_cast<SceGxmContext*>(handle);
    return SCE_OK;
}

int sceGxmDestroyContext(SceGxmContext* context) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    auto it = s.contexts.find(context);
    if (it == s.contexts.end()) return SCE_GXM_ERROR_INVALID_POINTER;
    if (it->second.in_scene) violation("sceGxmDestroyContext: destroyed inside a scene");
    s.contexts.erase(it);
    free_handle(context);
    return SCE_OK;
}

int sceGxmGetRenderTargetMemSize(const SceGxmRenderTargetParams* params, unsigned int* driver_mem_size) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!params || !driver_mem_size) return SCE_GXM_ERROR_INVALID_POINTER;
    if (params->width == 0 || params->height == 0 || params->width > 4096 || params->height > 4096 ||
        params->scenesPerFrame == 0 || params->scenesPerFrame > kMaxScenesPerRenderTarget)
        return SCE_GXM_ERROR_INVALID_VALUE;
    // A plausible figure that grows with the tiles and the scenes: 16 KiB, plus 64 bytes a 32x32 tile per scene,
    // rounded up to the 4 KiB the kernel needs. The real value is the driver's.
    const size_t tiles = size_t((params->width + kTileSize - 1) / kTileSize) * ((params->height + kTileSize - 1) / kTileSize);
    const size_t bytes = 16384 + tiles * 64 * params->scenesPerFrame;
    *driver_mem_size = unsigned((bytes + 4095) / 4096 * 4096);
    return SCE_OK;
}

int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams* params, SceGxmRenderTarget** render_target) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!params || !render_target) return SCE_GXM_ERROR_INVALID_POINTER;
    unsigned needed = 0;
    const int checked = behavior::sceGxmGetRenderTargetMemSize(params, &needed);
    if (checked != SCE_OK) return checked;
    if (s.render_targets.size() >= kMaxRenderTargets) return SCE_GXM_ERROR_OUT_OF_RENDER_TARGETS;
    if (params->driverMemBlock != -1) {
        auto block = s.blocks.find(params->driverMemBlock);
        if (block == s.blocks.end()) return SCE_GXM_ERROR_INVALID_VALUE;
        if (block->second.size < needed) {
            violation("sceGxmCreateRenderTarget: the driver memblock is smaller than sceGxmGetRenderTargetMemSize said");
            return SCE_GXM_ERROR_INVALID_VALUE;
        }
        if (is_mapped(block->second.base, block->second.size))
            violation("sceGxmCreateRenderTarget: the driver memblock is mapped with sceGxmMapMemory (spec M17-D3: unmapped)");
    }
    void* handle = new_handle();
    RenderTargetRec record;
    record.params = *params;
    record.block = params->driverMemBlock;
    s.render_targets[handle] = record;
    *render_target = static_cast<SceGxmRenderTarget*>(handle);
    return SCE_OK;
}

int sceGxmRenderTargetGetDriverMemBlock(const SceGxmRenderTarget* render_target, SceUID* driver_mem_block) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!render_target || !driver_mem_block) return SCE_GXM_ERROR_INVALID_POINTER;
    auto it = s.render_targets.find(render_target);
    if (it == s.render_targets.end()) return SCE_GXM_ERROR_INVALID_POINTER;
    *driver_mem_block = it->second.block;
    return SCE_OK;
}

int sceGxmDestroyRenderTarget(SceGxmRenderTarget* render_target) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    auto it = s.render_targets.find(render_target);
    if (it == s.render_targets.end()) return SCE_GXM_ERROR_INVALID_POINTER;
    for (const auto& context : s.contexts)
        if (context.second.in_scene) violation("sceGxmDestroyRenderTarget: a scene is still open (the target must outlive it)");
    s.render_targets.erase(it);
    free_handle(render_target);
    return SCE_OK;
}

int sceGxmBeginScene(SceGxmContext* context, unsigned int flags, const SceGxmRenderTarget* render_target,
                     const SceGxmValidRegion* valid_region, SceGxmSyncObject* vertex_sync, SceGxmSyncObject* fragment_sync,
                     const SceGxmColorSurface* color_surface, const SceGxmDepthStencilSurface* depth_stencil) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    (void)flags;
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (record->in_scene) return SCE_GXM_ERROR_WITHIN_SCENE;
    if (!render_target || !s.render_targets.count(render_target)) return SCE_GXM_ERROR_INVALID_POINTER;
    if (vertex_sync) {
        violation("sceGxmBeginScene: vertexSyncObject is reserved and must be NULL");
        return SCE_GXM_ERROR_INVALID_POINTER;
    }
    if (fragment_sync && !s.sync_objects.count(fragment_sync)) return SCE_GXM_ERROR_INVALID_POINTER;
    const bool color = color_surface && surface_enabled(color_surface);
    const bool depth = depth_stencil && (depth_stencil->backgroundControl & kDepthEnabled);
    if (!color && !depth) return SCE_GXM_ERROR_INVALID_VALUE;   // "both color and depth surfaces were disabled or NULL"
    (void)valid_region;
    record->in_scene = true;
    record->vertex_buffer_reserved = false;
    record->fragment_buffer_reserved = false;
    return SCE_OK;
}

int sceGxmMidSceneFlush(SceGxmContext* context, unsigned int flags, SceGxmSyncObject* vertex_sync,
                        const SceGxmNotification* vertex_notification) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    (void)flags;
    (void)vertex_sync;
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!record->in_scene) return SCE_GXM_ERROR_NOT_WITHIN_SCENE;
    queue_notification(s.vertex_pending, vertex_notification, "sceGxmMidSceneFlush");
    return SCE_OK;
}

int sceGxmEndScene(SceGxmContext* context, const SceGxmNotification* vertex_notification,
                   const SceGxmNotification* fragment_notification) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!record->in_scene) return SCE_GXM_ERROR_NOT_WITHIN_SCENE;
    queue_notification(s.vertex_pending, vertex_notification, "sceGxmEndScene");
    queue_notification(s.fragment_pending, fragment_notification, "sceGxmEndScene");
    record->in_scene = false;
    record->vertex_buffer_reserved = false;
    record->fragment_buffer_reserved = false;
    ++record->scenes;
    return SCE_OK;
}

void sceGxmFinish(SceGxmContext* context) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    ContextRec* record = nullptr;
    if (check_context(context, &record) != SCE_OK) return;
    if (record->in_scene) violation("sceGxmFinish: called inside a scene");
    // The GPU is idle on return: everything submitted has completed.
    for (auto* queue : {&s.vertex_pending, &s.fragment_pending}) {
        for (const PendingNotification& pending : *queue) *pending.address = pending.value;
        queue->clear();
    }
}

void sceGxmSetVertexProgram(SceGxmContext* context, const SceGxmVertexProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    if (check_context(context, &record) != SCE_OK) return;
    if (program && !patched_of(program)) violation("sceGxmSetVertexProgram: not a program the shader patcher made");
    if (record->vertex_program != program) record->vertex_buffer_reserved = false;
    record->vertex_program = program;
}

void sceGxmSetFragmentProgram(SceGxmContext* context, const SceGxmFragmentProgram* program) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    if (check_context(context, &record) != SCE_OK) return;
    if (program && !patched_of(program)) violation("sceGxmSetFragmentProgram: not a program the shader patcher made");
    if (record->fragment_program != program) record->fragment_buffer_reserved = false;
    record->fragment_program = program;
}

namespace {
int reserve_buffer(SceGxmContext* context, void** buffer, bool fragment) {
    State& s = state();
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!buffer) return SCE_GXM_ERROR_INVALID_POINTER;
    if (!record->in_scene) return SCE_GXM_ERROR_NOT_WITHIN_SCENE;
    const void* program = fragment ? static_cast<const void*>(record->fragment_program) : record->vertex_program;
    if (!program) return SCE_GXM_ERROR_NULL_PROGRAM;
    const unsigned bytes = default_buffer_bytes(patched_of(program));
    if (bytes == 0) {
        *buffer = nullptr;    // "NULL will be written ... In both cases, this function will return SCE_OK."
    } else {
        // 64-byte aligned, with a guard after it that sceGxmDraw checks (SCE_GXM_ERROR_BUFFER_OVERRUN).
        std::unique_ptr<uint8_t[]> storage(new uint8_t[bytes + kGuardBytes + 64]);
        uint8_t* aligned = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(storage.get()) + 63) / 64 * 64);
        std::memset(aligned, 0, bytes);
        std::memset(aligned + bytes, kGuardPattern, kGuardBytes);
        s.uniform_buffers[aligned] = bytes;
        s.uniform_storage.push_back(std::move(storage));
        *buffer = aligned;
    }
    (fragment ? record->fragment_buffer_reserved : record->vertex_buffer_reserved) = true;
    return SCE_OK;
}
}  // namespace

int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext* context, void** buffer) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return reserve_buffer(context, buffer, false);
}

int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext* context, void** buffer) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return reserve_buffer(context, buffer, true);
}

int sceGxmSetVertexDefaultUniformBuffer(SceGxmContext* context, const void* buffer) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!buffer) return SCE_GXM_ERROR_INVALID_POINTER;
    record->vertex_buffer_reserved = true;
    return SCE_OK;
}

int sceGxmSetFragmentDefaultUniformBuffer(SceGxmContext* context, const void* buffer) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!buffer) return SCE_GXM_ERROR_INVALID_POINTER;
    record->fragment_buffer_reserved = true;
    return SCE_OK;
}

int sceGxmSetVertexUniformBuffer(SceGxmContext* context, unsigned int index, const void* buffer) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!buffer) return SCE_GXM_ERROR_INVALID_POINTER;
    if (index >= kMaxUniformBuffers) return SCE_GXM_ERROR_INVALID_VALUE;
    return SCE_OK;
}

int sceGxmSetFragmentUniformBuffer(SceGxmContext* context, unsigned int index, const void* buffer) {
    return behavior::sceGxmSetVertexUniformBuffer(context, index, buffer);
}

int sceGxmSetUniformDataF(void* uniform_buffer, const SceGxmProgramParameter* parameter, unsigned int component_offset,
                          unsigned int component_count, const float* source) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!uniform_buffer || !parameter || !source) return SCE_GXM_ERROR_INVALID_POINTER;
    const ShimParameter* shim_parameter = nullptr;
    for (const auto& program : s.programs)
        for (const auto& candidate : program.second.parameters)
            if (reinterpret_cast<const SceGxmProgramParameter*>(candidate.get()) == parameter) shim_parameter = candidate.get();
    if (!shim_parameter) return SCE_GXM_ERROR_INVALID_POINTER;
    const unsigned capacity = shim_parameter->component_count * std::max(1u, shim_parameter->array_size);
    if (component_offset + component_count > capacity) return SCE_GXM_ERROR_INVALID_VALUE;
    // The shim's convention: a uniform's resource index counts 32-bit words from the buffer's start.
    uint8_t* destination = static_cast<uint8_t*>(uniform_buffer) +
                           size_t(shim_parameter->resource_index + component_offset) * sizeof(float);
    bool inside = false;
    for (const auto& reserved : s.uniform_buffers) {
        const uint8_t* base = static_cast<const uint8_t*>(reserved.first);
        if (static_cast<const uint8_t*>(uniform_buffer) >= base &&
            static_cast<const uint8_t*>(uniform_buffer) < base + reserved.second) {
            inside = destination + size_t(component_count) * sizeof(float) <= base + reserved.second;
            if (!inside) violation("sceGxmSetUniformDataF: the write runs past the reserved default uniform buffer");
            break;
        }
    }
    if (!inside) return SCE_GXM_ERROR_INVALID_VALUE;
    std::memcpy(destination, source, size_t(component_count) * sizeof(float));
    return SCE_OK;
}

int sceGxmSetVertexStream(SceGxmContext* context, unsigned int index, const void* data) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!data) return SCE_GXM_ERROR_INVALID_POINTER;
    if (index >= kMaxVertexStreams) return SCE_GXM_ERROR_INVALID_VALUE;
    record->streams[index] = data;
    return SCE_OK;
}

int sceGxmSetVertexTexture(SceGxmContext* context, unsigned int unit, const SceGxmTexture* texture) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (unit >= kMaxTextureUnits) return SCE_GXM_ERROR_INVALID_VALUE;
    return SCE_OK;
}

int sceGxmSetFragmentTexture(SceGxmContext* context, unsigned int unit, const SceGxmTexture* texture) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (unit >= kMaxTextureUnits) return SCE_GXM_ERROR_INVALID_VALUE;
    return SCE_OK;
}

namespace {
int draw(SceGxmContext* context, SceGxmPrimitiveType primitive, SceGxmIndexFormat index_format, const void* index_data,
         unsigned int index_count) {
    State& s = state();
    ContextRec* record = nullptr;
    const int checked = check_context(context, &record);
    if (checked != SCE_OK) return checked;
    if (!record->in_scene) return SCE_GXM_ERROR_NOT_WITHIN_SCENE;
    if (!index_data) return SCE_GXM_ERROR_INVALID_POINTER;
    if (!record->vertex_program || !record->fragment_program) return SCE_GXM_ERROR_NULL_PROGRAM;
    const PatchedRec* vertex = patched_of(record->vertex_program);
    const PatchedRec* fragment = patched_of(record->fragment_program);
    if ((default_buffer_bytes(vertex) != 0 && !record->vertex_buffer_reserved) ||
        (default_buffer_bytes(fragment) != 0 && !record->fragment_buffer_reserved))
        return SCE_GXM_ERROR_UNIFORM_BUFFER_NOT_RESERVED;
    if (index_count == 0) return SCE_GXM_ERROR_INVALID_INDEX_COUNT;
    if (primitive == SCE_GXM_PRIMITIVE_POINTS && vertex && vertex->registered) {
        const ProgramModel* model = model_of(vertex->registered->program);
        if (model && !model->spec.writes_point_size) return kShimErrorInvalidPrimitiveType;
    }
    // The GPU reads only mapped memory (Sony's gxm/memory.h); the index run and every stream the vertex program uses
    // must have been written and mapped before the draw.
    const size_t index_bytes = size_t(index_count) * (index_format == SCE_GXM_INDEX_FORMAT_U32 ? 4 : 2);
    if (!is_gpu_mapped(index_data, index_bytes)) {
        violation("sceGxmDraw: the index data is not in memory mapped with sceGxmMapMemory");
        return kShimErrorInvalidMapping;
    }
    for (unsigned i = 0; vertex && i < vertex->stream_count; ++i) {
        const void* stream = record->streams[i];
        if (!stream || !is_gpu_mapped(stream, 1)) {
            violation("sceGxmDraw: vertex stream " + std::to_string(i) + " is unset or not in mapped memory");
            return kShimErrorInvalidMapping;
        }
    }
    // Debug libgxm: the bytes after a reserved default uniform buffer must be untouched.
    for (const auto& reserved : s.uniform_buffers) {
        const uint8_t* guard = static_cast<const uint8_t*>(reserved.first) + reserved.second;
        for (size_t i = 0; i < kGuardBytes; ++i) {
            if (guard[i] != kGuardPattern) {
                violation("sceGxmDraw: a default uniform buffer was written past its end");
                return kShimErrorBufferOverrun;
            }
        }
    }
    return SCE_OK;
}
}  // namespace

int sceGxmDraw(SceGxmContext* context, SceGxmPrimitiveType primitive, SceGxmIndexFormat index_format,
               const void* index_data, unsigned int index_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return draw(context, primitive, index_format, index_data, index_count);
}

int sceGxmDrawInstanced(SceGxmContext* context, SceGxmPrimitiveType primitive, SceGxmIndexFormat index_format,
                        const void* index_data, unsigned int index_count, unsigned int) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return draw(context, primitive, index_format, index_data, index_count);
}

int sceGxmTransferCopy(uint32_t width, uint32_t height, uint32_t, uint32_t, SceGxmTransferColorKeyMode,
                       SceGxmTransferFormat, SceGxmTransferType, const void* source, uint32_t, uint32_t, int32_t,
                       SceGxmTransferFormat, SceGxmTransferType, void* destination, uint32_t, uint32_t, int32_t,
                       SceGxmSyncObject* sync, uint32_t, const SceGxmNotification* notification) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    State& s = state();
    if (!s.initialized) return SCE_GXM_ERROR_UNINITIALIZED;
    if (!source || !destination) return SCE_GXM_ERROR_INVALID_POINTER;
    if (width == 0 || height == 0) return SCE_GXM_ERROR_INVALID_VALUE;
    if (sync && !s.sync_objects.count(sync)) return SCE_GXM_ERROR_INVALID_POINTER;
    queue_notification(s.fragment_pending, notification, "sceGxmTransferCopy");
    return SCE_OK;
}

int sceGxmTransferFinish(void) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return state().initialized ? int(SCE_OK) : int(SCE_GXM_ERROR_UNINITIALIZED);
}

// ---- surfaces ------------------------------------------------------------------------------------------------------

int sceGxmColorSurfaceInit(SceGxmColorSurface* surface, SceGxmColorFormat format, SceGxmColorSurfaceType type,
                           SceGxmColorSurfaceScaleMode scale, SceGxmOutputRegisterSize output_size, unsigned int width,
                           unsigned int height, unsigned int stride, void* data) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!surface || !data) return SCE_GXM_ERROR_INVALID_POINTER;
    if (width == 0 || height == 0 || stride < width || stride % 2 != 0 || reinterpret_cast<uintptr_t>(data) % 4 != 0)
        return SCE_GXM_ERROR_INVALID_VALUE;   // stride aligned to 2 pixels, data to 4 bytes (Sony's gxm/surface.h)
    std::memset(surface, 0, sizeof(*surface));
    surface->pbeSidebandWord = unsigned(format);
    surface->pbeEmitWords[0] = intern_pointer(data);
    surface->pbeEmitWords[1] = stride;
    surface->pbeEmitWords[2] = unsigned(type);
    surface->pbeEmitWords[3] = unsigned(scale);
    surface->pbeEmitWords[5] = kEnabledMarker;
    surface->outputRegisterSize = unsigned(output_size);
    set_surface_word(surface, 0, 0);                                      // clip min: x | y << 16
    set_surface_word(surface, 1, (width - 1) | ((height - 1) << 16));     // clip max
    set_surface_word(surface, 2, width);
    set_surface_word(surface, 3, height);
    return SCE_OK;
}

int sceGxmColorSurfaceInitDisabled(SceGxmColorSurface* surface) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    std::memset(surface, 0, sizeof(*surface));
    return SCE_OK;
}

SceBool sceGxmColorSurfaceIsEnabled(const SceGxmColorSurface* surface) {
    return surface && surface_enabled(surface) ? SCE_TRUE : SCE_FALSE;
}

void sceGxmColorSurfaceGetClip(const SceGxmColorSurface* surface, unsigned int* x_min, unsigned int* y_min,
                               unsigned int* x_max, unsigned int* y_max) {
    if (!surface) return;
    if (x_min) *x_min = surface_word(surface, 0) & 0xFFFF;
    if (y_min) *y_min = surface_word(surface, 0) >> 16;
    if (x_max) *x_max = surface_word(surface, 1) & 0xFFFF;
    if (y_max) *y_max = surface_word(surface, 1) >> 16;
}

void sceGxmColorSurfaceSetClip(SceGxmColorSurface* surface, unsigned int x_min, unsigned int y_min, unsigned int x_max,
                               unsigned int y_max) {
    if (!surface) return;
    set_surface_word(surface, 0, (x_min & 0xFFFF) | (y_min << 16));
    set_surface_word(surface, 1, (x_max & 0xFFFF) | (y_max << 16));
}

SceGxmColorSurfaceScaleMode sceGxmColorSurfaceGetScaleMode(const SceGxmColorSurface* surface) {
    return surface ? SceGxmColorSurfaceScaleMode(surface->pbeEmitWords[3]) : SCE_GXM_COLOR_SURFACE_SCALE_NONE;
}

void sceGxmColorSurfaceSetScaleMode(SceGxmColorSurface* surface, SceGxmColorSurfaceScaleMode mode) {
    if (surface) surface->pbeEmitWords[3] = unsigned(mode);
}

void* sceGxmColorSurfaceGetData(const SceGxmColorSurface* surface) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return surface ? const_cast<void*>(interned_pointer(surface->pbeEmitWords[0])) : nullptr;
}

int sceGxmColorSurfaceSetData(SceGxmColorSurface* surface, void* data) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!surface || !data) return SCE_GXM_ERROR_INVALID_POINTER;
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) return SCE_GXM_ERROR_INVALID_VALUE;
    surface->pbeEmitWords[0] = intern_pointer(data);
    return SCE_OK;
}

SceGxmColorFormat sceGxmColorSurfaceGetFormat(const SceGxmColorSurface* surface) {
    return surface ? SceGxmColorFormat(surface->pbeSidebandWord) : SceGxmColorFormat(0);
}

int sceGxmColorSurfaceSetFormat(SceGxmColorSurface* surface, SceGxmColorFormat format) {
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    surface->pbeSidebandWord = unsigned(format);
    return SCE_OK;
}

SceGxmColorSurfaceType sceGxmColorSurfaceGetType(const SceGxmColorSurface* surface) {
    return surface ? SceGxmColorSurfaceType(surface->pbeEmitWords[2]) : SCE_GXM_COLOR_SURFACE_LINEAR;
}

unsigned int sceGxmColorSurfaceGetStrideInPixels(const SceGxmColorSurface* surface) {
    return surface ? surface->pbeEmitWords[1] : 0;
}

SceGxmColorSurfaceGammaMode sceGxmColorSurfaceGetGammaMode(const SceGxmColorSurface* surface) {
    return surface ? SceGxmColorSurfaceGammaMode(surface->pbeEmitWords[4] & 0x3000) : SCE_GXM_COLOR_SURFACE_GAMMA_NONE;
}

int sceGxmColorSurfaceSetGammaMode(SceGxmColorSurface* surface, SceGxmColorSurfaceGammaMode mode) {
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    surface->pbeEmitWords[4] = (surface->pbeEmitWords[4] & ~0x3000u) | unsigned(mode);
    return SCE_OK;
}

SceGxmColorSurfaceDitherMode sceGxmColorSurfaceGetDitherMode(const SceGxmColorSurface* surface) {
    return surface ? SceGxmColorSurfaceDitherMode(surface->pbeEmitWords[4] & 0x8) : SCE_GXM_COLOR_SURFACE_DITHER_DISABLED;
}

int sceGxmColorSurfaceSetDitherMode(SceGxmColorSurface* surface, SceGxmColorSurfaceDitherMode mode) {
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    surface->pbeEmitWords[4] = (surface->pbeEmitWords[4] & ~0x8u) | unsigned(mode);
    return SCE_OK;
}

int sceGxmDepthStencilSurfaceInit(SceGxmDepthStencilSurface* surface, SceGxmDepthStencilFormat format,
                                  SceGxmDepthStencilSurfaceType type, unsigned int stride, void* depth, void* stencil) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    if (stride == 0 || stride % kTileSize != 0) return SCE_GXM_ERROR_INVALID_VALUE;   // a multiple of SCE_GXM_TILE_SIZEX
    if ((reinterpret_cast<uintptr_t>(depth) | reinterpret_cast<uintptr_t>(stencil)) % 16 != 0)
        return SCE_GXM_ERROR_INVALID_ALIGNMENT;   // SCE_GXM_DEPTHSTENCIL_SURFACE_ALIGNMENT
    std::memset(surface, 0, sizeof(*surface));
    surface->zlsControl = unsigned(format);
    surface->depthData = depth;
    surface->stencilData = stencil;
    surface->backgroundDepth = 1.0f;
    surface->backgroundControl = kDepthEnabled | (type == SCE_GXM_DEPTH_STENCIL_SURFACE_TILED ? kTiledBit : 0) |
                                 ((stride / kTileSize) << 16);
    return SCE_OK;
}

int sceGxmDepthStencilSurfaceInitDisabled(SceGxmDepthStencilSurface* surface) {
    if (!surface) return SCE_GXM_ERROR_INVALID_POINTER;
    std::memset(surface, 0, sizeof(*surface));
    return SCE_OK;
}

float sceGxmDepthStencilSurfaceGetBackgroundDepth(const SceGxmDepthStencilSurface* surface) {
    return surface ? surface->backgroundDepth : 0.0f;
}

void sceGxmDepthStencilSurfaceSetBackgroundDepth(SceGxmDepthStencilSurface* surface, float depth) {
    if (surface) surface->backgroundDepth = depth;
}

unsigned char sceGxmDepthStencilSurfaceGetBackgroundStencil(const SceGxmDepthStencilSurface* surface) {
    return surface ? static_cast<unsigned char>((surface->backgroundControl >> 8) & 0xFF) : 0;
}

void sceGxmDepthStencilSurfaceSetBackgroundStencil(SceGxmDepthStencilSurface* surface, unsigned char stencil) {
    if (surface) surface->backgroundControl = (surface->backgroundControl & ~0xFF00u) | (unsigned(stencil) << 8);
}

SceBool sceGxmDepthStencilSurfaceIsEnabled(const SceGxmDepthStencilSurface* surface) {
    return surface && (surface->backgroundControl & kDepthEnabled) ? SCE_TRUE : SCE_FALSE;
}

void sceGxmDepthStencilSurfaceSetForceLoadMode(SceGxmDepthStencilSurface* surface, SceGxmDepthStencilForceLoadMode mode) {
    if (surface) surface->backgroundControl = (surface->backgroundControl & ~kForceLoadBit) | unsigned(mode);
}

SceGxmDepthStencilForceLoadMode sceGxmDepthStencilSurfaceGetForceLoadMode(const SceGxmDepthStencilSurface* surface) {
    return surface && (surface->backgroundControl & kForceLoadBit) ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED
                                                                    : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED;
}

void sceGxmDepthStencilSurfaceSetForceStoreMode(SceGxmDepthStencilSurface* surface, SceGxmDepthStencilForceStoreMode mode) {
    if (surface) surface->backgroundControl = (surface->backgroundControl & ~kForceStoreBit) | unsigned(mode);
}

SceGxmDepthStencilForceStoreMode sceGxmDepthStencilSurfaceGetForceStoreMode(const SceGxmDepthStencilSurface* surface) {
    return surface && (surface->backgroundControl & kForceStoreBit) ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED
                                                                     : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED;
}

SceGxmDepthStencilFormat sceGxmDepthStencilSurfaceGetFormat(const SceGxmDepthStencilSurface* surface) {
    return surface ? SceGxmDepthStencilFormat(surface->zlsControl) : SceGxmDepthStencilFormat(0);
}

unsigned int sceGxmDepthStencilSurfaceGetStrideInSamples(const SceGxmDepthStencilSurface* surface) {
    return surface ? (surface->backgroundControl >> 16) * kTileSize : 0;
}

}  // namespace behavior
}  // namespace shim
