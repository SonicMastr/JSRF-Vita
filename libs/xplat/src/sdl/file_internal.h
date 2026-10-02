#pragma once
// The definition of xplat_file, shared by the SDL3 file backend and the per-OS functions that need the stream
// (src/win32/file_size.cpp).
#include <SDL3/SDL.h>

struct xplat_file {
    SDL_IOStream* io = nullptr;
};
