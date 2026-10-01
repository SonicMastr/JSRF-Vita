#include <cstdio>

#include "cli.h"
#include "loader/address_space.h"

// Defined in reserve.asm; the linker places it at VA 0x11000.
extern "C" unsigned char jsrf_xbe_reservation[];

int main(int argc, char** argv) {
    std::string err;
    const auto opts = host::parse_cli(argc, argv, host::exe_dir(), err);
    if (!opts) {
        std::fprintf(stderr, "jsrf: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (opts->check_layout) {
        if (!host::loader::check_layout(jsrf_xbe_reservation, err)) {
            std::fprintf(stderr, "jsrf: layout check failed: %s\n", err.c_str());
            return 1;
        }
        std::puts("layout OK");
        return 0;
    }
    std::fputs("jsrf: boot not implemented yet\n", stderr);
    return 3;
}
