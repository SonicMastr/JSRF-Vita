// Whether the shader bank has the program of a source. One it lacks draws with a built-in fallback (programs.h), which
// does something else, so a shortcut that replaces the game's own draws with a program of ours asks first.
#pragma once

#include <string>

#include "objects.h"

namespace jet2::gxm {

// `device` is a GxmDevice (its shaders are objects.h's). The source is asked for as a vertex program without
// attributes, or as a pixel program; a miss goes to the miss file as any other does.
inline bool bank_holds(gpu::Device& device, gpu::Stage stage, const std::string& source) {
    const gpu::Shader* shader = device.CreateShader(stage, source, 0);
    return shader && !shader->ref.fallback;
}

}  // namespace jet2::gxm
