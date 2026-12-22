// Stand-in for character skins (host/skins.cpp): none. Skins come from a mods/ folder of the PC launcher and from other
// players online, and this port has neither.
#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include "gpu.h"

// host/textures.cpp:590: the picture a texture is replaced by; -1, the game's own.
int HostSkinPictureOf(const uint8_t *, size_t, unsigned, unsigned, unsigned) { return -1; }
// host/textures.cpp:601: only asked for a picture found above.
gpu::Texture * HostSkinTexture(int) { return nullptr; }

extern "C" {
// src/JSRF/Player/NetGhost.cpp:424/453: whose skin is being drawn.
void HostSkinOwner(int) {}
// NetGhost.cpp:763: the model to draw a ghost with; the character itself.
UINT HostNetModelId(int, int character) { return (UINT)character; }
// NetGhost.cpp:552/562: references to a loaded skin model.
void HostNetModelHeld(UINT) {}
void HostNetModelFreed(UINT) {}
}
