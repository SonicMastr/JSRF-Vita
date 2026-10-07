// xplat files on SDL3 (spec M2 §6). SDL streams have one position, so the positional calls seek first; seeking
// also discards SDL's read-ahead buffer, which src/win32/file_size.cpp relies on.
#include <SDL3/SDL.h>

#include "sdl/file_internal.h"
#include "sdl/host_path.h"
#include "xplat/xplat.h"

extern "C" xplat_file* xplat_file_open(const char* path, xplat_open_mode mode) {
    const char* sdl_mode = "rb";
    if (mode == XPLAT_OPEN_READ_WRITE) sdl_mode = "r+b";
    if (mode == XPLAT_CREATE_READ_WRITE) sdl_mode = "w+b";
    SDL_IOStream* io = SDL_IOFromFile(xplat_sdl::host_path(path).c_str(), sdl_mode);
    if (!io) return nullptr;
    return new xplat_file{io};
}

extern "C" int64_t xplat_file_read_at(xplat_file* f, uint64_t offset, void* buffer, size_t length) {
    if (SDL_SeekIO(f->io, Sint64(offset), SDL_IO_SEEK_SET) < 0) return -1;
    const size_t n = SDL_ReadIO(f->io, buffer, length);
    // A short read is either the end of the file (fine) or an error; only the stream status tells them apart.
    if (n < length && SDL_GetIOStatus(f->io) == SDL_IO_STATUS_ERROR) return -1;
    return int64_t(n);
}

extern "C" int64_t xplat_file_write_at(xplat_file* f, uint64_t offset, const void* buffer, size_t length) {
    if (SDL_SeekIO(f->io, Sint64(offset), SDL_IO_SEEK_SET) < 0) return -1;
    const size_t n = SDL_WriteIO(f->io, buffer, length);
    return n == length ? int64_t(n) : -1;
}

extern "C" int64_t xplat_file_size(xplat_file* f) {
    return SDL_GetIOSize(f->io);
}

extern "C" int xplat_file_flush(xplat_file* f) {
    return SDL_FlushIO(f->io) ? 1 : 0;
}

extern "C" void xplat_file_close(xplat_file* f) {
    SDL_CloseIO(f->io);
    delete f;
}

extern "C" int xplat_stat(const char* path, xplat_path_info* out) {
    *out = xplat_path_info{};
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(xplat_sdl::host_path(path).c_str(), &info) || info.type == SDL_PATHTYPE_NONE) {
        out->type = XPLAT_PATH_NONE;
        return 0;
    }
    out->type = info.type == SDL_PATHTYPE_DIRECTORY ? XPLAT_PATH_DIRECTORY : XPLAT_PATH_FILE;
    out->size = info.size;
    out->create_ns = info.create_time;
    out->modify_ns = info.modify_time;
    out->access_ns = info.access_time;
    return 1;
}

namespace {
struct ListContext {
    xplat_dir_fn fn;
    void* user;
};

SDL_EnumerationResult SDLCALL on_entry(void* userdata, const char* /*dirname*/, const char* fname) {
    auto* ctx = static_cast<ListContext*>(userdata);
    return ctx->fn(ctx->user, fname) ? SDL_ENUM_CONTINUE : SDL_ENUM_SUCCESS;
}
}  // namespace

extern "C" int xplat_list_dir(const char* path, xplat_dir_fn fn, void* user) {
    ListContext ctx{fn, user};
    return SDL_EnumerateDirectory(xplat_sdl::host_path(path).c_str(), &on_entry, &ctx) ? 1 : 0;
}

extern "C" int xplat_mkdir(const char* path) {
    return SDL_CreateDirectory(xplat_sdl::host_path(path).c_str()) ? 1 : 0;   // also creates missing parents
}

extern "C" int xplat_remove(const char* path) {
    return SDL_RemovePath(xplat_sdl::host_path(path).c_str()) ? 1 : 0;   // fails on a non-empty directory
}

extern "C" int xplat_rename(const char* from, const char* to) {
    // Replaces an existing file at `to`.
    return SDL_RenamePath(xplat_sdl::host_path(from).c_str(), xplat_sdl::host_path(to).c_str()) ? 1 : 0;
}
