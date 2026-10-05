// Why this is its own file: it needs <windows.h>, which must not share a translation unit with the kernel's headers
// (header.cpp includes xkrnl/functions.h for SHA-1).
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "lockstep/header.h"

namespace host::lockstep {

std::string host_build_sha1(std::string& err) {
    wchar_t path[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, path, DWORD(sizeof path / sizeof path[0]));
    if (length == 0 || length >= sizeof path / sizeof path[0]) {
        err = "cannot find the running executable";
        return {};
    }
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        err = "cannot read the running executable";
        return {};
    }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sha1_hex(bytes);
}

}  // namespace host::lockstep
