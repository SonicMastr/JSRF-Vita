// The device layer's own state arrays and index data (spec M30-D4): the header the build forces into its files renames
// D3D__RenderState, D3D__TextureState and D3D__IndexData to these, and the engine brings them what the game wrote.
#include "device_layer.h"

extern "C" {

uint32_t jet2dev_RenderState[146];
uint32_t jet2dev_TextureState[4][32];
uint32_t* jet2dev_IndexData;

}  // extern "C"
