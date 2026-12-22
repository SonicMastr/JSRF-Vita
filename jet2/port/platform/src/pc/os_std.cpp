// The OS interface on a PC (the tests): std::thread, std::mutex and std::condition_variable. Priorities and CPU
// masks are ignored.
#include <time.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#include "os.h"
#include "os_std.h"

namespace jet2::os {

struct Mutex {
    std::mutex mutex;
};

struct Signal {
    std::mutex mutex;
    std::condition_variable changed;
    unsigned count = 0;
};

Mutex* mutex_create() { return new Mutex; }
void mutex_lock(Mutex* mutex) { mutex->mutex.lock(); }
void mutex_unlock(Mutex* mutex) { mutex->mutex.unlock(); }

Signal* signal_create() { return new Signal; }
void signal_destroy(Signal* signal) { delete signal; }

void signal_post(Signal* signal) {
    {
        std::lock_guard<std::mutex> lock(signal->mutex);
        ++signal->count;
    }
    signal->changed.notify_one();
}

bool signal_wait(Signal* signal, uint64_t timeout_us) {
    std::unique_lock<std::mutex> lock(signal->mutex);
    const auto ready = [signal] { return signal->count > 0; };
    if (timeout_us == kForever)
        signal->changed.wait(lock, ready);
    // wait_until on the steady clock: wait_for can time out early on some libraries' clocks.
    else if (!signal->changed.wait_until(lock, std::chrono::steady_clock::now() + std::chrono::microseconds(timeout_us),
                                         ready))
        return false;
    --signal->count;
    return true;
}

uint64_t monotonic_us() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void sleep_us(uint64_t us) {
    if (us == 0)
        std::this_thread::yield();
    else
        std::this_thread::sleep_for(std::chrono::microseconds(us));
}

namespace {

void civil_now(CivilTime& time, bool local) {
    const auto now = std::chrono::system_clock::now();
    const time_t seconds = std::chrono::system_clock::to_time_t(now);
    tm parts{};
    if (local)
        localtime_r(&seconds, &parts);
    else
        gmtime_r(&seconds, &parts);
    const long long ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    time = {parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec, (int)ms};
}

std::atomic<uint32_t> g_next_thread_id{1};
thread_local uint32_t t_thread_id = 0;

struct ExitSignal {};

}  // namespace

void utc_now(CivilTime& time) { civil_now(time, false); }
void local_now(CivilTime& time) { civil_now(time, true); }

uint32_t current_thread_id() {
    if (!t_thread_id) t_thread_id = g_next_thread_id++;
    return t_thread_id;
}

bool thread_start(void (*entry)(void*), void* argument, const ThreadSpec&, uint32_t* id) {
    const uint32_t new_id = g_next_thread_id++;
    if (id) *id = new_id;
    std::thread([entry, argument, new_id] {
        t_thread_id = new_id;
        try {
            entry(argument);
        } catch (const ExitSignal&) {
        }
    }).detach();
    return true;
}

void thread_exit_current() { throw ExitSignal{}; }

void thread_set_priority(uint32_t, int) {}
void thread_set_cpu_mask(uint32_t, uint32_t) {}
bool cpu_usable(unsigned cpu) { return cpu < 4; }

void wait_vblank() {
    // 59.94 Hz, the Vita's and the game's.
    constexpr uint64_t kPeriodUs = 16683;
    sleep_us(kPeriodUs - monotonic_us() % kPeriodUs);
}

void process_exit(int code) { std::_Exit(code); }

namespace {

constexpr size_t kDefaultBudget = 300 * 1024 * 1024;

struct Blocks {
    std::mutex mutex;
    std::map<void*, size_t> sizes;
    size_t used = 0;
    size_t budget = kDefaultBudget;
};

Blocks& blocks() {
    static Blocks* b = new Blocks;
    return *b;
}

}  // namespace

void set_memory_budget(size_t bytes) {
    std::lock_guard<std::mutex> lock(blocks().mutex);
    blocks().budget = bytes ? bytes : kDefaultBudget;
}

void* block_alloc(size_t bytes) {
    Blocks& b = blocks();
    std::lock_guard<std::mutex> lock(b.mutex);
    if (bytes > b.budget || b.used > b.budget - bytes) return nullptr;
    void* base = std::aligned_alloc(4096, (bytes + 4095) & ~size_t{4095});
    if (!base) return nullptr;
    std::memset(base, 0, bytes);
    b.sizes[base] = bytes;
    b.used += bytes;
    return base;
}

void block_free(void* base) {
    Blocks& b = blocks();
    std::lock_guard<std::mutex> lock(b.mutex);
    const auto found = b.sizes.find(base);
    if (found == b.sizes.end()) return;
    b.used -= found->second;
    b.sizes.erase(found);
    std::free(base);
}

void memory_info(size_t* total, size_t* available) {
    Blocks& b = blocks();
    std::lock_guard<std::mutex> lock(b.mutex);
    *total = b.budget;
    *available = b.budget > b.used ? b.budget - b.used : 0;
}

}  // namespace jet2::os
