#include "pacing/game_tick.h"

#include <xmem/guest.h>

#include "pacing/draw_tick.h"

namespace host::pacing {

std::optional<uint32_t> read_game_tick() {
    // volatile: the game thread writes both words; each read must happen here, once, as written.
    const uint32_t game = *xmem::host<const volatile uint32_t>(kGameObjectPointer);
    if (game == 0) return std::nullopt;
    return *xmem::host<const volatile uint32_t>(game + kGameTickOffset);
}

}  // namespace host::pacing
