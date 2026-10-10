#pragma once
// M16-D6: portable ahead-of-time lowering of decoded NV2A vertex programs.
// GPU backends consume the same Program through their shader lowerings.
#include "xshader.h"

namespace xshader {
using NativeVertexKernel = void (*)(const float (&constants)[192][4], const VertexIn* inputs,
                                   size_t count, VertexOut* outputs);

struct NativeVertexEntry {
    const uint32_t* words;
    size_t word_count;
    NativeVertexKernel kernel;
};

// Full header and microcode equality, including words after an early END.
// A lookup happens at shader creation, never per vertex. Unknown programs
// keep the existing batch interpreter; no runtime executable allocation.
NativeVertexKernel match_native_vertex(const NativeVertexEntry* entries, size_t entry_count,
                                      const uint32_t* words, size_t word_count);
NativeVertexKernel find_native_vertex(const uint32_t* words, size_t word_count);

// Emits one C++17 function, with literal source selectors and instruction
// expressions. No opcode dispatch remains in the generated vertex loop.
// On rejection source is empty and reason identifies the unsupported fact.
bool build_native_vertex(const Program&, const std::string& function_name,
                         std::string& source, std::string& reason);
} // namespace xshader
