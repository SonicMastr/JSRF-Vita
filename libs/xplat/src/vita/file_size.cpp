// Why this is per-OS: SDL3 cannot change a file's length, and has no notion of name case. SDL3 opens files on the
// Vita through the C library (external/SDL/src/io/SDL_iostream.c, its stdio path), and VitaSDK's newlib implements
// ftruncate. The Vita's file systems (exFAT on ux0:) look names up without regard to case, so xplat_resolve_case only
// has to copy the path, as on Windows.
#include <unistd.h>

#include <cstdio>
#include <cstring>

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

extern "C" int xplat_resolve_case(const char* path, char* out, size_t out_size) {
    const size_t n = std::strlen(path);
    if (n + 1 > out_size) return 0;
    std::memcpy(out, path, n + 1);
    return 1;
}

extern "C" int xplat_is_link(const char*) {
    return 0;   // the Vita's file systems have no links
}
