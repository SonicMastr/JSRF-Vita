// Thread placement (spec M18-D5): a role's priority and CPUs. On a desktop a placed thread is SDL's, at the placement's
// level, and the Vita fields are ignored; changing another thread's priority works on Windows and is accepted (and does
// nothing) on POSIX. The PS Vita's own creation, with a priority and a CPU mask, is tested against a shim
// (tests/cmake/vita_threads).
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

struct Placed {
    std::atomic<uint64_t> id{0};
    std::atomic<bool> release{false};
    std::atomic<int> os_priority{0};   // Windows: GetThreadPriority, read by the thread itself
};

int run_placed(void* arg) {
    Placed& p = *static_cast<Placed*>(arg);
#if defined(_WIN32)
    p.os_priority = GetThreadPriority(GetCurrentThread());
#endif
    p.id = xplat_thread_current_id();
    while (!p.release) xplat_sleep_ns(100'000);
    return 42;
}

xplat_placement placement(int vita_priority, uint32_t vita_mask, xplat_priority level) {
    xplat_placement p{};
    p.vita_priority = vita_priority;
    p.vita_cpu_mask = vita_mask;
    p.desktop_level = level;
    return p;
}

bool registered(uint64_t id, const char* name) {
    std::vector<xplat_thread_record> records(xplat_thread_registry(nullptr, 0));
    records.resize(xplat_thread_registry(records.data(), records.size()));
    for (const xplat_thread_record& r : records)
        if (r.id == id) return std::strcmp(r.name, name) == 0;
    return false;
}

}  // namespace

TEST_CASE("M18-D5: a placed desktop thread runs at its level, registers under its name and joins with its result") {
    Placed probe;
    xplat_thread* t = xplat_thread_create_placed(&run_placed, &probe, 0, "placed probe",
                                                 placement(96, 0x20000, XPLAT_PRIORITY_HIGH));
    REQUIRE(t);
    while (probe.id == 0) xplat_sleep_ns(100'000);
    CHECK(registered(probe.id, "placed probe"));
#if defined(_WIN32)
    CHECK(probe.os_priority == THREAD_PRIORITY_HIGHEST);   // SDL's Windows mapping of HIGH
#endif
    probe.release = true;
    CHECK(xplat_thread_join(t) == 42);
    CHECK_FALSE(registered(probe.id, "placed probe"));
}

TEST_CASE("M18-D5: another thread's priority can be changed while it runs (Windows), and POSIX accepts the call") {
    Placed probe;
    xplat_thread* t = xplat_thread_create_placed(&run_placed, &probe, 0, "priority probe",
                                                 placement(191, 0, XPLAT_PRIORITY_LOW));
    REQUIRE(t);
    while (probe.id == 0) xplat_sleep_ns(100'000);
    CHECK(xplat_thread_set_priority_of(t, placement(128, 0, XPLAT_PRIORITY_NORMAL)) == 1);
#if defined(_WIN32)
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, DWORD(probe.id));
    REQUIRE(h != nullptr);
    CHECK(GetThreadPriority(h) == THREAD_PRIORITY_NORMAL);
    CHECK(xplat_thread_set_priority_of(t, placement(191, 0, XPLAT_PRIORITY_LOW)) == 1);
    CHECK(GetThreadPriority(h) == THREAD_PRIORITY_LOWEST);
    CloseHandle(h);
#endif
    probe.release = true;
    xplat_thread_join(t);
    // A thread xplat_thread_create made can be changed too.
    Placed plain;
    xplat_thread* u = xplat_thread_create(&run_placed, &plain, 0, "plain probe");
    REQUIRE(u);
    while (plain.id == 0) xplat_sleep_ns(100'000);
    CHECK(xplat_thread_set_priority_of(u, placement(128, 0, XPLAT_PRIORITY_NORMAL)) == 1);
    plain.release = true;
    xplat_thread_join(u);
}

TEST_CASE("M18-D5: a thread sets its own placement's level; a placed thread can be detached") {
#if defined(_WIN32)
    struct Own {
        std::atomic<int> before{0}, after{0};
        std::atomic<bool> done{false};
    } own;
    xplat_thread* t = xplat_thread_create(
        [](void* arg) {
            Own& o = *static_cast<Own*>(arg);
            o.before = GetThreadPriority(GetCurrentThread());
            xplat_placement p{};
            p.vita_priority = 96;
            p.desktop_level = XPLAT_PRIORITY_HIGH;
            xplat_thread_set_own_placement(p);
            o.after = GetThreadPriority(GetCurrentThread());
            o.done = true;
            return 0;
        },
        &own, 0, "own placement");
    REQUIRE(t);
    xplat_thread_join(t);
    CHECK(own.before == THREAD_PRIORITY_NORMAL);
    CHECK(own.after == THREAD_PRIORITY_HIGHEST);
#endif
    std::atomic<bool> ran{false};
    xplat_thread* d = xplat_thread_create_placed(
        [](void* arg) {
            static_cast<std::atomic<bool>*>(arg)->store(true);
            return 0;
        },
        &ran, 0, "detached placed", placement(160, 0, XPLAT_PRIORITY_NORMAL));
    REQUIRE(d);
    xplat_thread_detach(d);
    for (int i = 0; i < 2000 && !ran; ++i) xplat_sleep_ns(1'000'000);
    CHECK(ran);
}
