#pragma once
#include <iosfwd>
// The header of hash logs and recordings (spec M4b-D9, §4.3; amendment A9; the host since M14-D10):
//   # jsrf-lockstep 3
//   # xbe-sha1 <40 hex> arena 0x02000000 mode deterministic epoch 2001-11-15T00:00:00Z zcache warm host hybrid ...
//   ... host-sha1 <40 hex>   (the second line, wrapped here)
// --hash-compare refuses a reference whose header differs, naming the field; host-sha1 is compared only between two
// hybrid logs.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::lockstep {

constexpr const char* kEpochText = "2001-11-15T00:00:00Z";   // spec M4b-D4's epoch, as the header writes it

// Which host wrote the log: jsrf.exe, which runs the XBE's x86 code (hybrid), or jsrf-native, which runs only its
// translation (native).
enum class HostKind { Hybrid, Native };
const char* host_kind_name(HostKind kind);   // "hybrid" or "native"

struct LockstepHeader {
    std::string xbe_sha1;          // 40 lower-case hex digits
    uint32_t arena_base = 0;
    bool deterministic = false;
    std::string epoch = kEpochText;
    bool zcache_warm = false;
    HostKind host = HostKind::Hybrid;
    // SHA-1 of the executable that wrote the log (host_build_sha1). The hybrid host's code can leave residue the game
    // copies into its memory (spec M4b-R6: a host function's result registers, for one), and another build leaves
    // other residue, so logs of two hybrid builds are not compared. The native host's code leaves nothing that
    // depends on its build: it leaves on the guest stack and in MXCSR what the hybrid host's stack switch leaves
    // (spec M14-D10), and a compare with the native host, of any build, is what checks that.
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
// Bounded host-file hashing; no executable-sized allocation (M16 Razor note).
std::string stream_sha1(std::istream& input, std::string& err);
// SHA-1 (the kernel's XcSHA*, src/xc_sha1.cpp) in lower-case hex.
std::string sha1_hex(const std::vector<uint8_t>& bytes);

}  // namespace host::lockstep
