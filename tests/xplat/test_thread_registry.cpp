// The thread census's registry and statistics (spec M18-D1): xplat names every thread it creates, the host names the
// ones it did not, and a desktop has no per-thread or per-CPU statistics (the census is a PS Vita measurement).
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<xplat_thread_record> registry() {
    std::vector<xplat_thread_record> records(xplat_thread_registry(nullptr, 0));
    records.resize(xplat_thread_registry(records.data(), records.size()));
    return records;
}

const xplat_thread_record* find(const std::vector<xplat_thread_record>& records, uint64_t id) {
    for (const xplat_thread_record& r : records)
        if (r.id == id) return &r;
    return nullptr;
}

struct Probe {
    std::atomic<uint64_t> id{0};
    std::atomic<bool> release{false};
};

int report_and_wait(void* arg) {
    Probe& p = *static_cast<Probe*>(arg);
    p.id = xplat_thread_current_id();
    while (!p.release) xplat_sleep_ns(100'000);
    return 0;
}

}  // namespace

TEST_CASE("M18-D1: xplat registers a thread it creates under its name and the id the thread reports") {
    Probe probe;
    xplat_thread* t = xplat_thread_create(&report_and_wait, &probe, 0, "census probe");
    REQUIRE(t);
    while (probe.id == 0) xplat_sleep_ns(100'000);
    const std::vector<xplat_thread_record> running = registry();
    const xplat_thread_record* record = find(running, probe.id);
    REQUIRE(record);
    CHECK(std::string(record->name) == "census probe");
    probe.release = true;
    xplat_thread_join(t);
    // A joined thread is gone: the census must not ask the OS about an id it may reuse.
    CHECK(find(registry(), probe.id) == nullptr);
}

TEST_CASE("M18-D1: the host registers a thread xplat did not create, once, and long names are cut") {
    xplat_thread_register_current("main (render)");
    xplat_thread_register_current("a thread name far longer than thirty-one bytes");
    const std::vector<xplat_thread_record> records = registry();
    size_t mine = 0;
    for (const xplat_thread_record& r : records) mine += r.id == xplat_thread_current_id();
    CHECK(mine == 1);   // registering again replaces the record
    const xplat_thread_record* record = find(records, xplat_thread_current_id());
    REQUIRE(record);
    CHECK(std::strlen(record->name) == 31);
    CHECK(std::string(record->name) == std::string("a thread name far longer than thirty-one bytes").substr(0, 31));
}

TEST_CASE("M18-D1: the registry keeps the 64 newest records") {
    std::vector<Probe> probes(70);
    std::vector<xplat_thread*> threads;
    for (Probe& p : probes) threads.push_back(xplat_thread_create(&report_and_wait, &p, 0, "census filler"));
    for (Probe& p : probes)
        while (p.id == 0) xplat_sleep_ns(100'000);
    const std::vector<xplat_thread_record> records = registry();
    CHECK(records.size() == 64);
    CHECK(find(records, probes.back().id) != nullptr);    // the newest is there
    CHECK(find(records, probes.front().id) == nullptr);   // the oldest of 70 was dropped
    for (Probe& p : probes) p.release = true;
    for (xplat_thread* t : threads) xplat_thread_join(t);
}

#if !defined(__vita__)
TEST_CASE("M18-D1: a desktop gives the census no thread or CPU statistics") {
    xplat_thread_stats stats{};
    stats.priority = 7;
    CHECK(xplat_thread_stats_of(xplat_thread_current_id(), &stats) == 0);
    CHECK(stats.priority == 7);   // unchanged
    xplat_cpu_stats cpus[4] = {};
    CHECK(xplat_read_cpu_stats(cpus, 4) == 0);
}
#endif
