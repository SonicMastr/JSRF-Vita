// Why this is per-OS: SDL3 has no call that changes a file's length, and no notion of name case. Windows file
// systems look names up without regard to case, so xplat_resolve_case only has to copy the path here.
#include <windows.h>

#include <cstring>

#include "sdl/file_internal.h"
#include "xplat/xplat.h"

extern "C" int xplat_file_set_size(xplat_file* f, uint64_t size) {
    // SDL keeps the Win32 handle of the stream as a property.
    HANDLE h = static_cast<HANDLE>(
        SDL_GetPointerProperty(SDL_GetIOProperties(f->io), SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, nullptr));
    if (!h) return 0;
    // SDL buffers reads ahead, but every xplat read and write seeks first, which empties that buffer, so changing
    // the length underneath the stream is safe.
    LARGE_INTEGER position;
    position.QuadPart = LONGLONG(size);
    if (!SetFilePointerEx(h, position, nullptr, FILE_BEGIN)) return 0;
    return SetEndOfFile(h) ? 1 : 0;
}

extern "C" int xplat_resolve_case(const char* path, char* out, size_t out_size) {
    const size_t n = std::strlen(path);
    if (n + 1 > out_size) return 0;
    std::memcpy(out, path, n + 1);
    return 1;
}
