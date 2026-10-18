#pragma once
// The game's tick counter for host-side measurement (spec M18-D0, D10): game+0x87E0, the ticks the main-loop turn
// 0x00013A80 has finished (incremented at 0x00013F68, after Present's call), where game is *(0x0022FCE0)
// (draw_tick.h's kGameObjectPointer and kGameTickOffset). The pacing line's ", tick <k>" and the tick windows of the
// census and the scene signature read it.
#include <cstdint>
#include <optional>

namespace host::pacing {

// Reads the counter from any thread, without a lock: two aligned 32-bit guest reads, which no other host code writes
// and which change nothing the game can see, so deterministic runs stay byte-identical. The value may be one tick
// stale on another thread. nullopt while the game object does not exist (*(0x0022FCE0) is 0 until the game makes it).
std::optional<uint32_t> read_game_tick();

}  // namespace host::pacing
