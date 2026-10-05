#pragma once
// The header of hash logs and recordings (spec M4b-D9, §4.3; amendment A9):
//   # jsrf-lockstep 2
//   # xbe-sha1 <40 hex> arena 0x10000000 mode deterministic epoch 2001-11-15T00:00:00Z zcache warm host-sha1 <40 hex>
// --hash-compare refuses a reference whose header differs, naming the field.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::lockstep {

constexpr const char* kEpochText = "2001-11-15T00:00:00Z";   // spec M4b-D4's epoch, as the header writes it

struct LockstepHeader {
    std::string xbe_sha1;          // 40 lower-case hex digits
    uint32_t arena_base = 0;
    bool deterministic = false;
    std::string epoch = kEpochText;
    bool zcache_warm = false;
    // SHA-1 of the jsrf.exe that wrote the log (host_build_sha1). Host code runs on the guest's stack and leaves
    // residue the game can copy into its memory (spec M4b-R6), and another build leaves other residue: logs of
    // different builds are never comparable.
    std::string host_sha1;
};

std::string format_header(const LockstepHeader& header);   // both lines, each ending in "\n"
// err: "line 1: ..." or "line 2: ...".
std::optional<LockstepHeader> parse_header(std::string_view first, std::string_view second, std::string& err);
// "<field>: reference <a>, this run <b>" for the first field that differs, in header order; nullopt if none.
std::optional<std::string> header_difference(const LockstepHeader& reference, const LockstepHeader& run);
// SHA-1 in lower-case hex of the executable file that is running (jsrf.exe, or the test program); empty with `err`
// set if the file cannot be read.
std::string host_build_sha1(std::string& err);
// SHA-1 (the kernel's XcSHA*, src/xc_sha1.cpp) in lower-case hex.
std::string sha1_hex(const std::vector<uint8_t>& bytes);

}  // namespace host::lockstep
