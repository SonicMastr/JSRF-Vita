#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace host::symbols {
class SymbolDb;
}

namespace host::runtime {

// Return addresses found by following saved EBP links from `ebp`. Stops at max_frames, a null or
// unreadable frame, or a frame pointer that does not increase.
std::vector<uint32_t> walk_ebp_chain(uint32_t ebp, size_t max_frames);

// Installs an unhandled-exception filter (spec §6.5) that logs the exception, registers and a
// symbolized stack through `syms` (may be null), then writes a minidump to `dump_path`.
void install_crash_handler(const symbols::SymbolDb* syms, std::filesystem::path dump_path);

// DbgHelp is single-threaded, and both the crash filter and the stall watchdog (spec M8-D4) call MiniDumpWriteDump.
// The watchdog waits for this lock; the crash filter tries it for about 2 s and dumps anyway if it cannot have it
// (a crash must never wait forever). Returns whether the lock was taken; unlock only then.
bool lock_dbghelp(bool wait);
void unlock_dbghelp();

}  // namespace host::runtime
