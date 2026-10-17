// Shared by the M17 device and display shim tests (plan Tasks 26 and 27): a Device built through the real
// create_device() against the recording shim, and the helpers that read what the shim recorded.
#pragma once

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "gxm/m17/geometry_plan.h"
#include "gxm/m17/slot_ring.h"
#include "gxm/m17/statistics.h"
#include "gxm/m17/vita/device_vita.h"
#include "gxm/m17/vita/display_vita.h"
#include "gxm/m17/vita/target_sizes.h"
#include "gxm_shim.h"
#include "gxm_test.h"

namespace m17test {

namespace m17 = rhi::gxm::m17;
namespace vita = rhi::gxm::m17::vita;

// What the SDK asks before a patched program is released (graphics guide 4.6 and 11.3): the GPU is done with it
// (finish_device, the renderer's own call) and it is no longer set on the context (NULL programs).
inline void retire_programs(vita::Device& device) {
    if (!device.context) return;
    vita::finish_device(device);
    sceGxmSetVertexProgram(device.context, nullptr);
    sceGxmSetFragmentProgram(device.context, nullptr);
}

// A device under test. The destructor destroys it (safe after destroy_device or a failed create), so a test that fails
// a require() does not leak shim state into the next test (every test starts with shim_reset anyway).
struct DeviceFixture {
    vita::Device device;
    vita::DeviceOptions options;
    std::vector<std::string> log;
    std::string err;
    rhi::gxm::m17::BackendStats stats;   // what the present reports into (the one scenes-per-frame overflow counter)

    DeviceFixture() {
        shim_reset();
        options.razor = false;
        options.log = [this](const std::string& line) { log.push_back(line); };
    }
    ~DeviceFixture() { vita::destroy_device(device); }
    DeviceFixture(const DeviceFixture&) = delete;
    DeviceFixture& operator=(const DeviceFixture&) = delete;

    bool create() { return vita::create_device(device, options, err); }
    void create_ok() { require(create(), "create_device: " + err); }
};

inline void require_clean() {
    const std::vector<std::string> violations = shim_violations();
    std::string text;
    for (const std::string& violation : violations) text += "\n  " + violation;
    require(violations.empty(), "the shim recorded violations:" + text);
}

// A copy of the struct a call received through argument `arg`.
template <typename T>
T blob_as(const GxmCall& call, size_t arg) {
    const GxmBlob* blob = shim_blob(call, arg);
    require(blob != nullptr && blob->bytes.size() >= sizeof(T), call.name + ": no blob for argument " + std::to_string(arg));
    T value;
    std::memcpy(&value, blob->bytes.data(), sizeof(T));
    return value;
}

inline uint64_t pointer_bits(const void* pointer) { return reinterpret_cast<uint64_t>(pointer); }

// Indices of every call named `name`, in order.
inline std::vector<size_t> find_all(const char* name) {
    std::vector<size_t> found;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = 0; i < calls.size(); ++i)
        if (calls[i].name == name) found.push_back(i);
    return found;
}

}  // namespace m17test
