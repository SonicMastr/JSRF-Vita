#pragma once
// The libgxm texture of a stored texture. The sampler state (filters, address modes, LOD bias) is the draw's: set it on
// a copy of this struct before sceGxmSetFragmentTexture, which copies the control words (Graphics guide 4.10).
#include <psp2/gxm.h>

#include <string>

#include "textures_convert.h"

namespace jet2gxm {

SceGxmTextureFormat gxm_texture_format(TexelFormat texel);
bool init_gxm_texture(SceGxmTexture& out, const TexturePlan& plan, const void* data, std::string& err);

}  // namespace jet2gxm
