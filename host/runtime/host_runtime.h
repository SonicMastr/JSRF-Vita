#pragma once
// Everything the host keeps alive for as long as guest code can run (spec §6.2, §12.2 items 3 and 5).
#include <rhi/rhi.h>
#include <xkrnl/kernel.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "loader/kernel_thunks.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"
#include "xbe/xbe.h"

namespace host::runtime {

// Owns the state that the patched XBE points into. The patched code holds raw addresses of the trap and
// fs: stubs (ExecArena), and of the kernel's objects (including its data exports) and fake
// KPCRs (xkrnl::Kernel); the trap handler and crash filter hold the SymbolDb and TrapTable. None of it may
// die while guest code can still run, which includes the time the process spends exiting.
//
// Create it with create() for real use. Member order matters: arena_ must precede traps_, which keeps a
// reference to it. The object is neither copyable nor movable: image_.file points into file_, and
// the kernel's guest threads hold pointers into it.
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
    // jsrf.exe's own PE header page as Windows loaded it, saved before boot() turns the page into the XBE/PE hybrid
    // header (spec M2 §3.2), so diagnostics can still read it.
    const std::vector<uint8_t>& pe_header_backup() const { return pe_header_backup_; }
    std::vector<uint8_t>& pe_header_backup() { return pe_header_backup_; }
    const symbols::SymbolDb& symbols() const { return symbols_; }
    const patch::TrapTable& traps() const { return traps_; }
    // Original bytes of every instruction the patchers overwrote (spec §12.2 item 5), in patch order.
    const std::vector<patch::PatchRecord>& patch_log() const { return patch_log_; }

    // Mutable access for boot, which fills these in while patching.
    symbols::SymbolDb& symbols() { return symbols_; }
    patch::ExecArena& arena() { return arena_; }
    patch::TrapTable& traps() { return traps_; }
    // The Xbox kernel (spec M2 §3.1). boot() creates it once the XBE is loaded, because it needs the XBE's TLS
    // template and the user's folders. Like everything else here it is never destroyed.
    void create_kernel(xkrnl::Config config, xkrnl::HostHooks hooks);
    xkrnl::Kernel& kernel() { return *kernel_; }
    std::vector<patch::PatchRecord>& patch_log() { return patch_log_; }
    // Frames the game's D3D thread hands to the main thread (spec M3a §4.3). Lives as long as the process, like
    // everything else the guest can reach.
    rhi::FrameQueue& frames() { return frames_; }

private:
    std::vector<uint8_t> file_;
    xbe::Image image_;
    std::vector<uint8_t> header_copy_;
    std::vector<uint8_t> pe_header_backup_;
    symbols::SymbolDb symbols_;
    patch::ExecArena arena_;
    patch::TrapTable traps_{arena_};
    std::unique_ptr<xkrnl::Kernel> kernel_;
    std::vector<patch::PatchRecord> patch_log_;
    rhi::FrameQueue frames_{2};
};

}  // namespace host::runtime
