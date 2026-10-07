#include "sdl/host_path.h"

#include "common/vita_path.h"

namespace xplat_sdl {

std::string host_path(const char* path) {
#if defined(__vita__)   // VitaSDK's compiler defines it
    return xplat::vita_path(path);
#else
    return path;
#endif
}

}  // namespace xplat_sdl
