// Off the PS Vita there is no libgxm, so the native GXM renderer (vita/renderer_vita.cpp) does not exist. The host's
// --renderer gxm is refused on the command line there (host_common/cli.cpp), so this is only the link-time answer for
// a host that names create_gxm_renderer anyway.
#include <rhi/gxm_renderer.h>

namespace rhi {

std::unique_ptr<Backend> create_gxm_renderer(xplat_window*, const GpuOptions&, std::string& err) {
    err = "the gxm renderer needs the PS Vita (libgxm)";
    return nullptr;
}

}  // namespace rhi
