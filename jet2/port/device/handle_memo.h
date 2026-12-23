// The current vertex program's object, which host/device.cpp asks for several times in every draw, each time under an
// SRW lock. The answer is kept until a handle is forgotten or given out again.
#pragma once

#include <stdint.h>

#include <atomic>

namespace jet2::device {

// Counts the changes of the handle table; shaders are made and deleted on any thread.
class HandleGenerations {
public:
    // Under the table's lock, after the change.
    void changed() { count_.fetch_add(1, std::memory_order_release); }
    uint32_t current() const { return count_.load(std::memory_order_acquire); }

private:
    std::atomic<uint32_t> count_{1};
};

// One thread's last lookup (the D3D device is one thread's).
class HandleMemo {
public:
    template <class Lookup>
    void * find(const HandleGenerations & handles, uint32_t handle, Lookup look_up) {
        const uint32_t now = handles.current();   // before the lookup: a change during it is seen next time
        if (now != generation_ || handle != handle_) {
            object_ = look_up(handle);
            handle_ = handle;
            generation_ = now;
        }
        return object_;
    }

private:
    uint32_t handle_ = 0;
    uint32_t generation_ = 0;   // never a current one
    void * object_ = nullptr;
};

}  // namespace jet2::device
