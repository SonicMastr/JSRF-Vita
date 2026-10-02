#include "runtime/host_runtime.h"

#include <utility>

namespace host::runtime {

HostRuntime& HostRuntime::create() {
    // Never deleted on purpose; see the declaration.
    return *new HostRuntime();
}

void HostRuntime::create_kernel(xkrnl::Config config, xkrnl::HostHooks hooks) {
    kernel_ = std::make_unique<xkrnl::Kernel>(std::move(config), hooks);
}

bool HostRuntime::load_xbe(std::vector<uint8_t> file, std::string& err) {
    file_ = std::move(file);
    // image_.file is a span over file_, so file_ must not change after this parse.
    image_ = xbe::Image{};
    header_copy_.clear();
    if (!xbe::parse(file_, image_, err)) {
        image_ = xbe::Image{};
        return false;
    }
    // The headers are mapped at the base address, so virtual address base + k is file offset k, and
    // parse() has already checked that size_of_headers fits inside the file.
    header_copy_.assign(file_.begin(), file_.begin() + image_.size_of_headers);
    return true;
}

}  // namespace host::runtime
