#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/trap.h"

namespace host::loader {

// Zeroed storage for kernel data exports (KeTickCount, XboxHardwareInfo, ...). Must outlive the game:
// HostRuntime owns the instance and never frees it.
struct KernelData {
    std::vector<std::unique_ptr<uint8_t[]>> blocks;
};

// Walks the thunk table at thunk_va until a zero entry. Each `0x80000000 | ordinal` entry becomes the
// address of a kernel trap stub (functions) or of zeroed storage (data) (spec §6.2 step 3).
// Fails on ordinals missing from the xkrnl table and on entries without the high bit.
bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, patch::TrapTable& traps, KernelData& data, size_t& patched,
                         std::string& err);

}  // namespace host::loader
