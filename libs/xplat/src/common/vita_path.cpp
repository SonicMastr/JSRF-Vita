#include "common/vita_path.h"

#include <cctype>
#include <filesystem>

namespace xplat {
namespace {

// Whether `path` starts with a device name: one or more letters or digits, then ':' (before any '/').
bool has_device(std::string_view path) {
    size_t i = 0;
    while (i < path.size() && std::isalnum(static_cast<unsigned char>(path[i]))) ++i;
    return i > 0 && i < path.size() && path[i] == ':';
}

}  // namespace

std::string vita_path(std::string_view path) {
    std::string slashed(path);
    for (char& c : slashed)
        if (c == '\\') c = '/';
    if (has_device(slashed)) return slashed;
    size_t start = 0;
    while (start < slashed.size() && slashed[start] == '/') ++start;   // "/Media" is the game folder's Media
    return std::string(kVitaDataRoot) + slashed.substr(start);
}

std::string vita_path_identity(std::string_view path) {
    const std::string mapped = vita_path(path);
    const size_t colon = mapped.find(':'); // vita_path always supplies a device.
    std::string tail = mapped.substr(colon + 1);
    if (tail.empty() || tail.front() != '/') tail.insert(tail.begin(), '/');
    std::string identity = mapped.substr(0, colon + 1) +
                           std::filesystem::path(tail).lexically_normal().generic_string();
    for (char& c : identity) c = char(std::tolower(static_cast<unsigned char>(c)));
    return identity;
}

}  // namespace xplat
