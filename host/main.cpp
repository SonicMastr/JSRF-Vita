#include <cstdio>

#include "boot.h"
#include "cli.h"
#include "loader/address_space.h"

// Defined in reserve.asm; the linker places the array at VA 0x11000. The _end label is the byte after it.
extern "C" unsigned char jsrf_xbe_reservation[];
extern "C" unsigned char jsrf_xbe_reservation_end[];

int main(int argc, char** argv) {
    // Spec M4b-D2: before anything else can map memory, so the fixed range is still free.
    const host::GuestArenaReservation arena = host::reserve_guest_arena();
    std::string err;
    const auto opts = host::parse_cli(argc, argv, host::exe_dir(), err);
    if (!opts) {
        std::fprintf(stderr, "jsrf: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (opts->check_layout) {
        if (!host::loader::check_layout(jsrf_xbe_reservation, jsrf_xbe_reservation_end, err)) {
            std::fprintf(stderr, "jsrf: layout check failed: %s\n", err.c_str());
            return 1;
        }
        std::puts("layout OK");
        return 0;
    }
    return host::boot(*opts, arena, jsrf_xbe_reservation, jsrf_xbe_reservation_end);
}
