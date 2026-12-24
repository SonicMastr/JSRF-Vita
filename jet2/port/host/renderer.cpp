// The renderer the run uses, made where host/device.cpp makes its Vulkan device (edits.HOST_EDITS):
//   --renderer null   counts what the game asks for and draws nothing (gxm/null_device_vita.cpp), the default
//   --renderer gxm    libgxm (gxm/gpu_gxm_vita.cpp), with the shader bank of --bank
// With --env JET2_DIGEST=<first tick>-<last tick> either is put behind the frame digest (jet2/port/digest).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../calls/device_side.h"
#include "../device/boost_shader.h"
#include "../digest/digest_device.h"
#include "../gxm/bank_holds.h"
#include "gpu.h"
#include "host.h"

namespace gpu {
Device * CreateNull(SDL_Window *, UINT, UINT);        // gxm/null_device_vita.cpp
Device * CreateGxmDevice(SDL_Window *, UINT, UINT);   // gxm/gpu_gxm_vita.cpp
}

// JET2_DIGEST=<first>-<last>: the renderer behind the device that logs a hash of each frame of those ticks.
static gpu::Device * with_digest(gpu::Device * device) {
	const char * text = getenv("JET2_DIGEST");
	if (!text) return device;
	jet2::digest::Window window;
	if (!jet2::digest::parse_window(text, window))
		HostFatal("JET2_DIGEST is <first tick>-<last tick>, not \"%s\"", text);
	// JET2_DIGEST_DETAIL=<draws>: the first frame of the window with at least that many draws, draw by draw
	const char * detail = getenv("JET2_DIGEST_DETAIL");
	unsigned detail_draws = detail ? (unsigned)strtoul(detail, nullptr, 10) : 0;
	HostLog("digest: ticks %lu to %lu%s", window.first, window.last, detail_draws ? ", one frame in detail" : "");
	// the ticks of the frame being drawn: the game thread may be at the next one's (spec M30-D19)
	return jet2::digest::wrap(device, window, [] { return jet2_calls_ticks(); },
	                          [](const std::string & line) { HostLog("%s", line.c_str()); }, detail_draws);
}

gpu::Device * jet2_create_renderer(SDL_Window * window, UINT width, UINT height) {
	const char * renderer = getenv("JET2_RENDERER");
	if (!renderer || strcmp(renderer, "gxm")) return with_digest(gpu::CreateNull(window, width, height));
	const char * bank = getenv("JET2_BANK");
	if (!bank) bank = "ux0:data/jsrf/bank.jet2gxm";
	FILE * file = fopen(bank, "rb");
	if (!file)
		HostFatal("--renderer gxm needs the shader bank at %s (tools/jet2shaders/build_bank.py makes it on the PC; "
		          "--bank names another place)", bank);
	fclose(file);
	gpu::Device * device = gpu::CreateGxmDevice(window, width, height);
	if (!device) HostFatal("the GXM renderer did not start: the lines above say why");
	// The boost's one draw needs the port's own programs, which a bank built for another version lacks. Asked before
	// the digest is in front, so that it numbers the game's shaders as before; both, so that both are in the miss file.
	const bool vertex = jet2::gxm::bank_holds(*device, gpu::STAGE_VERTEX, jet2::device::kBoostPictureVertex);
	const bool pixel = jet2::gxm::bank_holds(*device, gpu::STAGE_PIXEL, jet2::device::kBoostPicturePixel);
	jet2_calls_boost_programs(vertex && pixel);
	return with_digest(device);
}
