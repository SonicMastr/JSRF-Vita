// A libgxm session brought up the way the SDK's samples do it, through the shim (plan Task 25): initialize, memory,
// context, render target, sync objects and shader patcher. The shim's own tests use it, and later tasks' tests can use
// it for the objects around the renderer code they test. It is a stand-in for the SDK's sample setup, not the M17
// core's: the real device code (Task 26) is what those tests drive.
#pragma once

#include <cstdlib>
#include <cstring>
#include <vector>

#include "gxm_shim.h"
#include "gxm_test.h"

struct SessionDisplayData {
    void* address;
};

struct Session {
    static constexpr size_t kMiB = 1024 * 1024;

    SceUID block_rings = -1, block_data = -1, block_vertex_usse = -1, block_fragment_usse = -1, block_driver = -1;
    uint8_t* rings = nullptr;
    uint8_t* data = nullptr;          // 1 MiB of mapped CDRAM for vertex, index and texture data
    uint8_t* vertex_usse = nullptr;
    uint8_t* fragment_usse = nullptr;
    unsigned vertex_usse_offset = 0, fragment_usse_offset = 0;
    std::vector<uint8_t> host_memory = std::vector<uint8_t>(64 * 1024);
    SceGxmContext* context = nullptr;
    SceGxmRenderTarget* target = nullptr;
    SceGxmSyncObject* sync[2] = {nullptr, nullptr};
    SceGxmShaderPatcher* patcher = nullptr;
    size_t usse_cursor[2] = {0, 0};   // bump allocators for the patcher's USSE callbacks (vertex, fragment)
    static inline unsigned display_callbacks = 0;

    // The display queue callback the SDK documents: flip, then wait for the flip (Sony's gxm/display_queue.h).
    static void display_callback(const void* callback_data) {
        ++display_callbacks;
        SceDisplayFrameBuf frame{};
        frame.size = sizeof(frame);
        frame.base = static_cast<const SessionDisplayData*>(callback_data)->address;
        frame.pitch = 960;
        frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
        frame.width = 960;
        frame.height = 544;
        sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
        sceDisplayWaitSetFrameBuf();
    }

    static void* host_alloc(void*, SceSize size) { return std::malloc(size); }
    static void host_free(void*, void* memory) { std::free(memory); }
    static void* vertex_usse_alloc(void* user, SceSize size, unsigned int* offset) { return usse_alloc(user, 0, size, offset); }
    static void* fragment_usse_alloc(void* user, SceSize size, unsigned int* offset) { return usse_alloc(user, 1, size, offset); }
    static void usse_free(void*, void*) {}

    static void* usse_alloc(void* user, int which, SceSize size, unsigned int* offset) {
        Session* self = static_cast<Session*>(user);
        uint8_t* base = which == 0 ? self->vertex_usse : self->fragment_usse;
        size_t& cursor = self->usse_cursor[which];
        if (cursor + size > 256 * 1024) return nullptr;
        void* result = base + cursor;
        *offset = (which == 0 ? self->vertex_usse_offset : self->fragment_usse_offset) + unsigned(cursor);
        cursor += (size + 15) / 16 * 16;
        return result;
    }

    static uint8_t* alloc_and_base(const char* name, SceKernelMemBlockType type, size_t size, SceUID* uid) {
        *uid = sceKernelAllocMemBlock(name, type, SceSize(size), nullptr);
        require(*uid >= 0, std::string("sceKernelAllocMemBlock ") + name);
        void* base = nullptr;
        require(sceKernelGetMemBlockBase(*uid, &base) == SCE_OK, "sceKernelGetMemBlockBase");
        return static_cast<uint8_t*>(base);
    }

    // `max_pending`: displayQueueMaxPendingCount.
    void open(unsigned max_pending = 3) {
        display_callbacks = 0;
        SceGxmInitializeParams init{};
        init.flags = SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;
        init.displayQueueMaxPendingCount = max_pending;
        init.displayQueueCallback = &Session::display_callback;
        init.displayQueueCallbackDataSize = sizeof(SessionDisplayData);
        init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
        require(sceGxmInitialize(&init) == SCE_OK, "sceGxmInitialize");

        rings = alloc_and_base("rings", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 4 * kMiB, &block_rings);
        require(sceGxmMapMemory(rings, 4 * kMiB, SCE_GXM_MEMORY_ATTRIB_RW) == SCE_OK, "map rings");
        data = alloc_and_base("data", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, kMiB, &block_data);
        require(sceGxmMapMemory(data, kMiB, SCE_GXM_MEMORY_ATTRIB_RW) == SCE_OK, "map data");
        vertex_usse = alloc_and_base("vertex usse", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256 * 1024, &block_vertex_usse);
        require(sceGxmMapVertexUsseMemory(vertex_usse, 256 * 1024, &vertex_usse_offset) == SCE_OK, "map vertex usse");
        fragment_usse = alloc_and_base("fragment usse", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256 * 1024, &block_fragment_usse);
        require(sceGxmMapFragmentUsseMemory(fragment_usse, 256 * 1024, &fragment_usse_offset) == SCE_OK, "map fragment usse");

        SceGxmContextParams context_params{};
        context_params.hostMem = host_memory.data();
        context_params.hostMemSize = SceSize(host_memory.size());
        context_params.vdmRingBufferMem = rings;
        context_params.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
        context_params.vertexRingBufferMem = rings + 128 * 1024;
        context_params.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
        context_params.fragmentRingBufferMem = rings + 128 * 1024 + 2 * kMiB;
        context_params.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
        context_params.fragmentUsseRingBufferMem = fragment_usse + 240 * 1024;   // the last 16 KiB of the mapped USSE block
        context_params.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
        context_params.fragmentUsseRingBufferOffset = fragment_usse_offset + 240 * 1024;
        require(sceGxmCreateContext(&context_params, &context) == SCE_OK, "sceGxmCreateContext");

        SceGxmRenderTargetParams target_params{};
        target_params.width = 640;
        target_params.height = 480;
        target_params.scenesPerFrame = 1;
        target_params.driverMemBlock = -1;
        unsigned driver_bytes = 0;
        require(sceGxmGetRenderTargetMemSize(&target_params, &driver_bytes) == SCE_OK, "sceGxmGetRenderTargetMemSize");
        alloc_and_base("target", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, kMiB, &block_driver);
        target_params.driverMemBlock = block_driver;
        require(sceGxmCreateRenderTarget(&target_params, &target) == SCE_OK, "sceGxmCreateRenderTarget");

        for (SceGxmSyncObject*& object : sync) require(sceGxmSyncObjectCreate(&object) == SCE_OK, "sceGxmSyncObjectCreate");

        SceGxmShaderPatcherParams patcher_params{};
        patcher_params.userData = this;
        patcher_params.hostAllocCallback = &Session::host_alloc;
        patcher_params.hostFreeCallback = &Session::host_free;
        patcher_params.bufferAllocCallback = &Session::host_alloc;      // buffer memory is not asked for (sizes default to 0)
        patcher_params.bufferFreeCallback = &Session::host_free;
        patcher_params.vertexUsseAllocCallback = &Session::vertex_usse_alloc;
        patcher_params.vertexUsseFreeCallback = &Session::usse_free;
        patcher_params.fragmentUsseAllocCallback = &Session::fragment_usse_alloc;
        patcher_params.fragmentUsseFreeCallback = &Session::usse_free;
        require(sceGxmShaderPatcherCreate(&patcher_params, &patcher) == SCE_OK, "sceGxmShaderPatcherCreate");
    }

    // The teardown order the SDK documents: idle the GPU and the display queue, then destroy the objects, unmap, free
    // the memory and terminate (spec M17-D2: the only place sceGxmFinish runs).
    void close() {
        sceGxmFinish(context);
        require(sceGxmDisplayQueueFinish() == SCE_OK, "sceGxmDisplayQueueFinish");
        require(sceGxmShaderPatcherDestroy(patcher) == SCE_OK, "sceGxmShaderPatcherDestroy");
        require(sceGxmDestroyRenderTarget(target) == SCE_OK, "sceGxmDestroyRenderTarget");
        require(sceKernelFreeMemBlock(block_driver) == SCE_OK, "free driver block");
        for (SceGxmSyncObject* object : sync) require(sceGxmSyncObjectDestroy(object) == SCE_OK, "sceGxmSyncObjectDestroy");
        require(sceGxmDestroyContext(context) == SCE_OK, "sceGxmDestroyContext");
        require(sceGxmUnmapFragmentUsseMemory(fragment_usse) == SCE_OK, "unmap fragment usse");
        require(sceGxmUnmapVertexUsseMemory(vertex_usse) == SCE_OK, "unmap vertex usse");
        require(sceGxmUnmapMemory(data) == SCE_OK, "unmap data");
        require(sceGxmUnmapMemory(rings) == SCE_OK, "unmap rings");
        for (SceUID block : {block_rings, block_data, block_vertex_usse, block_fragment_usse})
            require(sceKernelFreeMemBlock(block) == SCE_OK, "free block");
        require(sceGxmTerminate() == SCE_OK, "sceGxmTerminate");
    }
};
