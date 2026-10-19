#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../directory_link.h"

namespace fs = std::filesystem;

namespace {

// A fresh, empty folder under %TEMP% for one test case, removed again at the end.
struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("xplat_test_" + std::to_string(std::random_device{}()));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    std::string str(const char* child = nullptr) const {
        const fs::path p = child ? path / child : path;
        const auto u8 = p.u8string();
        return std::string(u8.begin(), u8.end());
    }
};

int return_arg_times_two(void* arg) {
    return *static_cast<int*>(arg) * 2;
}

}  // namespace

TEST_CASE("xplat threads run, join with their result, and have distinct ids") {
    int value = 21;
    xplat_thread* t = xplat_thread_create(&return_arg_times_two, &value, 0x40000, "test");
    REQUIRE(t != nullptr);
    CHECK(xplat_thread_join(t) == 42);

    static std::atomic<uint64_t> other_id{0};
    xplat_thread* u = xplat_thread_create([](void*) -> int { other_id = xplat_thread_current_id(); return 0; }, nullptr, 0, "id");
    REQUIRE(u != nullptr);
    xplat_thread_join(u);
    CHECK(other_id != 0);
    CHECK(other_id != xplat_thread_current_id());
    CHECK(xplat_thread_set_priority(XPLAT_PRIORITY_NORMAL) == 1);
}

TEST_CASE("xplat_cpu_count reports the machine's logical cores") {
    const int count = xplat_cpu_count();
    CHECK(count >= 1);
    // The C++ library asks the same OS question; it may answer 0 when it cannot tell.
    const unsigned hardware = std::thread::hardware_concurrency();
    if (hardware != 0) CHECK(count == int(hardware));
}

TEST_CASE("xplat mutexes are recursive and keep other threads out") {
    xplat_mutex* m = xplat_mutex_create();
    REQUIRE(m != nullptr);
    // Recursive: the owner may lock again and must unlock as many times.
    xplat_mutex_lock(m);
    xplat_mutex_lock(m);
    static std::atomic<int> other_got_it{-1};
    struct Args { xplat_mutex* m; } args{m};
    xplat_thread* t = xplat_thread_create([](void* p) -> int {
        auto* a = static_cast<Args*>(p);
        other_got_it = xplat_mutex_try_lock(a->m);
        if (other_got_it == 1) xplat_mutex_unlock(a->m);
        return 0;
    }, &args, 0, "trylock");
    xplat_thread_join(t);
    CHECK(other_got_it == 0);
    xplat_mutex_unlock(m);
    xplat_mutex_unlock(m);

    // Mutual exclusion: 4 threads x 10000 increments of a plain int.
    struct Counter { xplat_mutex* m; int n; } c{m, 0};
    std::vector<xplat_thread*> threads;
    for (int i = 0; i < 4; ++i) {
        threads.push_back(xplat_thread_create([](void* p) -> int {
            auto* c = static_cast<Counter*>(p);
            for (int k = 0; k < 10000; ++k) {
                xplat_mutex_lock(c->m);
                ++c->n;
                xplat_mutex_unlock(c->m);
            }
            return 0;
        }, &c, 0, "count"));
    }
    for (auto* t2 : threads) xplat_thread_join(t2);
    CHECK(c.n == 40000);
    xplat_mutex_destroy(m);
}

TEST_CASE("xplat condition variables wake a waiter and time out") {
    struct Shared { xplat_mutex* m; xplat_cond* c; bool ready; bool woke; } s{xplat_mutex_create(), xplat_cond_create(), false, false};
    xplat_thread* t = xplat_thread_create([](void* p) -> int {
        auto* s = static_cast<Shared*>(p);
        xplat_mutex_lock(s->m);
        while (!s->ready) xplat_cond_wait(s->c, s->m);
        s->woke = true;
        xplat_mutex_unlock(s->m);
        return 0;
    }, &s, 0, "waiter");
    xplat_sleep_ns(10'000'000);
    xplat_mutex_lock(s.m);
    s.ready = true;
    xplat_cond_signal(s.c);
    xplat_mutex_unlock(s.m);
    xplat_thread_join(t);
    CHECK(s.woke);

    xplat_mutex_lock(s.m);
    const uint64_t before = xplat_monotonic_ns();
    CHECK(xplat_cond_wait_timeout_ns(s.c, s.m, 50'000'000) == 0);
    const uint64_t waited = xplat_monotonic_ns() - before;
    xplat_mutex_unlock(s.m);
    CHECK(waited >= 45'000'000);
    xplat_cond_destroy(s.c);
    xplat_mutex_destroy(s.m);
}

TEST_CASE("xplat_cond_wait_timeout_ns with a huge timeout waits for the signal instead of timing out at once") {
    // 2^64 - 1 ns plus the rounding in the millisecond conversion used to wrap around to a zero-length wait.
    struct Shared { xplat_mutex* m; xplat_cond* c; bool ready; bool timed_out; } s{xplat_mutex_create(), xplat_cond_create(), false, false};
    xplat_thread* t = xplat_thread_create([](void* p) -> int {
        auto* s = static_cast<Shared*>(p);
        xplat_mutex_lock(s->m);
        while (!s->ready) {
            if (xplat_cond_wait_timeout_ns(s->c, s->m, UINT64_MAX) == 0) {
                s->timed_out = true;
                break;
            }
        }
        xplat_mutex_unlock(s->m);
        return 0;
    }, &s, 0, "huge_wait");
    REQUIRE(t != nullptr);
    xplat_sleep_ns(20'000'000);
    xplat_mutex_lock(s.m);
    s.ready = true;
    xplat_cond_signal(s.c);
    xplat_mutex_unlock(s.m);
    xplat_thread_join(t);
    CHECK_FALSE(s.timed_out);
    xplat_cond_destroy(s.c);
    xplat_mutex_destroy(s.m);
}

TEST_CASE("xplat time is monotonic and UTC is after 2020") {
    const uint64_t a = xplat_monotonic_ns();
    xplat_sleep_ns(2'000'000);
    const uint64_t b = xplat_monotonic_ns();
    CHECK(b - a >= 1'500'000);
    CHECK(xplat_utc_ns() > int64_t(1577836800) * 1'000'000'000);   // 2020-01-01T00:00:00Z
    xplat_yield();
}

TEST_CASE("xplat_cpu_relax is a spin-loop hint, not a sleep") {
    // A thousand calls are a thousand PAUSE instructions (tens of nanoseconds each), far below one timer tick: the
    // spinning thread keeps its time slice.
    const uint64_t before = xplat_monotonic_ns();
    for (int i = 0; i < 1000; ++i) xplat_cpu_relax();
    CHECK(xplat_monotonic_ns() - before < 1'000'000);
}

TEST_CASE("xplat_sleep_ns sleeps long enough, 0 returns at once, and huge values really sleep") {
    // A sleep longer than the precise tail, so the coarse and the precise parts are both used.
    const uint64_t before = xplat_monotonic_ns();
    xplat_sleep_ns(30'000'000);
    CHECK(xplat_monotonic_ns() - before >= 29'000'000);

    const uint64_t zero_before = xplat_monotonic_ns();
    xplat_sleep_ns(0);
    // "At once" only has to mean "not a real sleep"; the bound is wide so a loaded machine does not fail the test.
    CHECK(xplat_monotonic_ns() - zero_before < 500'000'000);

    // UINT64_MAX used to wrap to a zero-length sleep. The sleeper below never wakes up in this test: it is a
    // detached thread that the process takes down on exit.
    static std::atomic<bool> woke_up{false};
    xplat_thread* t = xplat_thread_create([](void*) -> int {
        xplat_sleep_ns(UINT64_MAX);
        woke_up = true;
        return 0;
    }, nullptr, 0, "sleeper");
    REQUIRE(t != nullptr);
    xplat_thread_detach(t);
    xplat_sleep_ns(100'000'000);
    CHECK_FALSE(woke_up);
}

TEST_CASE("xplat files: create, write, read, resize, stat, list, rename, remove") {
    TempDir dir;
    const std::string sub = dir.str("a/b");
    REQUIRE(xplat_mkdir(sub.c_str()) == 1);   // creates the missing parent "a" too
    const std::string file = sub + "/file.bin";

    xplat_file* f = xplat_file_open(file.c_str(), XPLAT_CREATE_READ_WRITE);
    REQUIRE(f != nullptr);
    CHECK(xplat_file_write_at(f, 0, "hello", 5) == 5);
    CHECK(xplat_file_write_at(f, 10, "x", 1) == 1);   // writing past the end leaves a gap
    CHECK(xplat_file_size(f) == 11);
    char buf[16] = {};
    CHECK(xplat_file_read_at(f, 1, buf, 4) == 4);
    CHECK(std::string(buf, 4) == "ello");
    CHECK(xplat_file_read_at(f, 11, buf, 4) == 0);    // at the end: nothing to read, not an error
    CHECK(xplat_file_set_size(f, 3) == 1);
    CHECK(xplat_file_size(f) == 3);
    CHECK(xplat_file_flush(f) == 1);
    xplat_file_close(f);

    xplat_path_info info{};
    REQUIRE(xplat_stat(file.c_str(), &info) == 1);
    CHECK(info.type == XPLAT_PATH_FILE);
    CHECK(info.size == 3);
    CHECK(info.modify_ns > 0);
    REQUIRE(xplat_stat(sub.c_str(), &info) == 1);
    CHECK(info.type == XPLAT_PATH_DIRECTORY);

    f = xplat_file_open(file.c_str(), XPLAT_OPEN_READ);
    REQUIRE(f != nullptr);
    CHECK(xplat_file_read_at(f, 0, buf, 3) == 3);
    CHECK(std::string(buf, 3) == "hel");
    xplat_file_close(f);

    std::set<std::string> names;
    CHECK(xplat_list_dir(sub.c_str(), [](void* user, const char* name) -> int {
        static_cast<std::set<std::string>*>(user)->insert(name);
        return 1;
    }, &names) == 1);
    CHECK(names == std::set<std::string>{"file.bin"});

    const std::string renamed = sub + "/renamed.bin";
    CHECK(xplat_rename(file.c_str(), renamed.c_str()) == 1);
    CHECK(xplat_stat(file.c_str(), &info) == 0);
    CHECK(info.type == XPLAT_PATH_NONE);
    CHECK(xplat_remove(sub.c_str()) == 0);            // not empty
    CHECK(xplat_remove(renamed.c_str()) == 1);
    CHECK(xplat_remove(sub.c_str()) == 1);
    CHECK(xplat_file_open(file.c_str(), XPLAT_OPEN_READ) == nullptr);
}

TEST_CASE("xplat_is_link recognizes a directory link, and nothing else") {
    TempDir dir;
    fs::create_directories(dir.path / "real");
    xplat_file* f = xplat_file_open(dir.str("file.bin").c_str(), XPLAT_CREATE_READ_WRITE);
    REQUIRE(f != nullptr);
    xplat_file_close(f);
    CHECK(xplat_is_link(dir.str("real").c_str()) == 0);
    CHECK(xplat_is_link(dir.str("file.bin").c_str()) == 0);
    CHECK(xplat_is_link(dir.str("missing").c_str()) == 0);
    if (!make_directory_link(dir.path / "link", dir.path / "real")) {
        MESSAGE("cannot create a symbolic link or a junction here; skipping the positive check");
        return;
    }
    CHECK(xplat_is_link(dir.str("link").c_str()) == 1);
    // The link is a directory as far as xplat_stat can tell, which is why callers must ask separately.
    xplat_path_info info{};
    REQUIRE(xplat_stat(dir.str("link").c_str(), &info) == 1);
    CHECK(info.type == XPLAT_PATH_DIRECTORY);
    // Removing the link leaves its target alone.
    CHECK(xplat_remove(dir.str("link").c_str()) == 1);
    CHECK(fs::is_directory(dir.path / "real"));
}

TEST_CASE("xplat_resolve_case finds a file whatever the case of the name") {
    TempDir dir;
    xplat_file* f = xplat_file_open(dir.str("Mixed.TXT").c_str(), XPLAT_CREATE_READ_WRITE);
    REQUIRE(f != nullptr);
    xplat_file_close(f);
    char resolved[1024];
    REQUIRE(xplat_resolve_case(dir.str("mixed.txt").c_str(), resolved, sizeof resolved) == 1);
    xplat_file* g = xplat_file_open(resolved, XPLAT_OPEN_READ);
    CHECK(g != nullptr);
    if (g) xplat_file_close(g);
    char tiny[4];
    CHECK(xplat_resolve_case(dir.str("mixed.txt").c_str(), tiny, sizeof tiny) == 0);   // does not fit
}

TEST_CASE("xplat virtual memory: reserve below 2 GB, commit, protect, query, release") {
    const size_t gran = xplat_vm_granularity();
    const size_t page = xplat_vm_page_size();
    CHECK(gran >= page);
    void* p = xplat_vm_reserve(nullptr, 4 * gran, 1);
    REQUIRE(p != nullptr);
    CHECK(uintptr_t(p) + 4 * gran <= 0x80000000u);

    xplat_vm_region r{};
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_RESERVED);
    CHECK(r.allocation_base == p);

    REQUIRE(xplat_vm_commit(p, page, XPLAT_VM_READ | XPLAT_VM_WRITE) == 1);
    static_cast<uint8_t*>(p)[0] = 0x5A;
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_COMMITTED);
    CHECK(r.prot == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    CHECK(r.size == page);

    int old = 0;
    REQUIRE(xplat_vm_protect(p, page, XPLAT_VM_READ, &old) == 1);
    CHECK(old == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.prot == XPLAT_VM_READ);
    CHECK(static_cast<uint8_t*>(p)[0] == 0x5A);

    REQUIRE(xplat_vm_decommit(p, page) == 1);
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_RESERVED);
    REQUIRE(xplat_vm_release(p) == 1);
    REQUIRE(xplat_vm_query(p, &r) == 1);
    CHECK(r.state == XPLAT_VM_FREE);

    // A requested address: reserve exactly where the previous block was.
    void* q = xplat_vm_reserve(p, gran, 0);
    CHECK(q == p);
    if (q) xplat_vm_release(q);
}

// Regression for the M3a trap loop (docs/superpowers/notes/2026-10-02-m3a-trap-loop.md, row 1): the game reserves
// thousands of small blocks below 2 GB (each takes a whole allocation-granularity slot). A first-fit search that
// restarts at the bottom of the address space for every call walks every earlier block, so n calls cost n^2/2
// VirtualQuery calls: 2400 reservations took 17 s of the first minute of the game and stalled its frames.
TEST_CASE("xplat virtual memory: many small reservations below 2 GB stay fast") {
    constexpr int kReservations = 3000;
    const size_t page = xplat_vm_page_size();
    std::vector<void*> blocks;
    blocks.reserve(kReservations);
    const uint64_t start = xplat_monotonic_ns();
    for (int i = 0; i < kReservations; ++i) {
        void* p = xplat_vm_reserve(nullptr, page, 1);
        if (!p) break;
        blocks.push_back(p);
    }
    const uint64_t elapsed_ms = (xplat_monotonic_ns() - start) / 1'000'000;
    for (void* p : blocks) xplat_vm_release(p);
    REQUIRE(blocks.size() == size_t(kReservations));
    for (void* p : blocks) CHECK(uintptr_t(p) + page <= 0x80000000u);
    // Linear search cost is a few milliseconds in total; the quadratic walk needs several seconds.
    CHECK(elapsed_ms < 1000);
}

// Several threads reserve below 2 GB at once while plenty of space remains. A thread that loses the race for the gap
// the others aimed at must keep searching the rest of that free region; it must not skip it and report failure.
// (The block size is larger than almost every hole below the search cursor, so only the free region can serve it.)
TEST_CASE("xplat virtual memory: concurrent reservations below 2 GB do not fail while space remains") {
    constexpr int kThreads = 6;
    constexpr int kPerThread = 40;
    const size_t size = 4 * 1024 * 1024;
    std::vector<std::vector<void*>> blocks(kThreads);
    std::atomic<int> failures{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            while (!go) std::this_thread::yield();
            for (int i = 0; i < kPerThread; ++i) {
                void* p = xplat_vm_reserve(nullptr, size, 1);
                if (p) blocks[t].push_back(p); else ++failures;
            }
        });
    }
    go = true;
    for (std::thread& th : threads) th.join();
    for (auto& per_thread : blocks)
        for (void* p : per_thread) xplat_vm_release(p);
    // 240 blocks of 4 MB are 960 MB of the 2 GB below the limit, so every request has room.
    CHECK(failures == 0);
}

namespace {
std::atomic<bool> g_before_exit{false};
std::atomic<bool> g_after_exit{false};
std::atomic<bool> g_thread_local_destroyed{false};

// Its destructor runs when the thread exits, so the flag it sets tells a thread that really ended from one that
// is stuck.
struct ThreadLocalCanary {
    ~ThreadLocalCanary() { g_thread_local_destroyed = true; }
    void touch() {}
};

// The negative check is a path that returns: without one, GCC reports infinite recursion (-Winfinite-recursion), since
// every other path recurses or ends in the noreturn exit.
void exit_from_deep_inside(int depth) {
    if (depth < 0) return;
    if (depth == 0) xplat_thread_exit(3);
    exit_from_deep_inside(depth - 1);
}
}  // namespace

TEST_CASE("xplat_thread_exit ends a thread from inside nested calls") {
    xplat_thread* t = xplat_thread_create([](void*) -> int {
        static thread_local ThreadLocalCanary canary;
        canary.touch();   // makes the thread create its canary
        g_before_exit = true;
        exit_from_deep_inside(5);
        g_after_exit = true;   // never reached
        return 0;
    }, nullptr, 0, "exit");
    REQUIRE(t != nullptr);
    xplat_thread_detach(t);   // required before xplat_thread_exit (see xplat.h)
    for (int i = 0; i < 1000 && !g_thread_local_destroyed; ++i) xplat_sleep_ns(1'000'000);
    CHECK(g_before_exit);
    CHECK_FALSE(g_after_exit);
    CHECK(g_thread_local_destroyed);   // the thread really ended (it is not stuck)
}

TEST_CASE("xplat_vm_reserve_fixed reserves exactly at the address or not at all (spec M4b-D2)") {
    const size_t granularity = xplat_vm_granularity();
    // Find a free spot: reserve anywhere, then give it back.
    void* spot = xplat_vm_reserve(nullptr, 4 * granularity, 1);
    REQUIRE(spot != nullptr);
    REQUIRE(xplat_vm_release(spot));
    void* fixed = xplat_vm_reserve_fixed(spot, 4 * granularity);
    CHECK(fixed == spot);
    CHECK(xplat_vm_reserve_fixed(spot, granularity) == nullptr);   // taken now
    CHECK(xplat_vm_reserve_fixed(nullptr, granularity) == nullptr);
    REQUIRE(xplat_vm_release(fixed));
    // Not on the granularity: refused, not rounded down the way xplat_vm_reserve rounds. The range is free again
    // here, so only the alignment rule can be what refuses it.
    CHECK(xplat_vm_reserve_fixed(static_cast<uint8_t*>(spot) + 0x1000, granularity) == nullptr);
}

// Implemented on Windows only so far (src/posix/thread_sample.cpp returns 0 and the watchdog logs EIP 0).
#if defined(_WIN32)
namespace {
struct Spinner {
    std::atomic<uint64_t> id{0};
    std::atomic<uint64_t> turns{0};
    std::atomic<bool> stop{false};
};
int spin(void* arg) {
    auto* s = static_cast<Spinner*>(arg);
    s->id = xplat_thread_current_id();
    while (!s->stop) ++s->turns;
    return 0;
}
}  // namespace

TEST_CASE("xplat_thread_sample_pc reads another thread's instruction pointer and lets it run on (spec M4b-D10)") {
    Spinner s;
    xplat_thread* t = xplat_thread_create(&spin, &s, 0, "spinner");
    REQUIRE(t != nullptr);
    while (s.id == 0) xplat_yield();
    uint64_t pc = 0;
    CHECK(xplat_thread_sample_pc(s.id, &pc) == 1);
    CHECK(pc != 0);
    const uint64_t before = s.turns;
    while (s.turns == before) xplat_yield();   // resumed: it keeps counting
    s.stop = true;
    xplat_thread_join(t);
    CHECK(xplat_thread_sample_pc(0, &pc) == 0);   // no thread has id 0
}
#endif

// Spec M4b-D12: the range of the calling thread's host stack, for the lockstep hash's stack-pointer normalisation.
TEST_CASE("xplat_thread_stack_range gives a range with the caller's stack in it") {
    struct Seen {
        int ok = 0;
        uint32_t low = 0, high = 0, local = 0;
    };
    Seen seen;
    xplat_thread* t = xplat_thread_create(
        [](void* arg) -> int {
            auto* s = static_cast<Seen*>(arg);
            int local = 0;
            s->ok = xplat_thread_stack_range(&s->low, &s->high);
            s->local = uint32_t(reinterpret_cast<uintptr_t>(&local));
            return 0;
        },
        &seen, 0x40000, "stack range");
    REQUIRE(t != nullptr);
    xplat_thread_join(t);
    if (sizeof(void*) > 4) {
        // A 64-bit process has stack addresses that do not fit the 32-bit answer; unsupported means 0 (and unchanged outputs).
        CHECK(seen.ok == 0);
        return;
    }
    REQUIRE(seen.ok == 1);
    CHECK(seen.low < seen.high);
    CHECK(seen.high - seen.low >= 0x40000);
    CHECK(seen.local >= seen.low);
    CHECK(seen.local < seen.high);
}

// Spec M18-D4.6: the recorder's handshake sleeps on counting semaphores, which take no lock the other thread could hold.
TEST_CASE("xplat semaphores count posts, wake a waiter on another thread and time out") {
    xplat_semaphore* s = xplat_semaphore_create(0);
    REQUIRE(s);
    CHECK(xplat_semaphore_wait_timeout_ns(s, 1'000'000) == 0);   // nothing posted: the timeout
    xplat_semaphore_post(s);
    xplat_semaphore_post(s);
    CHECK(xplat_semaphore_wait_timeout_ns(s, 0) == 1);           // two posts while nobody waited: two takes
    CHECK(xplat_semaphore_wait_timeout_ns(s, 0) == 1);
    CHECK(xplat_semaphore_wait_timeout_ns(s, 1'000'000) == 0);
    xplat_thread* poster = xplat_thread_create(
        [](void* arg) {
            xplat_sleep_ns(20'000'000);
            xplat_semaphore_post(static_cast<xplat_semaphore*>(arg));
            return 0;
        },
        s, 0, "semaphore poster");
    REQUIRE(poster);
    CHECK(xplat_semaphore_wait_timeout_ns(s, 5'000'000'000ull) == 1);
    xplat_thread_join(poster);
    xplat_semaphore_destroy(s);
}
