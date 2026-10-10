#include "kernel_imports.h"

#include <cstdio>
#include <cstring>

#include "guest_calls.h"

namespace native {
namespace {

// The XBE stores each kernel import as `0x80000000 | ordinal` (high bit set: import by ordinal; spec §4).
constexpr uint32_t kOrdinalImportFlag = 0x80000000u;
constexpr uint32_t kOrdinalMask = 0x7FFFFFFFu;
// The real table has 120 entries (spec §4). The cap only stops a missing terminator from running away.
constexpr uint32_t kMaxThunkSlots = 1024;

std::string hex8(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(value));
    return text;
}

const xkrnl::NativeEntry* adapter_of(const std::vector<xkrnl::Implementation>& implementations, uint32_t ordinal) {
    for (const xkrnl::Implementation& impl : implementations)
        if (impl.ordinal == ordinal) return &impl.native;
    return nullptr;
}

}  // namespace

bool install_kernel_imports(uint32_t thunk_table, const std::vector<xkrnl::Implementation>& implementations,
                            const DataExportStorage& data_storage, KernelImportCounts& counts, std::string& err) {
    counts = {};
    for (uint32_t slot = 0; slot < kMaxThunkSlots; ++slot) {
        uint8_t* p = xmem::host<uint8_t>(thunk_table + 4 * slot);
        uint32_t value = 0;
        std::memcpy(&value, p, 4);
        if (value == 0) return true;   // the table ends with a zero entry
        if (!(value & kOrdinalImportFlag)) {
            err = "kernel thunk slot " + std::to_string(slot) + " holds " + hex8(value) +
                  ", not an ordinal import (already patched?)";
            return false;
        }
        const uint32_t ordinal = value & kOrdinalMask;
        const xkrnl::KernelExport* e = ordinal <= kMaxImportOrdinal ? xkrnl::find_kernel_export(ordinal) : nullptr;
        if (!e) {
            err = "unknown kernel ordinal " + std::to_string(ordinal) + " in thunk slot " + std::to_string(slot);
            return false;
        }
        uint32_t target = 0;
        if (e->kind == xkrnl::ExportKind::Function) {
            target = kKernelImportBase + ordinal;
            const xkrnl::NativeEntry* entry = adapter_of(implementations, ordinal);
            if (entry && *entry) {
                set_external(target, *entry);
                ++counts.implemented;
            } else {
                ++counts.trapped;   // no external: call_external stops and names it (kernel_import)
            }
        } else {
            target = data_storage(*e);
            if (!target) {
                err = std::string("no storage for kernel data export ") + e->name;
                return false;
            }
            ++counts.data;
        }
        std::memcpy(p, &target, 4);
    }
    err = "kernel thunk table has no terminator within " + std::to_string(kMaxThunkSlots) + " slots";
    return false;
}

const xkrnl::KernelExport* kernel_import(uint32_t id) {
    if (id < kKernelImportBase || id - kKernelImportBase > kMaxImportOrdinal) return nullptr;
    return xkrnl::find_kernel_export(id - kKernelImportBase);
}

}  // namespace native
