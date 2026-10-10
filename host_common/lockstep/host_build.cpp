// The build's identity in the hash log header (header.h, spec M4b-R6).
#include <filesystem>
#include <fstream>
#include <array>
#include "xkrnl/sha1.h"

#include "lockstep/header.h"
#include "platform.h"

namespace host::lockstep {

std::string stream_sha1(std::istream& input, std::string& err) {
    err.clear();
    auto state = xkrnl::sha1_initial_state();
    // The symbol-bearing Razor SELF is much larger than its compressed VPK
    // executable. Bounded reads preserve the digest within M15's fixed heap.
    std::array<char, 16384> buffer;
    do {
        input.read(buffer.data(), std::streamsize(buffer.size()));
        xkrnl::sha1_update(state, buffer.data(), size_t(input.gcount()));
        if (input.bad() || (input.fail() && !input.eof())) {
            err = "cannot read the running executable";
            return {};
        }
    } while (!input.eof());
    uint8_t digest[20];
    xkrnl::sha1_finish(state, digest);
    constexpr char hex[] = "0123456789abcdef";
    std::string text;
    text.reserve(40);
    for (const uint8_t byte : digest) {
        text += hex[byte >> 4];
        text += hex[byte & 15];
    }
    return text;
}

std::string host_build_sha1(std::string& err) {
    const std::filesystem::path path = platform::executable_path();
    if (path.empty()) {
        err = "cannot find the running executable";
        return {};
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot read the running executable";
        return {};
    }
    return stream_sha1(in, err);
}

}  // namespace host::lockstep
