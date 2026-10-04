#pragma once
// rhi: the render interface (umbrella spec §9.1, D5), here the subset milestone M3a needs (spec M3a §4.2): a frame
// is recorded as a FrameList on the game's thread, handed over through a FrameQueue, and executed by a Backend on
// the render thread (spec M3a-D2). M3b adds textures, buffers, programs, state and draws to the same command set.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

struct xplat_mutex;
struct xplat_cond;
struct xplat_window;

namespace rhi {

// What a pass clears when it begins. rgba is linear 0..1; z is the depth clear value and s the stencil value.
struct ClearOp {
    bool color = false;
    float rgba[4] = {0, 0, 0, 1};
    bool depth = false;
    float z = 1.0f;
    bool stencil = false;
    uint8_t s = 0;
};

// Where a pass draws. M3a only ever draws to the back buffer (the window's swapchain image).
enum class Target : uint8_t { Backbuffer };

enum class Command : uint8_t { BeginFrame, BeginPass, EndPass, Present };

// One frame's commands, in order. Arguments live in side vectors so the command list itself stays a flat sequence:
// the i-th BeginPass uses the i-th pass record.
class FrameList {
public:
    void begin_frame(uint64_t frame_number);
    void begin_pass(Target target, const ClearOp& clear);
    void end_pass();
    void present();

    const std::vector<Command>& commands() const { return commands_; }
    size_t pass_count() const { return passes_.size(); }
    Target pass_target(size_t pass) const { return passes_.at(pass).target; }
    const ClearOp& pass_clear(size_t pass) const { return passes_.at(pass).clear; }
    uint64_t frame_number() const { return frame_number_; }

private:
    struct Pass {
        Target target;
        ClearOp clear;
    };
    std::vector<Command> commands_;
    std::vector<Pass> passes_;
    uint64_t frame_number_ = 0;
};

// The ordering rules every backend relies on: BeginFrame exactly once and first; passes neither nested nor left
// open; exactly one Present, and nothing after it. Returns "" for a valid frame, otherwise the first broken rule.
std::string validate(const FrameList& frame);

class Backend {
public:
    virtual ~Backend() = default;
    // Validates `frame`, then runs it. False (with `err` set) if it is invalid or the device failed.
    virtual bool execute(const FrameList& frame, std::string& err) = 0;
    // "null", or the GPU driver's name ("direct3d12", "vulkan") for the SDL GPU backend.
    virtual const char* name() const = 0;
};

// What the null backend has seen, for tests.
struct NullBackendStats {
    uint64_t frames = 0;
    uint64_t passes = 0;
    ClearOp last_clear;
    std::vector<Command> last_commands;
};

class NullBackend : public Backend {
public:
    bool execute(const FrameList& frame, std::string& err) override;
    const char* name() const override { return "null"; }
    const NullBackendStats& stats() const { return stats_; }

private:
    NullBackendStats stats_;
};

std::unique_ptr<NullBackend> create_null_backend();

// The SDL3 GPU backend (spec M3a-D3, umbrella D6) presenting to `window`. It must be created, used and destroyed on
// the thread that created the window: SDL acquires a window's swapchain only on that thread. nullptr with `err` set
// when no GPU device can be created (no Direct3D 12 or Vulkan driver: risk M3a-R3) or the window cannot be claimed.
std::unique_ptr<Backend> create_sdlgpu_backend(xplat_window* window, std::string& err);

// A bounded hand-off from one producer (the game's D3D thread) to one consumer (the render thread). Pushing never
// blocks the game: when the queue is full the oldest pending frame is dropped, because the newest frame is the one
// worth showing (spec M3a §4.3, Swap). Thread-safe.
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity = 2);
    ~FrameQueue();
    FrameQueue(const FrameQueue&) = delete;
    FrameQueue& operator=(const FrameQueue&) = delete;

    // Returns how many frames were dropped to make room: 0, or 1 when the queue was full.
    size_t push(FrameList&& frame);
    // Takes the oldest frame, waiting up to timeout_ns for one (0 = do not wait). False on timeout.
    bool pop_wait(FrameList& out, uint64_t timeout_ns);
    uint64_t dropped() const;

private:
    size_t capacity_;
    std::deque<FrameList> frames_;
    uint64_t dropped_ = 0;
    xplat_mutex* lock_;
    xplat_cond* arrived_;
};

}  // namespace rhi
