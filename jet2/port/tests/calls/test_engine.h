// What the engine's tests share: the engine started over the fake device layer and game, and the structures the calls
// take.
#pragma once

#include <stdint.h>

#include <chrono>
#include <thread>

#include "engine.h"
#include "fake_device_layer.h"
#include "test_platform.h"

namespace test {

// The engine started for one test and stopped after it. The clock is chosen before the start: the device thread reads it.
struct Engine {
    explicit Engine(jet2::calls::Mode mode = jet2::calls::Mode::Inline, bool fake_clock = false) {
        constexpr uint32_t ring_bytes = 4096;
        platform.fake_clock = fake_clock;
        fake::reset();
        jet2::calls::start(jet2::calls::Options{mode, ring_bytes}, &platform);
    }
    ~Engine() { jet2::calls::stop(); }
    Platform platform;
};

// An XResource: three 32-bit words, of which Data is the second (Jet2 host/xd3d.h).
struct Resource {
    uint32_t common, data, lock;
};

// An XMatrix.
struct Matrix {
    float m[16];
};

inline Matrix numbered_matrix(float first) {
    Matrix matrix;
    for (int i = 0; i < 16; i++) matrix.m[i] = first + static_cast<float>(i);
    return matrix;
}

inline void* pointer(uintptr_t value) { return reinterpret_cast<void*>(value); }

// Waits up to two seconds for `condition` to hold.
template <class Condition>
bool eventually(Condition condition) {
    for (int i = 0; i < 2000; i++) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return condition();
}

}  // namespace test
