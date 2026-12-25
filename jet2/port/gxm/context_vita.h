// libgxm's life: initialisation, the immediate context and its rings, the shader patcher, the display buffers and the
// render targets (Graphics Internals Guide 3.1-3.4, 3.8, 4.2).
//
// Create it on the thread that starts the renderer, before the frame slots are mapped (mapping needs libgxm), and
// destroy it there after the render thread has ended. In between, only the render thread calls libgxm.
#pragma once

#include <psp2/gxm.h>
#include <psp2/types.h>

#include <cstdint>
#include <string>
#include <vector>

#include "memory.h"
#include "memory_vita.h"
#include "present.h"
#include "targets_vita.h"

namespace jet2::gxm {

// The sizes are the budget's (memory.h), and why they are what they are is in the report.
struct ContextSizes {
    uint32_t parameter_buffer = jet2gxm::kParameterBufferBytes;
    uint32_t vdm_ring = jet2gxm::kVdmRingBytes;
    uint32_t vertex_ring = jet2gxm::kVertexRingBytes;
    uint32_t fragment_ring = jet2gxm::kFragmentRingBytes;
    uint32_t fragment_usse_ring = jet2gxm::kFragmentUsseRingBytes;
    uint32_t patcher_buffer = jet2gxm::kPatcherBufferBytes;
    uint32_t patcher_vertex_usse = jet2gxm::kPatcherVertexUsseBytes;
    uint32_t patcher_fragment_usse = jet2gxm::kPatcherFragmentUsseBytes;
    // Flips that may be queued, counting the frame the GPU still draws: all 3 buffers. With 2 the render thread waited in
    // sceGxmDisplayQueueAddEntry (7.8 ms a frame in the Skyscraper district, 4,70) while the GPU ran out of work: 54.7
    // frames a second against 56.9. Where the GPU keeps up, the queue does not fill and nothing is shown later.
    uint32_t display_queue_pending = 3;
    // Where the four rings are; the reason, and the budget's entries, are with kRingMemory (memory.h). Set Cdram to
    // compare on the device.
    jet2gxm::MemoryKind ring_memory = jet2gxm::kRingMemory;
};

class VitaContext {
public:
    using Log = void (*)(void* context, const char* line);

    VitaContext() = default;
    ~VitaContext() { destroy(); }
    VitaContext(const VitaContext&) = delete;
    VitaContext& operator=(const VitaContext&) = delete;

    bool create(const ContextSizes& sizes, Log log, void* log_context, std::string& err);
    // The render thread has ended: its sink waited for the GPU and released every program.
    void destroy();

    SceGxmContext* context() const { return context_; }
    SceGxmShaderPatcher* patcher() const { return patcher_; }
    jet2gxm::VitaMemory& memory() { return memory_; }
    jet2gxm::RenderTargetCache* render_targets() { return &render_targets_; }
    // kDisplayBuffers entries.
    void display(DisplayBuffer (&out)[kDisplayBuffers]);
    // Words 0 to 3 of the notification region, zeroed: the sink's frame ends.
    volatile uint32_t* notification_words() const { return notification_words_; }

private:
    enum class UsseKind { Vertex, Fragment };
    struct Usse {
        SceUID uid = -1;
        void* base = nullptr;
        uint32_t bytes = 0;
        uint32_t offset = 0;
    };
    bool mapped_block(const char* name, jet2gxm::MemoryKind kind, jet2gxm::MemoryAccess access, uint32_t bytes,
                      jet2gxm::MemoryBlock*& out, std::string& err);
    bool usse_block(const char* name, UsseKind kind, jet2gxm::MemoryKind memory, uint32_t bytes, Usse& out,
                    std::string& err);
    bool create_context(const ContextSizes& sizes, std::string& err);
    bool create_patcher(const ContextSizes& sizes, std::string& err);
    bool create_display_buffers(std::string& err);
    void log(const std::string& line) const;

    Log log_ = nullptr;
    void* log_context_ = nullptr;
    bool initialized_ = false;
    jet2gxm::VitaMemory memory_;
    jet2gxm::RenderTargetCache render_targets_;
    std::vector<jet2gxm::MemoryBlock*> blocks_;
    Usse fragment_usse_ring_, patcher_vertex_, patcher_fragment_;
    void* context_host_ = nullptr;
    SceGxmContext* context_ = nullptr;
    SceGxmShaderPatcher* patcher_ = nullptr;
    volatile uint32_t* notification_words_ = nullptr;
    SceGxmColorSurface surfaces_[kDisplayBuffers] = {};
    SceGxmSyncObject* syncs_[kDisplayBuffers] = {};
    void* pixels_[kDisplayBuffers] = {};
};

}  // namespace jet2::gxm
