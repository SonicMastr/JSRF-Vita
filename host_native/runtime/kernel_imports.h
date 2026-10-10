#pragma once
// The kernel thunk table on a native host (spec M14-D7). The XBE's table (spec §4: 0x001C3F60, 120 imports) holds
// `0x80000000 | ordinal` per import until a loader replaces it, and the game calls a kernel function through its slot
// (`call [slot]`) and reads a data export through it. The hybrid host writes host function addresses there
// (host/loader/kernel_thunks.cpp); a native host writes values translated code can reach:
//   - a function slot gets an import id, kKernelImportBase + ordinal, which the externals table maps to the
//     implementation's adapter (or, for a function xkrnl does not implement, to nothing: call_external then stops,
//     naming the export, as the hybrid host's trap stubs do);
//   - a data slot gets the guest address of the kernel's storage for it.
// The table is walked slot by slot, as the hybrid host walks it, so the kernel allocates its data exports in the same
// order and the pool lays out the same (spec M14-D4, D10).
#include <xkrnl/exports.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace native {

// Import ids, kKernelImportBase + ordinal: above every guest code address (the XBE ends below 0x00300000), below the
// guest-call hook's return address (0xFFFEFFF0, guest_calls.h) and the kernel's host routine ids (0xFFFF0000 + n).
// The Xbox kernel's ordinals end near 380 (exports.cpp), well under kMaxImportOrdinal.
constexpr uint32_t kKernelImportBase = 0xFFFE0000;
constexpr uint32_t kMaxImportOrdinal = 0x0FFF;

// The guest address of a data export's storage (KeTickCount, the object types, ...); 0 when there is none.
using DataExportStorage = std::function<xmem::GuestAddr(const xkrnl::KernelExport&)>;

struct KernelImportCounts {
    size_t implemented = 0;   // function slots whose id runs an implementation
    size_t trapped = 0;       // function slots whose id stops the run
    size_t data = 0;          // data slots pointing at storage
};

// Rewrites the table at guest address `thunk_table` until its zero entry. Fails (with err) on an entry without the
// ordinal flag, an ordinal the kernel's export table does not know, or a data export without storage.
bool install_kernel_imports(uint32_t thunk_table, const std::vector<xkrnl::Implementation>& implementations,
                            const DataExportStorage& data_storage, KernelImportCounts& counts, std::string& err);

// The kernel export behind an import id, or nullptr for any other value.
const xkrnl::KernelExport* kernel_import(uint32_t id);

}  // namespace native
