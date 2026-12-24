// What the engine's tests share: the engine started over the fake device layer and game, and the structures the calls
// take.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "../../profile/ab_switch.h"
#include "device_layer.h"
#include "device_side.h"
#include "doctest.h"
#include "engine.h"
#include "entry_points.h"
#include "fake_device_layer.h"
#include "game_side.h"
#include "state_names.h"   // the tests write the state arrays as the game does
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

// Sets a variable of the environment while it lives.
class Environment {
public:
    Environment(const char* name, const char* value) : name_(name) { setenv(name, value, 1); }
    ~Environment() { unsetenv(name_); }
    Environment(const Environment&) = delete;
    Environment& operator=(const Environment&) = delete;

private:
    const char* name_;
};

// A switch of the program as given while this lives, and as the environment has it after.
class Switched {
public:
    Switched(const char* name, const char* value) : name_(name) {
        setenv(name, value, 1);
        jet2::ab::start([](const char*) {});
    }
    ~Switched() {
        unsetenv(name_);
        jet2::ab::start([](const char*) {});
    }
    Switched(const Switched&) = delete;
    Switched& operator=(const Switched&) = delete;

private:
    const char* name_;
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

// Zeroed memory below 4 GB, so that a resource's 32-bit Data can name it (the Vita's pointers are 32 bits).
class LowMemory {
public:
    static constexpr size_t kBytes = 4096;
    LowMemory()
        : bytes_(static_cast<uint8_t*>(mmap(nullptr, kBytes, PROT_READ | PROT_WRITE,
                                            MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0))) {
        REQUIRE(bytes_ != MAP_FAILED);
    }
    ~LowMemory() { munmap(bytes_, kBytes); }
    LowMemory(const LowMemory&) = delete;
    LowMemory& operator=(const LowMemory&) = delete;
    uint8_t* bytes() const { return bytes_; }
    uint32_t address() const { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bytes_)); }
    // Every byte different from its neighbours and from the byte a page of vertices before.
    void number() const {
        for (size_t i = 0; i < kBytes; i++) bytes_[i] = static_cast<uint8_t>(i * 7 + i / 256 + 1);
    }

private:
    uint8_t* bytes_;
};

// Makes `call` while the device thread is held at its next draw: true when it returned without the device thread having
// to play anything. A call that waits is let through after two seconds, so that the test fails and does not hang. The
// device thread stays held when the call returned by itself.
template <class Call>
bool returns_while_held(Call call) {
    fake::hold_draws(true);
    std::atomic<bool> returned{false};
    bool let_through = false;
    std::thread guard([&] {
        if (!eventually([&] { return returned.load(); })) {
            let_through = true;
            fake::hold_draws(false);
        }
    });
    call();
    returned = true;
    guard.join();
    return !let_through;
}

// The device layer and the game thread's copy bound to these targets, as ResetSizes leaves them.
inline void bound_targets(Resource& colour, Resource& depth) {
    fake::set_bound_targets(&colour, &depth);
    jet2_calls_targets_bound(&colour, &depth);
}

// The stride of the vertices that make_dynamic() draws.
constexpr uint32_t kDynamicStride = 12;

// The game writes a vertex buffer, draws from it and writes it again: it is dynamic from then on, outside inline mode
// (spec M30-D13).
inline void make_dynamic(Resource& buffer) {
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);
    D3DDevice_SetStreamSource(0, &buffer, kDynamicStride);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);
}

}  // namespace test
