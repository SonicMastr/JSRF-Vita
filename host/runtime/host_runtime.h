#pragma once
// Everything the host keeps alive for as long as guest code can run (spec §6.2, §12.2 items 3 and 5).
#include <cstdint>
#include <string>
#include <vector>

#include "loader/kernel_thunks.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"
#include "patch/trap.h"
#include "runtime/xthread.h"
#include "symbols/symbol_db.h"
#include "xbe/xbe.h"

namespace host::runtime {

// Owns the state that the patched XBE points into. The patched code holds raw addresses of the trap and
// fs: stubs (ExecArena), of the kernel data storage (KernelData), and of the entry thread's fake
// KPCR (XboxThread); the trap handler and crash filter hold the SymbolDb and TrapTable. None of it may
// die while guest code can still run, which includes the time the process spends exiting.
//
// Create it with create() for real use. Member order matters: arena_ must precede traps_, which keeps a
// reference to it. The object is neither copyable nor movable: image_.file points into file_, and
// entry_thread_ is self-referential (see XboxThread).
class HostRuntime {
public:
    HostRuntime() = default;
    HostRuntime(const HostRuntime&) = delete;
    HostRuntime& operator=(const HostRuntime&) = delete;

    // Allocates the process-wide runtime and deliberately never frees it. Guest threads, trap stubs and
    // the crash filter may still be executing while the process exits and static destructors run, so
    // tearing the stubs and tables down would turn a clean exit into an access violation. The OS
    // reclaims everything at process end.
    static HostRuntime& create();

    // Takes ownership of the XBE file bytes, parses them, and keeps a copy of the header page. On failure
    // returns false and sets err; the runtime then holds no usable XBE.
    bool load_xbe(std::vector<uint8_t> file, std::string& err);

    // Read-only views for later milestones (for example XAPI reading the XBE's library versions).
    const std::vector<uint8_t>& xbe_file() const { return file_; }
    const xbe::Image& image() const { return image_; }
    // Bytes [0, size_of_headers) of the XBE file, which are the headers as mapped at the base address
    // (spec §12.2 item 3). Separate storage from file_, so it stays valid whatever happens to that buffer.
    const std::vector<uint8_t>& xbe_header_copy() const { return header_copy_; }
    const symbols::SymbolDb& symbols() const { return symbols_; }
    const patch::TrapTable& traps() const { return traps_; }
    // Original bytes of every instruction the patchers overwrote (spec §12.2 item 5), in patch order.
    const std::vector<patch::PatchRecord>& patch_log() const { return patch_log_; }

    // Mutable access for boot, which fills these in while patching.
    symbols::SymbolDb& symbols() { return symbols_; }
    patch::ExecArena& arena() { return arena_; }
    patch::TrapTable& traps() { return traps_; }
    loader::KernelData& kernel_data() { return kernel_data_; }
    XboxThread& entry_thread() { return entry_thread_; }
    std::vector<patch::PatchRecord>& patch_log() { return patch_log_; }

private:
    std::vector<uint8_t> file_;
    xbe::Image image_;
    std::vector<uint8_t> header_copy_;
    symbols::SymbolDb symbols_;
    patch::ExecArena arena_;
    patch::TrapTable traps_{arena_};
    loader::KernelData kernel_data_;
    XboxThread entry_thread_;
    std::vector<patch::PatchRecord> patch_log_;
};

}  // namespace host::runtime
