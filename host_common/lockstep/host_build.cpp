// The build's identity in the hash log header (header.h, spec M4b-R6).
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "lockstep/header.h"
#include "platform.h"

namespace host::lockstep {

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
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sha1_hex(bytes);
}

}  // namespace host::lockstep
