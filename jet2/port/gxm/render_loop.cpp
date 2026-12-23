#include "render_loop.h"

#include "gxm_calls.h"

namespace jet2::gxm {

Turn render_turn(Player& player, GxmSink& sink) {
    if (player.step()) return Turn::Played;
    return sink.report_finished_frames() ? Turn::Nap : Turn::Sleep;
}

void render_loop(Player& player, Ring& ring, GxmSink& sink, void (*nap)(void* context), void* nap_context,
                 const std::atomic<bool>* halt) {
    while (!player.stopped() && !(halt != nullptr && halt->load(std::memory_order_acquire))) {
        const Turn turn = render_turn(player, sink);
        if (turn == Turn::Played) continue;
        const uint64_t start = calls::now_us();
        if (turn == Turn::Nap)
            nap(nap_context);
        else
            ring.sleep(halt);
        sink.add_idle(calls::now_us() - start);
    }
}

}  // namespace jet2::gxm
