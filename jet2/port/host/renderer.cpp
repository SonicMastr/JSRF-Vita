// The renderer the run uses, made where host/device.cpp makes its Vulkan device (edits.HOST_EDITS):
//   --renderer null   counts what the game asks for and draws nothing (gxm/null_device_vita.cpp), the default
//   --renderer gxm    libgxm (gxm/gpu_gxm_vita.cpp), with the shader bank of --bank
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu.h"
#include "host.h"

namespace gpu {
Device * CreateNull(SDL_Window *, UINT, UINT);        // gxm/null_device_vita.cpp
Device * CreateGxmDevice(SDL_Window *, UINT, UINT);   // gxm/gpu_gxm_vita.cpp
}

gpu::Device * jet2_create_renderer(SDL_Window * window, UINT width, UINT height) {
	const char * renderer = getenv("JET2_RENDERER");
	if (!renderer || strcmp(renderer, "gxm")) return gpu::CreateNull(window, width, height);
	const char * bank = getenv("JET2_BANK");
	if (!bank) bank = "ux0:data/jsrf/bank.jet2gxm";
	FILE * file = fopen(bank, "rb");
	if (!file)
		HostFatal("--renderer gxm needs the shader bank at %s (tools/jet2shaders/build_bank.py makes it on the PC; "
		          "--bank names another place)", bank);
	fclose(file);
	gpu::Device * device = gpu::CreateGxmDevice(window, width, height);
	if (!device) HostFatal("the GXM renderer did not start: the lines above say why");
	return device;
}
