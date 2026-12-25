#include "errors.h"
#include "context_vita.h"

#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gxm_calls.h"
#include "gxm_sink.h"
#include "present_vita.h"

namespace jet2::gxm {
namespace {

bool gxm_ok(int status, const char* operation, std::string& err) {
    if (status >= 0) return true;
    char text[128];
    std::snprintf(text, sizeof text, "gxm: %s: 0x%08X", operation, static_cast<unsigned>(status));
    err = text;
    return false;
}

void* patcher_host_alloc(void*, SceSize bytes) { return std::malloc(bytes); }
void patcher_host_free(void*, void* memory) { std::free(memory); }

}  // namespace

void VitaContext::log(const std::string& line) const {
    if (log_ != nullptr) log_(log_context_, line.c_str());
}

// One memblock mapped for the GPU, kept until destroy().
bool VitaContext::mapped_block(const char* name, jet2gxm::MemoryKind kind, jet2gxm::MemoryAccess access,
                               uint32_t bytes, jet2gxm::MemoryBlock*& out, std::string& err) {
    auto* block = new jet2gxm::MemoryBlock;
    if (!memory_.map_block(name, kind, access, jet2gxm::round_to_granule(bytes, kind), *block, err)) {
        delete block;
        return false;
    }
    blocks_.push_back(block);
    out = block;
    log("gxm memory: " + std::string(name) + " " + jet2gxm::memory_kind_name(kind) + " " + std::to_string(block->bytes));
    return true;
}

// USSE code memory has its own mapping calls and address space (Graphics guide 3.2), so VitaMemory cannot map it.
bool VitaContext::usse_block(const char* name, UsseKind kind, jet2gxm::MemoryKind memory, uint32_t bytes, Usse& out,
                             std::string& err) {
    out.bytes = jet2gxm::round_to_granule(bytes, memory);
    out.uid = sceKernelAllocMemBlock(name,
                                     memory == jet2gxm::MemoryKind::Cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW
                                                                          : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                                     out.bytes, nullptr);
    if (!gxm_ok(out.uid, name, err) || !gxm_ok(sceKernelGetMemBlockBase(out.uid, &out.base), name, err)) return false;
    unsigned int offset = 0;
    const int status = kind == UsseKind::Vertex ? sceGxmMapVertexUsseMemory(out.base, out.bytes, &offset)
                                                : sceGxmMapFragmentUsseMemory(out.base, out.bytes, &offset);
    if (!gxm_ok(status, name, err)) {
        out.base = nullptr;
        return false;
    }
    out.offset = offset;
    log("gxm memory: " + std::string(name) + " " + jet2gxm::memory_kind_name(memory) + " " +
        std::to_string(out.bytes));
    return true;
}

bool VitaContext::create(const ContextSizes& sizes, Log log_function, void* log_context, std::string& err) {
    log_ = log_function;
    log_context_ = log_context;

    SceGxmInitializeParams init{};
    // The display queue's thread runs on CPU2. The render thread is on CPU1, or with the Direct3D device thread on CPU2
    // as well (platform/src/placement.cpp).
    init.flags = SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2;
    init.displayQueueMaxPendingCount = sizes.display_queue_pending;
    init.displayQueueCallback = &flip_display;
    init.displayQueueCallbackDataSize = sizeof(DisplayEntry);
    // The library's limit on the queue's data (Graphics guide 3.1).
    if (init.displayQueueMaxPendingCount * init.displayQueueCallbackDataSize > 512) {
        err = "gxm: the display queue's data is over 512 bytes";
        return false;
    }
    init.parameterBufferSize = sizes.parameter_buffer;
    if (!gxm_ok(sceGxmInitialize(&init), "sceGxmInitialize", err)) return false;
    initialized_ = true;

    // 512 words that the GPU writes and the CPU reads, zero at initialisation (psp2/gxm.h, Graphics guide 3.7).
    volatile unsigned int* region = sceGxmGetNotificationRegion();
    if (region == nullptr) {
        err = "gxm: no notification region";
        return false;
    }
    notification_words_ = reinterpret_cast<volatile uint32_t*>(region);
    for (uint32_t i = 0; i < GxmSink::kNotificationWords; ++i) notification_words_[i] = 0;

    return create_context(sizes, err) && create_patcher(sizes, err) && create_display_buffers(err);
}

bool VitaContext::create_context(const ContextSizes& sizes, std::string& err) {
    using jet2gxm::MemoryAccess;
    const jet2gxm::MemoryKind rings = sizes.ring_memory;
    jet2gxm::MemoryBlock *vdm = nullptr, *vertex = nullptr, *fragment = nullptr;
    // The rings are read by the GPU only (Graphics guide 3.3).
    if (!mapped_block("gxm-vdm-ring", rings, MemoryAccess::Read, sizes.vdm_ring, vdm, err) ||
        !mapped_block("gxm-vertex-ring", rings, MemoryAccess::Read, sizes.vertex_ring, vertex, err) ||
        !mapped_block("gxm-fragment-ring", rings, MemoryAccess::Read, sizes.fragment_ring, fragment, err) ||
        !usse_block("gxm-fragment-usse-ring", UsseKind::Fragment, rings, sizes.fragment_usse_ring,
                    fragment_usse_ring_, err))
        return false;
    context_host_ = std::calloc(1, SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    if (context_host_ == nullptr) {
        err = "gxm: no memory for the context";
        return false;
    }
    SceGxmContextParams params{};
    params.hostMem = context_host_;
    params.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    params.vdmRingBufferMem = vdm->base;
    params.vdmRingBufferMemSize = vdm->bytes;
    params.vertexRingBufferMem = vertex->base;
    params.vertexRingBufferMemSize = vertex->bytes;
    params.fragmentRingBufferMem = fragment->base;
    params.fragmentRingBufferMemSize = fragment->bytes;
    params.fragmentUsseRingBufferMem = fragment_usse_ring_.base;
    params.fragmentUsseRingBufferMemSize = fragment_usse_ring_.bytes;
    params.fragmentUsseRingBufferOffset = fragment_usse_ring_.offset;
    return gxm_ok(sceGxmCreateContext(&params, &context_), "sceGxmCreateContext", err);
}

bool VitaContext::create_patcher(const ContextSizes& sizes, std::string& err) {
    // Written once a program and read by the GPU every draw: video memory.
    constexpr jet2gxm::MemoryKind kCode = jet2gxm::MemoryKind::Cdram;
    jet2gxm::MemoryBlock* buffer = nullptr;
    if (!mapped_block("gxm-patcher-buffer", kCode, jet2gxm::MemoryAccess::ReadWrite, sizes.patcher_buffer, buffer,
                      err) ||
        !usse_block("gxm-patcher-vertex", UsseKind::Vertex, kCode, sizes.patcher_vertex_usse, patcher_vertex_, err) ||
        !usse_block("gxm-patcher-fragment", UsseKind::Fragment, kCode, sizes.patcher_fragment_usse, patcher_fragment_,
                    err))
        return false;
    SceGxmShaderPatcherParams params{};
    params.hostAllocCallback = &patcher_host_alloc;
    params.hostFreeCallback = &patcher_host_free;
    params.bufferMem = buffer->base;
    params.bufferMemSize = buffer->bytes;
    params.vertexUsseMem = patcher_vertex_.base;
    params.vertexUsseMemSize = patcher_vertex_.bytes;
    params.vertexUsseOffset = patcher_vertex_.offset;
    params.fragmentUsseMem = patcher_fragment_.base;
    params.fragmentUsseMemSize = patcher_fragment_.bytes;
    params.fragmentUsseOffset = patcher_fragment_.offset;
    return gxm_ok(sceGxmShaderPatcherCreate(&params, &patcher_), "sceGxmShaderPatcherCreate", err);
}

bool VitaContext::create_display_buffers(std::string& err) {
    for (uint32_t i = 0; i < kDisplayBuffers; ++i) {
        jet2gxm::MemoryBlock* block = nullptr;
        const std::string name = "gxm-display-" + std::to_string(i);
        if (!mapped_block(name.c_str(), jet2gxm::MemoryKind::Cdram, jet2gxm::MemoryAccess::ReadWrite,
                          jet2gxm::kDisplayBufferBytes, block, err))
            return false;
        std::memset(block->base, 0, block->bytes);
        pixels_[i] = block->base;
        if (!gxm_ok(sceGxmColorSurfaceInit(&surfaces_[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                           SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                           kDisplayWidth, kDisplayHeight, kDisplayWidth, block->base),
                    "sceGxmColorSurfaceInit", err) ||
            !gxm_ok(sceGxmSyncObjectCreate(&syncs_[i]), "sceGxmSyncObjectCreate", err))
            return false;
    }
    return true;
}

void VitaContext::display(DisplayBuffer (&out)[kDisplayBuffers]) {
    for (uint32_t i = 0; i < kDisplayBuffers; ++i) out[i] = DisplayBuffer{&surfaces_[i], syncs_[i], pixels_[i]};
}

// The guide's order (3.1): the GPU idle, the flips drained, sync objects, patcher, render targets, context, memory,
// then libgxm itself.
void VitaContext::destroy() {
    if (!initialized_) return;
    if (context_ != nullptr) sceGxmFinish(context_);
    note_result("sceGxmDisplayQueueFinish", sceGxmDisplayQueueFinish());
    // Scan-out stops before the buffers it reads are freed.
    note_result("sceDisplaySetFrameBuf", sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME));
    note_result("sceDisplayWaitSetFrameBuf", sceDisplayWaitSetFrameBuf());
    for (SceGxmSyncObject*& sync : syncs_) {
        if (sync != nullptr) note_result("sceGxmSyncObjectDestroy", sceGxmSyncObjectDestroy(sync));
        sync = nullptr;
    }
    if (patcher_ != nullptr) note_result("sceGxmShaderPatcherDestroy", sceGxmShaderPatcherDestroy(patcher_));
    patcher_ = nullptr;
    render_targets_.destroy_all();
    if (context_ != nullptr) note_result("sceGxmDestroyContext", sceGxmDestroyContext(context_));
    context_ = nullptr;
    std::free(context_host_);
    context_host_ = nullptr;

    for (Usse* usse : {&fragment_usse_ring_, &patcher_vertex_, &patcher_fragment_}) {
        if (usse->base != nullptr) {
            if (usse == &patcher_vertex_) note_result("sceGxmUnmapVertexUsseMemory", sceGxmUnmapVertexUsseMemory(usse->base));
            else note_result("sceGxmUnmapFragmentUsseMemory", sceGxmUnmapFragmentUsseMemory(usse->base));
        }
        if (usse->uid >= 0) note_result("sceKernelFreeMemBlock", sceKernelFreeMemBlock(usse->uid));
        *usse = Usse{};
    }
    for (jet2gxm::MemoryBlock* block : blocks_) {
        memory_.unmap_block(*block);
        delete block;
    }
    blocks_.clear();
    note_result("sceGxmTerminate", sceGxmTerminate());
    initialized_ = false;
}

}  // namespace jet2::gxm
