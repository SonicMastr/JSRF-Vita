#pragma once
// Metadata for the xboxkrnl.exe exports that JSRF's default.xbe imports (spec §4: 120 imports).
// Ordinals were decoded from the XBE's kernel thunk table at 0x001C3F60.
#include <cstddef>
#include <cstdint>

namespace xkrnl {

enum class ExportKind : uint8_t { Function, Data };
enum class CallConv : uint8_t { Stdcall, Fastcall, Cdecl, None };

struct KernelExport {
    uint16_t ordinal;
    const char* name;
    ExportKind kind;
    CallConv conv;       // None for data exports
    uint16_t data_size;  // bytes of storage for data exports; 0 for functions
};

struct ExportTable {
    const KernelExport* data;
    size_t size;
};

// All exports imported by JSRF, sorted by ordinal.
ExportTable kernel_exports();

// The export with this ordinal, or nullptr if JSRF does not import it.
const KernelExport* find_kernel_export(uint32_t ordinal);

}  // namespace xkrnl
