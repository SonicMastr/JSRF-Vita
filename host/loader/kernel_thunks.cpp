#include "loader/kernel_thunks.h"

#include <cstring>

#include <xkrnl/exports.h>
#include "symbols/csv.h"

namespace host::loader {
namespace {

// The XBE stores each kernel import as `0x80000000 | ordinal` (high bit set = import by ordinal);
// the Xbox loader would overwrite it with the export's address (spec §4, thunk table at 0x001C3F60).
constexpr uint32_t kOrdinalImportFlag = 0x80000000u;
constexpr uint32_t kOrdinalMask = 0x7FFFFFFFu;

// The real table has 120 entries (spec §4). The cap only stops a missing terminator from running away.
constexpr uint32_t kMaxThunkSlots = 1024;

}  // namespace

bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, const patch::Registry& registry, patch::TrapTable& traps,
                         const DataExportStorage& data_storage, KernelThunkCounts& counts, std::string& err) {
    counts = {};
    for (uint32_t slot = 0; slot < kMaxThunkSlots; ++slot) {
        uint8_t* p = mem.ptr(thunk_va + 4 * slot, 4);
        if (!p) {
            err = "kernel thunk slot " + std::to_string(slot) + " is outside the mapped image";
            return false;
        }
        uint32_t v = 0;
        std::memcpy(&v, p, 4);
        if (v == 0) return true;  // the table ends with a zero entry
        if (!(v & kOrdinalImportFlag)) {
            err = "kernel thunk slot " + std::to_string(slot) + " holds " + symbols::hex8(v) +
                  ", not an ordinal import (already patched?)";
            return false;
        }
        const uint32_t ordinal = v & kOrdinalMask;
        const xkrnl::KernelExport* e = xkrnl::find_kernel_export(ordinal);
        if (!e) {
            err = "unknown kernel ordinal " + std::to_string(ordinal) + " in thunk slot " + std::to_string(slot);
            return false;
        }
        // Function imports are called through the thunk, so they point at code: the registered implementation,
        // or a trap stub. Data imports (KeTickCount etc.) are read through the thunk, so they point at storage.
        uint32_t target = 0;
        if (e->kind == xkrnl::ExportKind::Function) {
            if (const patch::Replacement* r = registry.kernel(ordinal)) {
                target = r->target;
                ++counts.implemented;
            } else {
                target = traps.make_stub({patch::TrapKind::Kernel, e->name, ordinal});
                ++counts.trapped;
            }
        } else {
            void* storage = data_storage(*e);
            if (!storage) {
                err = std::string("no storage for kernel data export ") + e->name;
                return false;
            }
            target = uint32_t(uintptr_t(storage));
            ++counts.data;
        }
        std::memcpy(p, &target, 4);
    }
    err = "kernel thunk table has no terminator within " + std::to_string(kMaxThunkSlots) + " slots";
    return false;
}

}  // namespace host::loader
