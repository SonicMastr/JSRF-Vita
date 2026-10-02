// Why this is per-OS: SDL3's path functions follow links, so they cannot tell a link from the thing it points to.
// POSIX stat() follows symbolic links; lstat() describes the link itself.
#include <sys/stat.h>

#include "xplat/xplat.h"

extern "C" int xplat_is_link(const char* path) {
    struct stat info;
    if (lstat(path, &info) != 0) return 0;
    return S_ISLNK(info.st_mode) ? 1 : 0;
}
