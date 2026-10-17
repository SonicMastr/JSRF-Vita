// The libgxm recording shim's shared state (plan Task 25). Only gxm_shim_*.cpp include this; tests use gxm_shim.h.
#pragma once

#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "gxm_shim.h"

namespace shim {

// ---- recording -----------------------------------------------------------------------------------------------------

template <class T>
uint64_t widen(T value) {
    if constexpr (std::is_pointer<T>::value) {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(value));
    } else if constexpr (std::is_floating_point<T>::value) {
        if constexpr (sizeof(T) == 4) {
            float f = static_cast<float>(value);
            uint32_t bits;
            std::memcpy(&bits, &f, 4);
            return bits;
        } else {
            uint64_t bits;
            std::memcpy(&bits, &value, 8);
            return bits;
        }
    } else if constexpr (std::is_enum<T>::value) {
        return widen(static_cast<typename std::underlying_type<T>::type>(value));
    } else if constexpr (std::is_signed<T>::value) {
        return static_cast<uint64_t>(static_cast<int64_t>(value));
    } else {
        return static_cast<uint64_t>(value);
    }
}

// One call being recorded: the wrapper adds the arguments, then commit() appends the call and says whether an
// injected failure replaces the behaviour.
class CallRecorder {
public:
    explicit CallRecorder(const char* name) { call_.name = name; }
    template <class T>
    void arg(T value) { call_.args.push_back(widen(value)); }
    void blob(size_t arg_index, const void* data, size_t element_size, size_t count);
    void text(size_t arg_index, const char* string);
    void context(const void* context) { context_ = context; }
    bool commit(int64_t* forced);

private:
    GxmCall call_;
    const void* context_ = nullptr;
};

// True on the thread currently running the display queue callback.
bool in_display_callback();

// ---- state ---------------------------------------------------------------------------------------------------------

struct ContextRec {
    bool in_scene = false;
    const SceGxmVertexProgram* vertex_program = nullptr;
    const SceGxmFragmentProgram* fragment_program = nullptr;
    uint32_t user_thread = 0;       // the first thread that used the context
    uint32_t scenes = 0;
    bool vertex_buffer_reserved = false;     // a default uniform buffer reserved or set since the program or scene changed
    bool fragment_buffer_reserved = false;
    const void* streams[16] = {};            // sceGxmSetVertexStream, by index
};

struct RenderTargetRec {
    SceGxmRenderTargetParams params{};
    SceUID block = -1;
};

struct ProgramModel {
    ShimProgramSpec spec;
    std::vector<std::unique_ptr<ShimParameter>> parameters;   // stable addresses: SceGxmProgramParameter* points here
    std::vector<size_t> parameter_index;
};

struct PatcherRec;

struct RegisteredRec {
    PatcherRec* patcher = nullptr;
    const SceGxmProgram* program = nullptr;
    void* buffer_mem = nullptr;
    unsigned buffer_bytes = 0;
    void* host_mem = nullptr;       // the patcher's own record of the registration, from the host callback
    unsigned host_bytes = 0;
    unsigned programs = 0;          // live vertex or fragment programs made from it
};

struct PatchedRec {
    bool fragment = false;
    PatcherRec* patcher = nullptr;
    RegisteredRec* registered = nullptr;
    std::string key;
    unsigned refs = 1;
    unsigned stream_count = 0;      // vertex programs: the streams the program reads
    void* host_mem = nullptr;
    unsigned host_bytes = 0;
    void* usse_mem = nullptr;
    unsigned usse_bytes = 0;
};

struct PatcherRec {
    SceGxmShaderPatcherParams params{};
    void* user_data = nullptr;
    unsigned host_bytes = 0;
    unsigned buffer_bytes = 0;
    unsigned vertex_usse_bytes = 0;
    unsigned fragment_usse_bytes = 0;
    std::vector<std::unique_ptr<RegisteredRec>> registered;
    std::map<std::string, PatchedRec*> cache;   // "finds or creates" (Sony's shader_patcher.h)
};

struct PendingNotification {
    volatile unsigned int* address = nullptr;
    unsigned int value = 0;
};

struct BlockRec {
    SceUID uid = 0;
    SceKernelMemBlockType type = 0;
    ShimMemory kind = ShimMemory::User;
    size_t size = 0;
    uint8_t* base = nullptr;        // aligned to the block's granularity
    std::unique_ptr<uint8_t[]> storage;
    std::string name;
};

struct MappingRec {
    const uint8_t* base = nullptr;
    size_t size = 0;
    int kind = 0;                   // 0 gpu, 1 vertex usse, 2 fragment usse
};

struct DisplayEntry {
    std::vector<uint8_t> data;
};

struct State {
    // calls
    std::vector<GxmCall> calls;
    std::map<std::thread::id, uint32_t> thread_tags;
    std::vector<std::string> violations;
    struct Failure {
        std::string name;
        int64_t result = 0;
        uint32_t skip = 0;
        uint32_t times = 0;
    };
    std::vector<Failure> failures;

    // libgxm
    bool initialized = false;
    SceGxmInitializeParams init_params{};
    std::vector<unsigned int> notifications;    // the region
    std::deque<PendingNotification> vertex_pending;
    std::deque<PendingNotification> fragment_pending;
    unsigned waiting = 0;
    unsigned wait_calls = 0;
    bool auto_complete = false;
    uint32_t wait_timeout_ms = 10000;
    std::deque<DisplayEntry> display_queue;
    std::unordered_map<const void*, ContextRec> contexts;
    std::unordered_map<const void*, RenderTargetRec> render_targets;
    std::set<const void*> sync_objects;
    std::unordered_map<const void*, std::unique_ptr<PatcherRec>> patchers;
    std::unordered_map<const void*, PatchedRec*> patched;     // vertex and fragment programs by handle
    std::unordered_map<const void*, RegisteredRec*> registered;
    std::vector<std::unique_ptr<PatchedRec>> patched_storage;
    std::unordered_map<const void*, std::unique_ptr<uint8_t[]>> object_storage;   // handle storage
    std::unordered_map<const void*, ProgramModel> programs;
    std::unordered_map<uint32_t, ShimProgramSpec> content_models;   // by the id in bytes 4-7 of a "GXP\0" program
    std::vector<std::unique_ptr<uint8_t[]>> program_storage;
    ShimPatcherSizes patcher_sizes;
    std::unordered_map<const void*, size_t> uniform_buffers;    // reserved default uniform buffers and their bytes
    std::vector<std::unique_ptr<uint8_t[]>> uniform_storage;
    std::unordered_map<const void*, uint32_t> interned_ids;     // texture and surface pointers as small ids
    std::vector<const void*> interned;

    // memory
    std::map<SceUID, BlockRec> blocks;
    SceUID next_uid = 0x1000;
    size_t budget[3] = {112u * 1024 * 1024, 26u * 1024 * 1024, 512u * 1024 * 1024};
    size_t used[3] = {0, 0, 0};
    uint8_t fill = 0xCD;
    std::vector<MappingRec> mappings;
    unsigned next_usse_offset = 0x4000;
    std::set<int> modules;

    // display
    unsigned set_frame_buf_calls = 0;
    unsigned wait_set_frame_buf_calls = 0;
};

// The one lock (recursive: a display or patcher callback may call back into the shim on the same thread) and the
// state it guards. Every behaviour holds the lock for its whole body, except while it spins in a wait.
std::recursive_mutex& mutex();
State& state();
void reset_state();   // shim_reset's body, with the lock held

void violation(const std::string& text);

// The model of a program: the one attached to its address, or, for a program whose bytes are "GXP\0" followed by an id
// that shim_define_program_by_id knows, the model of that id (made on first lookup). Null for any other program.
// The caller holds the lock.
const ProgramModel* program_model(const SceGxmProgram* program);

// Handles: opaque libgxm objects are small host allocations that the shim recognises by address.
void* new_handle(size_t bytes = 16);
void free_handle(const void* handle);

// Texture and surface fields that hold addresses keep a small id (interned pointer) so a 64-bit host pointer fits the
// SDK's 30- and 26-bit fields, and a struct copy keeps its meaning.
uint32_t intern_pointer(const void* pointer);
const void* interned_pointer(uint32_t id);

// Memory class of a memblock type, or -1 for a type the Vita does not know.
int memblock_class(SceKernelMemBlockType type);
size_t memblock_granularity(ShimMemory kind);
const BlockRec* find_block_containing(const void* address, size_t bytes);
bool is_mapped(const void* base, size_t size);
// True when [base, base + size) lies inside one range mapped with sceGxmMapMemory.
bool is_gpu_mapped(const void* base, size_t size);

size_t complete_queue(std::deque<PendingNotification>& queue, uint32_t serial);

// ---- behaviours (the "custom" functions of shim_api.txt) ----------------------------------------------------------

namespace behavior {
#include "gxm_shim_behaviors.inc"
}  // namespace behavior

}  // namespace shim
