#include <cstdio>

#include "boot.h"
#include "cli.h"
#include "loader/address_space.h"

// Defined in reserve.asm; the linker places the array at VA 0x11000. The _end label is the byte after it.
extern "C" unsigned char jsrf_xbe_reservation[];
extern "C" unsigned char jsrf_xbe_reservation_end[];
// Defined in reserve.asm too: the .arena section, which holds the guest arena and the kernel-state slot (spec M14-D1).
extern "C" unsigned char jsrf_guest_block[];
extern "C" unsigned char jsrf_guest_block_end[];

#if defined(JSRF_HAVE_RECOMP)
// The generated translation of the user's XBE (game_recomp, spec M13-D1): registers its entry points and the XBE's
// SHA-1 with the runtime, for --recompiled.
namespace game::recomp::generated {
void register_translation();
}
#endif

int main(int argc, char** argv) {
    // Spec M4b-D2, D12, M14-D1: the guest arena and the kernel-state slot, both in jsrf.exe's own image.
    const host::ImageBlock image_block{jsrf_guest_block, jsrf_guest_block_end};
    const host::GuestArenaReservation arena = host::reserve_guest_arena(image_block);
    const host::KernelStateSlot state_slot = host::reserve_kernel_state_slot(image_block);
    host::protect_unused_image_block(image_block);
#if defined(JSRF_HAVE_RECOMP)
    game::recomp::generated::register_translation();
#endif
    std::string err;
    const auto opts = host::parse_cli(argc, argv, host::exe_dir(), err);
    if (!opts) {
        std::fprintf(stderr, "jsrf: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (opts->draw_thread != host::DrawThread::Off) {
        std::fprintf(stderr, "jsrf: --draw-thread is jsrf-native's (spec M19: it moves the draw phase of the translation)\n");
        return 2;
    }
    if (opts->split_updates) {
        std::fprintf(stderr, "jsrf: --split-updates is jsrf-native's (spec M25: it splits the native update walk)\n");
        return 2;
    }
    if (opts->d3d_front != host::D3dFront::Inline) {
        std::fprintf(stderr, "jsrf: --d3d-front is jsrf-native's (spec M26: it installs the D3D rows' front entries)\n");
        return 2;
    }
    if (!opts->replay_dir.empty()) {
        std::fprintf(stderr, "jsrf: --replay-dir is jsrf-native's (it replays recorded frames without loading the game)\n");
        return 2;
    }
    if (opts->check_layout) {
        // Spec M14-D1: the .arena section must hold the guest arena and the kernel-state slot after it (the
        // layout_check ctest). kImageBlockBytes is written in reserve.asm and guest_arena.h independently.
        const uintptr_t block_start = uintptr_t(jsrf_guest_block);
        const uintptr_t block_end = uintptr_t(jsrf_guest_block_end);
        if (block_end - block_start != host::kImageBlockBytes ||
            !host::image_block_covers(image_block, host::kGuestArenaBase,
                                      host::kKernelStateSlotBase + host::kKernelStateSlotBytes)) {
            std::fprintf(stderr,
                         "jsrf: layout check failed: the .arena section spans 0x%08X-0x%08X, which does not hold the "
                         "guest arena and the kernel state slot (0x%08X-0x%08X) or is not 0x%08X bytes\n",
                         unsigned(block_start), unsigned(block_end), unsigned(host::kGuestArenaBase),
                         unsigned(host::kKernelStateSlotBase + host::kKernelStateSlotBytes),
                         unsigned(host::kImageBlockBytes));
            return 1;
        }
        if (!host::loader::check_layout(jsrf_xbe_reservation, jsrf_xbe_reservation_end, err)) {
            std::fprintf(stderr, "jsrf: layout check failed: %s\n", err.c_str());
            return 1;
        }
        std::puts("layout OK");
        return 0;
    }
    return host::boot(*opts, arena, state_slot, jsrf_xbe_reservation, jsrf_xbe_reservation_end);
}
