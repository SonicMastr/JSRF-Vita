// Why this is per-OS: SDL3 cannot change a file's length, and has no notion of name case. SDL3 opens files on POSIX
// hosts through the C library (external/SDL/src/io/SDL_iostream.c, its stdio path), so the FILE's descriptor can be
// truncated. Linux file systems are case-sensitive while FATX (the Xbox's) is not, so xplat_resolve_case walks the
// path a component at a time and takes each name as the directory spells it.
#include <dirent.h>
#include <strings.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "sdl/file_internal.h"
#include "xplat/xplat.h"

extern "C" int xplat_file_set_size(xplat_file* f, uint64_t size) {
    auto* file = static_cast<FILE*>(
        SDL_GetPointerProperty(SDL_GetIOProperties(f->io), SDL_PROP_IOSTREAM_STDIO_FILE_POINTER, nullptr));
    if (!file) return 0;
    // Write out what the C library buffers first, so it cannot land past the new end afterwards. Every xplat read and
    // write seeks first, which drops SDL's own read-ahead (src/sdl/file.cpp).
    if (std::fflush(file) != 0) return 0;
    return ftruncate(fileno(file), off_t(size)) == 0 ? 1 : 0;
}

namespace {

// The entry of `directory` whose name equals `name` without regard to case, or `name` itself when there is none (a
// file about to be created keeps the case it was given).
std::string on_disk(const std::string& directory, const std::string& name) {
    DIR* dir = opendir(directory.empty() ? "/" : directory.c_str());
    if (!dir) return name;
    std::string found = name;
    while (const dirent* entry = readdir(dir)) {
        if (std::strcmp(entry->d_name, name.c_str()) == 0) {   // an exact match wins
            found = name;
            break;
        }
        if (strcasecmp(entry->d_name, name.c_str()) == 0) found = entry->d_name;
    }
    closedir(dir);
    return found;
}

}  // namespace

extern "C" int xplat_resolve_case(const char* path, char* out, size_t out_size) {
    std::string result;
    std::string rest = path;
    if (!rest.empty() && rest[0] == '/') {
        result = "/";
        rest.erase(0, 1);
    }
    while (!rest.empty()) {
        const size_t slash = rest.find('/');
        const std::string name = rest.substr(0, slash);
        rest = slash == std::string::npos ? std::string() : rest.substr(slash + 1);
        if (name.empty() || name == "." || name == "..") {
            result += name;
        } else {
            const std::string directory = result.empty() ? "." : (result == "/" ? "/" : result.substr(0, result.size() - 1));
            result += on_disk(directory, name);
        }
        if (slash != std::string::npos) result += '/';
    }
    if (result.size() + 1 > out_size) return 0;
    std::memcpy(out, result.c_str(), result.size() + 1);
    return 1;
}
