#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <xkrnl/exports.h>
#include "loader/va_span.h"
#include "patch/registry.h"
#include "patch/trap.h"

namespace host::loader {

// Zeroed storage for kernel data exports (KeTickCount, XboxHardwareInfo, ...). Must outlive the game:
// HostRuntime owns the instance and never frees it.
struct KernelData {
    std::vector<std::unique_ptr<uint8_t[]>> blocks;
};

// Gives the storage a data export's thunk slot points at (KeTickCount, ...). It must stay valid for the life of
// the process. Returns nullptr if there is none.
using DataExportStorage = std::function<void*(const xkrnl::KernelExport&)>;

struct KernelThunkCounts {
    size_t implemented = 0;   // function slots pointing at a registered implementation
    size_t trapped = 0;       // function slots pointing at a trap stub
    size_t data = 0;          // data slots pointing at storage
};

// Walks the thunk table at thunk_va until a zero entry. Each `0x80000000 | ordinal` entry becomes the address of:
//   - the registered implementation (spec M2 §3.3), for a function the registry has;
//   - a kernel trap stub, for any other function;
//   - storage from `data_storage`, for a data export.
// Fails on ordinals missing from the xkrnl table, on entries without the high bit, and on data exports without
// storage.
bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, const patch::Registry& registry, patch::TrapTable& traps,
                         const DataExportStorage& data_storage, KernelThunkCounts& counts, std::string& err);

}  // namespace host::loader
