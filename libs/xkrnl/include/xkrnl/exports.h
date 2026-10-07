#pragma once
// Metadata for the xboxkrnl.exe exports that JSRF's default.xbe imports (spec §4: 120 imports).
// Ordinals were decoded from the XBE's kernel thunk table at 0x001C3F60 (each entry is 0x80000000 | ordinal),
// and the names match symbols/kernel_imports.csv (a unit test compares the two).
#include <cstddef>
#include <cstdint>

namespace xkrnl {

// A kernel export is either code or a variable that imports read and write directly (for example
// KeTickCount): the thunk entry for a Data export must point at storage, not at a function.
enum class ExportKind : uint8_t { Function, Data };
// Calling convention of a Function export, as the kernel's callers use it:
//   Stdcall  - arguments on the stack, callee pops them; the default for kernel (NTAPI) functions.
//   Fastcall - first two arguments in ECX and EDX; used by the Kf*/Iof*/Obf* functions (KfRaiseIrql, ...).
//   Cdecl    - caller pops the arguments; used by varargs functions such as DbgPrint.
//   None     - Data exports have no calling convention.
//   Thiscall - `this` in ECX, the rest on the stack, callee pops them: no kernel export, but the game's own methods,
//              whose decompiled forms override their translations (spec M12-D4, M14-D11).
enum class CallConv : uint8_t { Stdcall, Fastcall, Cdecl, None, Thiscall };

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

// All exports imported by JSRF, sorted by ordinal (find_kernel_export() binary-searches this order).
ExportTable kernel_exports();

// The export with this ordinal, or nullptr if JSRF does not import it.
const KernelExport* find_kernel_export(uint32_t ordinal);

}  // namespace xkrnl
