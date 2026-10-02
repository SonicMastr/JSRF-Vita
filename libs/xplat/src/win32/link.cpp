// Why this is per-OS: SDL3 has no call that describes a link itself. SDL_GetPathInfo (behind xplat_stat) calls stat()
// on POSIX, which follows a link. On Windows it calls GetFileAttributesExW (SDL_sysfsops.c), which returns the link's
// own attributes and does not look at FILE_ATTRIBUTE_REPARSE_POINT, so a directory link is reported as a directory
// (a file symlink as a file, with the link's own size and times). Either way a link to a directory looks like one.
#include <windows.h>

#include <string>

#include "xplat/xplat.h"

extern "C" int xplat_is_link(const char* path) {
    // Paths are UTF-8; the wide API is the one that handles every name.
    const int length = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (length <= 0) return 0;
    std::wstring wide(size_t(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide.data(), length) <= 0) return 0;
    // GetFileAttributesW looks at the path itself and does not follow a link. Symbolic links and junctions are
    // reparse points; any other reparse point (a cloud placeholder, say) is treated as a link too, because a walker
    // that skips it is safe and one that enters it may not be.
    const DWORD attributes = GetFileAttributesW(wide.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return 0;
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ? 1 : 0;
}
