// Why this is per-OS: SDL3 has no call that describes a link itself. SDL_GetPathInfo (behind xplat_stat) follows a
// link, as POSIX stat() does; lstat() describes the link itself.
#include <sys/stat.h>

#include "xplat/xplat.h"

extern "C" int xplat_is_link(const char* path) {
    struct stat info;
    if (lstat(path, &info) != 0) return 0;
    return S_ISLNK(info.st_mode) ? 1 : 0;
}
