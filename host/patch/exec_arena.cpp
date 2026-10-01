#include "patch/exec_arena.h"

#include <windows.h>

#include <algorithm>
#include <new>

namespace host::patch {

ExecArena::~ExecArena() {
    for (uint8_t* c : chunks_) VirtualFree(c, 0, MEM_RELEASE);
}

uint8_t* ExecArena::alloc(size_t size) {
    size = (size + 15) & ~size_t(15);  // round up to 16 so every stub starts 16-byte aligned
    // Start a new chunk when the current one is too small (the leftover tail is abandoned). A request bigger
    // than the standard chunk gets a chunk of its own.
    if (size > left_) {
        const size_t chunk = std::max(kChunk, size);
        auto* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, chunk, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        if (!p) throw std::bad_alloc();
        chunks_.push_back(p);
        cur_ = p;
        left_ = chunk;
    }
    uint8_t* out = cur_;
    cur_ += size;
    left_ -= size;
    return out;
}

void flush_icache(const void* p, size_t n) {
    FlushInstructionCache(GetCurrentProcess(), p, n);
}

}  // namespace host::patch
