#pragma once
// What jsrf.exe does at every presented frame for lockstep (spec M4b-D8, D11; plan ruling R8), called from Swap on
// the game thread: the pokes due at this frame, the three region hashes, the hash-log line, the dump, and the
// comparison with a reference, which stops the run with exit code 3 at the first difference.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "lockstep/hash_log.h"
#include "lockstep/header.h"
#include "lockstep/poke.h"
#include "lockstep/regions.h"

namespace host::lockstep {

struct LockstepOptions {
    std::filesystem::path hash_log;       // --hash-log
    std::filesystem::path hash_compare;   // --hash-compare
    std::vector<Poke> pokes;              // --poke
    std::optional<uint64_t> dump_frame;   // --dump-frame
    std::filesystem::path dump_dir;       // --dump-dir
    bool any() const { return !hash_log.empty() || !hash_compare.empty() || !pokes.empty() || dump_frame.has_value(); }
};

// What the hook needs from the host, so tests can give a fake guest.
struct LockstepEnv {
    GuestBytes bytes;
    std::function<uint32_t*(uint32_t address)> writable_dword;     // --poke's target
    std::function<std::vector<xkrnl::MemoryRun>()> heap_runs;      // Kernel::committed_virtual_memory
    std::function<std::vector<xkrnl::StackRange>()> stack_ranges;  // Kernel::guest_stack_ranges (M4b-D12); empty = none
    std::function<void(const std::string& line)> log;
    std::function<void(unsigned code, const std::string& line)> stop;   // jsrf.exe: runtime::end_process
};

class FrameLockstep {
public:
    // Opens the hash log and reads and checks the reference. nullptr with err set if a file cannot be read or
    // written, the reference is malformed, or its header differs ("--hash-compare <file>: <field>: ...").
    static std::unique_ptr<FrameLockstep> create(const LockstepOptions& options, const LockstepHeader& header,
                                                 LockstepEnv env, std::string& err);
    void on_frame(uint64_t frame);

private:
    void warn_about_stacks_outside_window(const std::vector<xkrnl::StackRange>& stacks);
    FrameLockstep(LockstepOptions options, LockstepEnv env) : options_(std::move(options)), env_(std::move(env)) {}
    LockstepOptions options_;
    LockstepEnv env_;
    std::unique_ptr<HashLogWriter> writer_;
    std::unique_ptr<HashComparer> comparer_;
    std::set<uint32_t> checked_stack_threads_;   // thread ids whose stack was checked against the window
};

}  // namespace host::lockstep
