// The thread census's registry (spec M18-D1): the ids and names of the threads xplat created and of those the host
// registered. Pure C++ over a mutex, so it is the same on every target; the statistics that need the OS are per-OS
// (src/vita/census.cpp, src/common/census_none.cpp).
#include <algorithm>
#include <cstring>
#include <deque>
#include <mutex>

#include "common/thread_registry.h"
#include "xplat/xplat.h"

namespace {

// The game's own threads are fewer than 20 (facts §7), the host's about ten; the newest 64 are kept so that a test
// process, which starts hundreds of threads, still finds its newest.
constexpr size_t kMaxRecords = 64;

std::mutex g_lock;
std::deque<xplat_thread_record> g_records;

xplat_thread_record make_record(uint64_t id, const char* name) {
    xplat_thread_record r{};   // zeroed, so the name stays terminated
    r.id = id;
    if (name) std::memcpy(r.name, name, std::min(std::strlen(name), sizeof r.name - 1));
    return r;
}

}  // namespace

namespace xplat::detail {

void register_thread(uint64_t id, const char* name) {
    const std::lock_guard<std::mutex> lock(g_lock);
    // A thread registered again (an id the OS reused, or a host thread naming itself twice) keeps one record.
    g_records.erase(std::remove_if(g_records.begin(), g_records.end(),
                                   [id](const xplat_thread_record& r) { return r.id == id; }),
                    g_records.end());
    if (g_records.size() == kMaxRecords) g_records.pop_front();
    g_records.push_back(make_record(id, name));
}

void unregister_thread(uint64_t id) {
    const std::lock_guard<std::mutex> lock(g_lock);
    g_records.erase(std::remove_if(g_records.begin(), g_records.end(),
                                   [id](const xplat_thread_record& r) { return r.id == id; }),
                    g_records.end());
}

}  // namespace xplat::detail

extern "C" void xplat_thread_register_current(const char* name) {
    xplat::detail::register_thread(xplat_thread_current_id(), name);
}

extern "C" size_t xplat_thread_registry(xplat_thread_record* out, size_t max) {
    const std::lock_guard<std::mutex> lock(g_lock);
    const size_t n = std::min(max, g_records.size());
    for (size_t i = 0; i < n; ++i) out[i] = g_records[i];
    return g_records.size();
}
