// Helpers of the Task 29 shim tests (plan Task 29): memory blocks for a hand-built Device, and readers of the shim's
// recording. Included by every test file of the task.
#pragma once

#include <cstring>
#include <string>
#include <vector>

#include "gxm/m17/vita/device.h"
#include "gxm_shim.h"
#include "gxm_test.h"
#include "gxm_test_session.h"

namespace scene_test {

using namespace rhi::gxm::m17::vita;

constexpr uint32_t kMiB = 1u << 20;

// ---- memory and the device ----------------------------------------------------------------------------------------

inline Span alloc_cdram(const char* name, uint32_t bytes) {
    Span span;
    span.uid = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, nullptr);
    require(span.uid >= 0, std::string("allocate ") + name);
    require(sceKernelGetMemBlockBase(span.uid, &span.base) == SCE_OK, "memblock base");
    span.bytes = bytes;
    require(sceGxmMapMemory(span.base, bytes, SCE_GXM_MEMORY_ATTRIB_RW) == SCE_OK, std::string("map ") + name);
    span.mapped = true;
    return span;
}

inline void free_span(Span& span) {
    if (span.mapped) require(sceGxmUnmapMemory(span.base) == SCE_OK, "unmap");
    if (span.uid >= 0) require(sceKernelFreeMemBlock(span.uid) == SCE_OK, "free");
    span = Span{};
}

// ---- reading the recording ----------------------------------------------------------------------------------------

template <class T>
T blob_as(const GxmCall& call, size_t arg) {
    const GxmBlob* blob = shim_blob(call, arg);
    require(blob != nullptr && blob->bytes.size() == sizeof(T), "a recorded copy of argument " + std::to_string(arg));
    T value;
    std::memcpy(&value, blob->bytes.data(), sizeof(T));
    return value;
}

inline void require_clean() {
    const std::vector<std::string> violations = shim_violations();
    std::string text;
    for (const std::string& line : violations) text += "\n  " + line;
    require(violations.empty(), "the shim recorded violations:" + text);
}

inline bool contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

inline std::vector<size_t> find_all(const char* name) {
    std::vector<size_t> found;
    for (size_t at = shim_find(name); at != SIZE_MAX; at = shim_find(name, at + 1)) found.push_back(at);
    return found;
}

}  // namespace scene_test
