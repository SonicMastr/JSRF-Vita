// What the ring's tests share: a wake signal that counts, and records with a checkable payload.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include "ring.h"
#include "wake.h"

namespace ring_test {

// A CvWakeSignal that counts its posts and the waits begun, so a test can see the batching.
class CountingSignal : public jet2::gxm::WakeSignal {
public:
    void post() override {
        posts.fetch_add(1);
        inner_.post();
    }
    void wait() override {
        waits.fetch_add(1);
        inner_.wait();
    }
    std::atomic<uint32_t> posts{0};
    std::atomic<uint32_t> waits{0};

private:
    jet2::gxm::CvWakeSignal inner_;
};

// Writes a record of `bytes` bytes (header included) whose payload words are all derived from `number`.
inline void write_record(jet2::gxm::Ring& ring, uint32_t number, uint32_t bytes) {
    auto* at = static_cast<uint8_t*>(ring.reserve(bytes));
    const jet2::gxm::RecordHeader header{static_cast<uint16_t>(1 + number % 7), static_cast<uint16_t>(bytes)};
    std::memcpy(at, &header, sizeof header);
    for (uint32_t i = sizeof header; i < bytes; i += 4) {
        const uint32_t word = number * 2654435761u + i;
        std::memcpy(at + i, &word, 4);
    }
    ring.commit();
}

// True when the record is the one write_record(number, bytes) wrote.
inline bool record_is(const jet2::gxm::RecordHeader* record, uint32_t number, uint32_t bytes) {
    if (record->type != 1 + number % 7 || record->size != bytes) return false;
    const auto* at = reinterpret_cast<const uint8_t*>(record);
    for (uint32_t i = sizeof *record; i < bytes; i += 4) {
        uint32_t word;
        std::memcpy(&word, at + i, 4);
        if (word != number * 2654435761u + i) return false;
    }
    return true;
}

// Waits up to two seconds for `condition` to hold.
template <class Condition>
bool eventually(Condition condition) {
    for (int i = 0; i < 2000; i++) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return condition();
}

// Long enough for a thread that could run on to have done so.
inline void settle() { std::this_thread::sleep_for(std::chrono::milliseconds(50)); }

}  // namespace ring_test
