#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace host::patch {

// Bump allocator over RWX pages for generated stubs. Memory lives until the arena is destroyed.
class ExecArena {
public:
    ExecArena() = default;
    ~ExecArena();
    ExecArena(const ExecArena&) = delete;
    ExecArena& operator=(const ExecArena&) = delete;

    // `size` bytes, 16-byte aligned. Throws std::bad_alloc if the OS refuses.
    uint8_t* alloc(size_t size);

private:
    static constexpr size_t kChunk = 64 * 1024;
    std::vector<uint8_t*> chunks_;
    uint8_t* cur_ = nullptr;
    size_t left_ = 0;
};

void flush_icache(const void* p, size_t n);

}  // namespace host::patch
