// The lockstep header, the hash log, the comparer, --poke and the warm-cache check (spec M4b-D9, D11, §4.3; amendments
// A8, A9; plan rulings R14, R15).
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <algorithm>

#include "lockstep/hash_log.h"
#include "lockstep/header.h"
#include "lockstep/poke.h"
#include "lockstep/zcache.h"

using namespace host::lockstep;

TEST_CASE("host SHA streams an executable with bounded reads") {
    class GeneratedFile : public std::streambuf {
    public:
        size_t remaining = 1000000;
        size_t largest_read = 0;
        std::streamsize xsgetn(char* data, std::streamsize count) override {
            largest_read = std::max(largest_read, size_t(count));
            const size_t bytes = std::min(remaining, size_t(count));
            std::fill_n(data, bytes, 'a');
            remaining -= bytes;
            return std::streamsize(bytes);
        }
    } file;
    std::istream input(&file);
    std::string err;
    CHECK(stream_sha1(input, err) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    CHECK(err.empty());
    CHECK(file.remaining == 0);
    CHECK(file.largest_read <= 16384);
    for (size_t bytes : {size_t(0), size_t(55), size_t(56), size_t(63), size_t(64), size_t(16384), size_t(16387)}) {
        std::string data(bytes, '\0');
        for (size_t i = 0; i < bytes; ++i) data[i] = char(i * 19);
        std::istringstream stream(data);
        CHECK(stream_sha1(stream, err) == sha1_hex(std::vector<uint8_t>(data.begin(), data.end())));
    }
    std::istringstream failed("abc");
    failed.setstate(std::ios::badbit);
    CHECK(stream_sha1(failed, err).empty());
    CHECK_FALSE(err.empty());
}

namespace {

LockstepHeader sample_header() {
    LockstepHeader h;
    h.xbe_sha1 = "0123456789abcdef0123456789abcdef01234567";
    h.arena_base = 0x10000000;
    h.deterministic = true;
    h.zcache_warm = true;
    h.host_sha1 = "fedcba9876543210fedcba9876543210fedcba98";
    return h;
}

FrameRecord frame(uint64_t n, uint32_t tick, uint64_t globals, uint64_t object, uint64_t heap) {
    return FrameRecord{n, tick, {{"game_globals", globals}, {"game_object", object}, {"heap", heap}}};
}

}  // namespace

TEST_CASE("the header has spec §4.3's two lines and reads back (spec M4b-D9, M14-D10)") {
    const std::string text = format_header(sample_header());
    CHECK(text == "# jsrf-lockstep 3\n# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode "
                  "deterministic epoch 2001-11-15T00:00:00Z zcache warm host hybrid host-sha1 "
                  "fedcba9876543210fedcba9876543210fedcba98\n");
    std::string err;
    const std::optional<LockstepHeader> back =
        parse_header("# jsrf-lockstep 3",
                     "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode deterministic "
                     "epoch 2001-11-15T00:00:00Z zcache warm host native host-sha1 "
                     "fedcba9876543210fedcba9876543210fedcba98",
                     err);
    REQUIRE_MESSAGE(back, err);
    CHECK(back->host == HostKind::Native);
    CHECK(back->host_sha1 == "fedcba9876543210fedcba9876543210fedcba98");
    CHECK_FALSE(parse_header("# jsrf-lockstep 3",
                             "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode deterministic "
                             "epoch 2001-11-15T00:00:00Z zcache warm host vita host-sha1 "
                             "fedcba9876543210fedcba9876543210fedcba98",
                             err));
    CHECK(err.rfind("line 2: ", 0) == 0);
    // The arena field is strictly 0x plus 8 hex digits.
    CHECK_FALSE(parse_header("# jsrf-lockstep 3",
                             "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x1000000G mode deterministic "
                             "epoch 2001-11-15T00:00:00Z zcache warm host hybrid host-sha1 "
                             "fedcba9876543210fedcba9876543210fedcba98",
                             err));
    CHECK(err.rfind("line 2: ", 0) == 0);
    CHECK_FALSE(parse_header("# jsrf-lockstep 3",
                             "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x+0000000 mode deterministic "
                             "epoch 2001-11-15T00:00:00Z zcache warm host hybrid host-sha1 "
                             "fedcba9876543210fedcba9876543210fedcba98",
                             err));
    // Version 2 had no host field.
    CHECK_FALSE(parse_header("# jsrf-lockstep 2", "# xbe-sha1 x", err));
    CHECK(err == "line 1: expected '# jsrf-lockstep 3'");
}

TEST_CASE("header_difference names the first field that differs") {
    LockstepHeader run = sample_header();
    run.zcache_warm = false;
    CHECK(header_difference(sample_header(), run) == std::optional<std::string>("zcache: reference warm, this run cold"));
    run = sample_header();
    run.arena_base = 0x20000000;
    CHECK(header_difference(sample_header(), run) ==
          std::optional<std::string>("arena: reference 0x10000000, this run 0x20000000"));
    run = sample_header();
    run.deterministic = false;
    CHECK(header_difference(sample_header(), run) ==
          std::optional<std::string>("mode: reference deterministic, this run normal"));
    // Another build of the hybrid host can leave different residue (spec M4b-R6: its host functions' result registers):
    // not comparable.
    run = sample_header();
    run.host_sha1 = "0000000000000000000000000000000000000000";
    CHECK(header_difference(sample_header(), run) ==
          std::optional<std::string>("host-sha1: reference fedcba9876543210fedcba9876543210fedcba98, this run "
                                     "0000000000000000000000000000000000000000"));
    // The other host is what the cross-host compare checks (spec M14-D10): its build is not compared.
    run.host = HostKind::Native;
    CHECK_FALSE(header_difference(sample_header(), run).has_value());
    // Nor between two native builds (Windows and Linux, or the Vita): the native host's own code leaves nothing that
    // depends on its build.
    LockstepHeader native = sample_header();
    native.host = HostKind::Native;
    CHECK_FALSE(header_difference(native, run).has_value());
    run.zcache_warm = false;
    CHECK(header_difference(sample_header(), run) == std::optional<std::string>("zcache: reference warm, this run cold"));
}

TEST_CASE("a header without the host-sha1 field is refused, and the running executable has a build id") {
    std::string err;
    CHECK_FALSE(parse_header("# jsrf-lockstep 3",
                             "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode deterministic "
                             "epoch 2001-11-15T00:00:00Z zcache warm host hybrid",
                             err));
    CHECK(err.rfind("line 2: ", 0) == 0);
    CHECK_FALSE(parse_header("# jsrf-lockstep 3",
                             "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode deterministic "
                             "epoch 2001-11-15T00:00:00Z zcache warm host hybrid host-sha1 short",
                             err));
    // The id is the SHA-1 of the executable file that is running (here the test program): 40 hex digits, stable.
    std::string build_error;
    const std::string id = host_build_sha1(build_error);
    REQUIRE_MESSAGE(id.size() == 40, build_error);
    CHECK(id.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(host_build_sha1(build_error) == id);
}

TEST_CASE("sha1_hex is SHA-1 in lower-case hex") {
    const std::string abc = "abc";
    CHECK(sha1_hex(std::vector<uint8_t>(abc.begin(), abc.end())) == "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST_CASE("frame lines read back, and an incomplete last line is ignored (plan ruling R15)") {
    const std::string line = format_frame(frame(1, 0, 0x0123456789abcdefull, 0x9ca066f1a4ab2eeaull, 2));
    CHECK(line == "frame 1 tick 0 game_globals=0123456789abcdef game_object=9ca066f1a4ab2eea heap=0000000000000002\n");
    const std::string text = format_header(sample_header()) + line + format_frame(frame(2, 1, 3, 4, 5)) + "frame 3 ti";
    std::string err;
    const std::optional<HashLog> log = parse_hash_log(text, err);
    REQUIRE_MESSAGE(log, err);
    REQUIRE(log->frames.size() == 2);
    CHECK(log->frames[1].frame == 2);
    CHECK(log->frames[1].tick == 1);
    CHECK(log->frames[1].hashes[2].region == "heap");
    CHECK(log->frames[1].hashes[2].hash == 5);
    CHECK_FALSE(parse_hash_log(format_header(sample_header()) + "frame x\n" + line, err));
    CHECK(err.rfind("line 3: ", 0) == 0);
}

TEST_CASE("the comparer reports the first differing frame with every differing region (spec §4.3)") {
    // Every reference frame has hashes of its own, so a comparer that looked up frame n-1 or n+1 would fail.
    HashComparer comparer({frame(1, 0, 10, 11, 12), frame(2, 1, 20, 21, 22), frame(3, 2, 30, 31, 32)});
    CHECK_FALSE(comparer.check(frame(1, 0, 10, 11, 12)).divergence);
    const HashComparer::Verdict v = comparer.check(frame(2, 1, 9, 21, 8));
    CHECK(v.divergence == std::optional<std::string>("lockstep: diverged at frame 2 (tick 1) in game_globals, heap"));
    CHECK_FALSE(comparer.check(frame(3, 2, 30, 31, 32)).divergence);
}

TEST_CASE("past the reference's last frame nothing is compared, and that is said once (amendment A8)") {
    HashComparer comparer({frame(1, 0, 1, 2, 3)});
    HashComparer::Verdict v = comparer.check(frame(2, 1, 7, 7, 7));
    CHECK_FALSE(v.divergence);
    CHECK(v.note == std::optional<std::string>("lockstep: reference ends at frame 1; later frames are not compared"));
    v = comparer.check(frame(3, 2, 7, 7, 7));
    CHECK_FALSE(v.divergence);
    CHECK_FALSE(v.note);
}

TEST_CASE("parse_poke reads <addr>=<dword>@<frame> and refuses what cannot be poked (spec M4b-D11)") {
    std::string err;
    const std::optional<Poke> p = parse_poke("0x0022E58C=0x12345678@3000", err);
    REQUIRE_MESSAGE(p, err);
    CHECK(p->address == 0x0022E58C);
    CHECK(p->value == 0x12345678);
    CHECK(p->frame == 3000);
    CHECK_FALSE(parse_poke("0x0022E58D=0x1@5", err));    // not 4-byte aligned
    CHECK(err == "--poke: the address must be 4-byte aligned and inside the mapped XBE (0x00011000-0x00289000)");
    CHECK_FALSE(parse_poke("0x02000000=0x1@5", err));    // the arena, not the XBE
    CHECK_FALSE(parse_poke("0x0022E58C=1@5", err));      // values are hex with 0x
    CHECK(err == "--poke needs <address>=<dword>@<frame> or *<pointer>+<offset>=<dword>@<frame>, for example "
                 "0x0022E58C=0x12345678@3000");
    CHECK_FALSE(parse_poke("0x0022E58C=0x1@0", err));    // frames count from 1
}

TEST_CASE("parse_poke reads *<pointer>+<offset>=<dword>@<frame>: a dword behind a pointer the XBE holds") {
    std::string err;
    const std::optional<Poke> p = parse_poke("*0x0022FCE0+0x7F34=0x80000001@4800", err);
    REQUIRE_MESSAGE(p, err);
    CHECK(p->through_pointer);
    CHECK(p->address == 0x0022FCE0);   // where the pointer is
    CHECK(p->offset == 0x7F34);
    CHECK(p->value == 0x80000001);
    CHECK(p->frame == 4800);
    CHECK_FALSE(parse_poke("0x0022E58C=0x1@5", err)->through_pointer);
    CHECK_FALSE(parse_poke("*0x0022FCE0=0x1@5", err));          // no offset
    CHECK(err == "--poke needs <address>=<dword>@<frame> or *<pointer>+<offset>=<dword>@<frame>, for example "
                 "0x0022E58C=0x12345678@3000");
    CHECK_FALSE(parse_poke("*0x0022FCE0+0x7F35=0x1@5", err));   // the target would not be aligned
    CHECK(err == "--poke: the offset must be a multiple of 4");
    CHECK_FALSE(parse_poke("*0x02000000+0x4=0x1@5", err));      // the pointer itself must be in the XBE
    CHECK(err == "--poke: the address must be 4-byte aligned and inside the mapped XBE (0x00011000-0x00289000)");
}

TEST_CASE("the Z: cache is warm when a cache partition holds the marker and no copy is half done (plan ruling R14)") {
    const std::filesystem::path u = std::filesystem::temp_directory_path() / "jsrf_test_zcache";
    std::filesystem::remove_all(u);
    std::filesystem::create_directories(u / "cache" / "5");
    CHECK_FALSE(zcache_warm(u));
    const std::filesystem::path marker = u / "cache" / "5" / std::filesystem::path(kWarmCacheMarker);
    std::filesystem::create_directories(marker.parent_path());
    std::ofstream(marker) << "x";
    CHECK(zcache_warm(u));
    std::ofstream(u / "cache" / "5" / "Media" / "half.bin~") << "x";   // a copy in progress
    CHECK_FALSE(zcache_warm(u));
    std::filesystem::remove_all(u);
}

TEST_CASE("an unreadable Z: cache counts as cold, reports why, and never throws (task 7 fix round 1)") {
    const std::filesystem::path u = std::filesystem::temp_directory_path() / "jsrf_test_zcache_io";
    std::filesystem::remove_all(u);
    std::filesystem::create_directories(u);
    std::string io_error;
    // No cache folder at all: cold, and that is not an error.
    CHECK_FALSE(zcache_warm(u, &io_error));
    CHECK(io_error.empty());
    // A cache that is a file, not a folder: cold, no exception.
    std::ofstream(u / "cache") << "x";
    CHECK_FALSE(zcache_warm(u, &io_error));
    CHECK_FALSE(io_error.empty());
    std::filesystem::remove_all(u);
}
