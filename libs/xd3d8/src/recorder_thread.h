#pragma once
// The D3D recorder thread (spec M18-D4.5 `thread` mode, D4.6): the back runs on a host thread of its own, reading the
// packets the front publishes into the ring channel, while the game thread goes on with tick N+1. Everything the two
// threads share is here: the ring and its handshake, the semaphores each sleeps on, and the back's message ring through
// which its warnings and retired vertex shaders come back to the front.
//
// The thread runs no guest code and reads no guest memory (its include fence, xd3d8_back), so it needs no guest stack,
// KPCR or TLS and stays outside deterministic mode's run token (spec M18-D4.7, D9).
#include <xd3d8_back/back_messages.h>
#include <xd3d8_back/back_recorder.h>
#include <xd3d8_back/handshake.h>
#include <xplat/xplat.h>

#include <cstddef>

#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

class RecorderThread {
public:
    // Starts the thread with `config`'s placement (the lowest on the Vita, 191), over a ring of `ring_bytes`, running
    // `back`'s packets. `back` logs through the message ring from now on. A thread that cannot be created stops the
    // process: `thread` mode has no back without it.
    RecorderThread(BackRecorder& back, size_t ring_bytes, const RecorderThreadConfig& config);
    // Stops and joins the thread after the back has run every published packet (the front waits for that first).
    ~RecorderThread();
    RecorderThread(const RecorderThread&) = delete;
    RecorderThread& operator=(const RecorderThread&) = delete;

    RingChannel& channel() { return channel_; }
    const RingChannel& channel() const { return channel_; }
    BackMessages& messages() { return messages_; }
    const BackMessages& messages() const { return messages_; }

private:
    static int main(void* arg);
    static void post(void* sem);
    static bool wait(void* sem, uint32_t timeout_us);

    BackRecorder& back_;
    xplat_semaphore* front_sem_;
    xplat_semaphore* back_sem_;
    RingChannel channel_;
    BackMessages messages_;
    bool may_spin_;
    xplat_thread* thread_ = nullptr;
};

}  // namespace xd3d8::detail
