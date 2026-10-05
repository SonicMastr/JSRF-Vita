#include "lockstep/header.h"

#include <xkrnl/functions.h>

#include <cstdio>
#include <sstream>

#include "symbols/csv.h"

namespace host::lockstep {
namespace {

std::string mode_name(bool deterministic) {
    return deterministic ? "deterministic" : "normal";
}

std::string cache_name(bool warm) {
    return warm ? "warm" : "cold";
}

}  // namespace

std::string format_header(const LockstepHeader& h) {
    return "# jsrf-lockstep 2\n# xbe-sha1 " + h.xbe_sha1 + " arena " + symbols::hex8(h.arena_base) + " mode " +
           mode_name(h.deterministic) + " epoch " + h.epoch + " zcache " + cache_name(h.zcache_warm) + " host-sha1 " +
           h.host_sha1 + "\n";
}

std::optional<LockstepHeader> parse_header(std::string_view first, std::string_view second, std::string& err) {
    if (first != "# jsrf-lockstep 2") {
        err = "line 1: expected '# jsrf-lockstep 2'";
        return std::nullopt;
    }
    std::istringstream in{std::string(second)};
    std::string hash, k_sha, sha, k_arena, arena, k_mode, mode, k_epoch, epoch, k_cache, cache, k_host, host;
    in >> hash >> k_sha >> sha >> k_arena >> arena >> k_mode >> mode >> k_epoch >> epoch >> k_cache >> cache >> k_host >>
        host;
    const bool shaped = hash == "#" && k_sha == "xbe-sha1" && sha.size() == 40 && k_arena == "arena" &&
                        arena.size() == 10 && arena.rfind("0x", 0) == 0 && k_mode == "mode" &&
                        (mode == "deterministic" || mode == "normal") && k_epoch == "epoch" && !epoch.empty() &&
                        k_cache == "zcache" && (cache == "warm" || cache == "cold") && k_host == "host-sha1" &&
                        host.size() == 40;
    if (!shaped) {
        err = "line 2: expected '# xbe-sha1 <40 hex> arena 0x<8 hex> mode deterministic|normal epoch <time> zcache "
              "warm|cold host-sha1 <40 hex>'";
        return std::nullopt;
    }
    // The arena is "0x" and exactly 8 hex digits; stoul would accept a sign, spaces or trailing junk.
    if (arena.find_first_not_of("0123456789abcdefABCDEF", 2) != std::string::npos) {
        err = "line 2: the arena must be 0x followed by 8 hex digits";
        return std::nullopt;
    }
    LockstepHeader h;
    h.xbe_sha1 = sha;
    h.arena_base = uint32_t(std::stoul(arena, nullptr, 16));
    h.deterministic = mode == "deterministic";
    h.epoch = epoch;
    h.zcache_warm = cache == "warm";
    h.host_sha1 = host;
    return h;
}

std::optional<std::string> header_difference(const LockstepHeader& reference, const LockstepHeader& run) {
    const struct {
        const char* field;
        std::string a, b;
    } fields[] = {
        {"xbe-sha1", reference.xbe_sha1, run.xbe_sha1},
        {"arena", symbols::hex8(reference.arena_base), symbols::hex8(run.arena_base)},   // pre-flight P18
        {"mode", mode_name(reference.deterministic), mode_name(run.deterministic)},
        {"epoch", reference.epoch, run.epoch},
        {"zcache", cache_name(reference.zcache_warm), cache_name(run.zcache_warm)},
        {"host-sha1", reference.host_sha1, run.host_sha1},   // spec M4b-R6
    };
    for (const auto& f : fields) {
        if (f.a != f.b) return std::string(f.field) + ": reference " + f.a + ", this run " + f.b;
    }
    return std::nullopt;
}

std::string sha1_hex(const std::vector<uint8_t>& bytes) {
    uint8_t context[116];   // the XDK's A_SHA_CTX (src/xc_sha1.cpp)
    uint8_t digest[20];
    xkrnl::XcSHAInit(context);
    xkrnl::XcSHAUpdate(context, const_cast<uint8_t*>(bytes.data()), xkrnl::ULONG(bytes.size()));
    xkrnl::XcSHAFinal(context, digest);
    std::string text;
    char two[3];
    for (uint8_t b : digest) {
        std::snprintf(two, sizeof two, "%02x", b);
        text += two;
    }
    return text;
}

}  // namespace host::lockstep
