#include "gles2/vita_compressed_upload.h"
#include <cstdlib>
#include <vector>

namespace {
void require(bool value) { if (!value) std::abort(); }
}

int main() {
    // A previous upload still writes the allocation the driver will replace.
    // The new upload's source must also remain alive until its write completes.
    bool pending = true, uploaded = false;
    std::vector<int> events;
    auto finish = [&] { events.push_back(1); pending = false; return 0; };
    auto upload = [&] { require(!pending); events.push_back(2); uploaded = true; pending = true; };
    require(rhi::gles2::upload_compressed_synchronously(finish, upload) == 0);
    require(uploaded && !pending && events == std::vector<int>({1, 2, 1}));

    // A failed initial drain must leave the allocation and arguments untouched.
    uploaded = false;
    require(rhi::gles2::upload_compressed_synchronously([] { return -17; }, [&] { uploaded = true; }) == -17);
    require(!uploaded);
    int drains = 0;
    require(rhi::gles2::upload_compressed_synchronously([&] { return ++drains == 1 ? 0 : -29; },
                                                      [&] { uploaded = true; }) == -29);
    require(uploaded && drains == 2);
}
