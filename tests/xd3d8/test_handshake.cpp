// The recorder thread's handshake and ring channel (spec M18-D4.6; plan Task T4.1), with test packets: the C++17
// standard library and doctest only, so the portable check builds it for every target and ThreadSanitizer can watch it
// (plan Task T4.5). The stress test mixes packet sizes, check points and plain packets, room waits, oversize drains and
// one-frame-lag waits between a front and a back thread, with every sleep's timeout at 2 s: a wait that reaches it, or
// any lost wake, fails it. A planted front that reads the back's flag as clear, as a missing fence would let it, must
// count a lost wake.
#include <doctest/doctest.h>

#include <xd3d8_back/handshake.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

using xd3d8::detail::Handshake;
using xd3d8::detail::PacketHeader;
using xd3d8::detail::PacketRing;
using xd3d8::detail::RingChannel;
using xd3d8::detail::Waker;

namespace {

// A counting semaphore over a condition variable, as a test's Waker.
class Semaphore {
public:
    Waker waker() { return Waker{&post_fn, &wait_fn, this}; }
    void post() {
        {
            std::lock_guard<std::mutex> lock(m_);
            ++count_;
        }
        cv_.notify_one();
    }
    bool wait(uint32_t timeout_us) {
        std::unique_lock<std::mutex> lock(m_);
        if (!cv_.wait_for(lock, std::chrono::microseconds(timeout_us), [this] { return count_ > 0; })) return false;
        --count_;
        return true;
    }

private:
    static void post_fn(void* ctx) { static_cast<Semaphore*>(ctx)->post(); }
    static bool wait_fn(void* ctx, uint32_t timeout_us) { return static_cast<Semaphore*>(ctx)->wait(timeout_us); }
    std::mutex m_;
    std::condition_variable cv_;
    uint64_t count_ = 0;
};

constexpr uint16_t kPlain = 1, kDraw = 2, kPresent = 3;

struct TestBody {
    uint64_t number = 0;          // the front's count of every packet it made, oversize ones included
    uint32_t payload_bytes = 0;
};

uint8_t pattern(uint64_t number, size_t i) {
    return uint8_t((number * 131 + i * 7 + 3) & 0xFF);
}

// Writes packet `number` with `payload` bytes; false when it does not fit now.
bool push(PacketRing& ring, uint16_t type, uint64_t number, size_t payload) {
    uint8_t* bytes = nullptr;
    TestBody* body = ring.begin<TestBody>(type, payload, bytes);
    if (!body) return false;
    body->number = number;
    body->payload_bytes = uint32_t(payload);
    for (size_t i = 0; i < payload; ++i) bytes[i] = pattern(number, i);
    ring.commit();
    return true;
}

// What the back checks of each packet it runs: numbers in order, every payload byte right.
struct Checker {
    uint64_t next = 0;
    uint64_t wrong = 0;
    void check(uint64_t number, const uint8_t* bytes, size_t payload) {
        if (number != next) ++wrong;
        next = number + 1;
        for (size_t i = 0; i < payload; ++i)
            if (bytes[i] != pattern(number, i)) {
                ++wrong;
                break;
            }
    }
};

// The two threads around one channel, as the recorder's front and back use it.
struct Pair {
    Semaphore front_sem, back_sem;
    Handshake::Config config;
    RingChannel channel;
    // The back's view and the front's oversize runs share one checker: the back owns it, and the front uses it only
    // after waiting until the ring is empty (the oversize path), which orders it after every earlier packet.
    Checker checker;
    std::thread back;

    // `wake_bytes`: a check point that is not forced wakes a sleeping back only once that many bytes are unread
    // (Handshake::Config; 0: every check point wakes it).
    Pair(size_t ring_bytes, uint32_t timeout_us, uint64_t wake_bytes = 0)
        : config{timeout_us, 50, wake_bytes}, channel(ring_bytes, front_sem.waker(), back_sem.waker(), config) {}
    void start(bool may_spin) {
        back = std::thread([this, may_spin] {
            channel.back_loop(
                [this](const PacketHeader& h) {
                    const auto* body = static_cast<const TestBody*>(PacketRing::body(&h));
                    const auto* bytes = reinterpret_cast<const uint8_t*>(body) + 16;   // a TestBody is one unit
                    checker.check(body->number, bytes, body->payload_bytes);
                },
                may_spin);
        });
    }
    void finish() {
        channel.wait_until_empty();
        channel.stop();
        back.join();
    }
};

}  // namespace

TEST_CASE("M18-D4.6: the stress test: random packets, check points, room, oversize and lag waits, no lost wake") {
    // Every check point wakes a sleeping back (wake_bytes 0), or only a forced one (Present) and one that finds 8 KiB
    // unread do (the recorder's batched wakes, spec M18-D4.6): either way nothing waits for a timeout.
    for (const uint64_t wake_bytes : {uint64_t(0), uint64_t(8u << 10)})
    for (const bool may_spin : {false, true}) {
        INFO("may spin " << may_spin << ", wake bytes " << wake_bytes);
        Pair p(64u << 10, 2'000'000, wake_bytes);   // 64 KiB: room waits are frequent; every sleep's limit is 2 s
        p.start(may_spin);
        std::mt19937 random(may_spin ? 7u : 13u);
        uint64_t number = 0;
        uint64_t previous_present_end = 0;
        uint64_t since_check_point = 0;
        uint64_t longest_wait_ns = 0;
        auto timed = [&longest_wait_ns](auto&& wait) {
            const auto start = std::chrono::steady_clock::now();
            wait();
            const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                             std::chrono::steady_clock::now() - start)
                                             .count());
            longest_wait_ns = std::max(longest_wait_ns, ns);
        };
        PacketRing& ring = p.channel.ring();
        for (int i = 0; i < 30000; ++i) {
            const uint32_t roll = random() % 1000;
            uint16_t type = roll < 300 ? kDraw : roll < 310 ? kPresent : kPlain;
            size_t payload = random() % 1024;
            if (roll >= 995) payload = 40000;   // over half the ring: the oversize path
            const size_t bytes = PacketRing::packet_bytes(sizeof(TestBody), payload);
            if (!ring.fits_ever(bytes)) {
                // Oversize: the ring must be empty, then the front runs it itself, as inline mode runs a packet.
                timed([&] { p.channel.wait_until_empty(); });
                std::vector<uint8_t> copy(payload);
                for (size_t k = 0; k < payload; ++k) copy[k] = pattern(number, k);
                p.checker.check(number, copy.data(), payload);
                ++number;
                continue;
            }
            if (type == kPresent) {
                // The one-frame lag: Present N waits until the back has run Present N-1.
                timed([&] { p.channel.wait_until_released(previous_present_end); });
            }
            if (!push(ring, type, number, payload)) {
                timed([&] { p.channel.wait_for_room(std::max(ring.capacity() / 4, bytes)); });
                if (!push(ring, type, number, payload)) {
                    timed([&] { p.channel.wait_until_empty(); });
                    REQUIRE(push(ring, type, number, payload));
                }
            }
            ++number;
            // Check points: every draw and Present, and the 32nd packet since the last; plain packets only commit. Only
            // Present's is forced, as the recorder's.
            if (type != kPlain || ++since_check_point >= 32) {
                p.channel.check_point(type == kPresent);
                since_check_point = 0;
            }
            if (type == kPresent) previous_present_end = ring.write_position();
            // Now and then the front pauses for a moment (a yield loop: a timed sleep is a millisecond or more on
            // Windows), so the back runs dry and sleeps, and the next check point must wake it.
            if (random() % 64 == 0) {
                const uint32_t turns = random() % 400;
                for (uint32_t k = 0; k < turns; ++k) std::this_thread::yield();
            }
        }
        p.finish();
        CHECK(p.checker.wrong == 0);
        CHECK(p.checker.next == number);
        const Handshake::Counters c = p.channel.handshake().counters();
        CHECK(c.lost_wakes == 0);
        CHECK(c.timeout_wakes == 0);   // with 2 s timeouts, a timeout wake would mean a post came 2 s late
        CHECK(longest_wait_ns < 2'000'000'000ull);
        CHECK(c.front_waits > 0);
        CHECK(c.check_points > 0);
        CHECK(c.posts + c.held_posts <= c.check_points);   // a check point posts at most once, or holds its post
        if (wake_bytes == 0) CHECK(c.held_posts == 0);
    }
}

TEST_CASE("M18-D4.6: batched wakes: a check point that is not forced lets a sleeping back sleep until enough is unread") {
    Pair p(64u << 10, 2'000'000, 4096);   // wake the back at 4 KiB unread; every sleep's limit is 2 s
    p.start(false);
    for (int i = 0; i < 2000 && p.channel.handshake().counters().back_sleeps == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(p.channel.handshake().counters().back_sleeps > 0);
    PacketRing& ring = p.channel.ring();
    // 10 packets of 100 bytes: 1,440 bytes with their headers and bodies, under the 4 KiB.
    for (uint64_t n = 0; n < 10; ++n) REQUIRE(push(ring, kDraw, n, 100));
    p.channel.check_point(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(ring.consumed() == 0);   // published, but the post was held: the back still sleeps
    CHECK(p.channel.handshake().counters().held_posts == 1);
    CHECK(p.channel.handshake().counters().posts == 0);
    // 30 more: now 5,760 bytes are unread, and the next check point that is not forced wakes the back.
    for (uint64_t n = 10; n < 40; ++n) REQUIRE(push(ring, kDraw, n, 100));
    const auto start = std::chrono::steady_clock::now();
    p.channel.check_point(false);
    while (ring.consumed() < 40 && std::chrono::steady_clock::now() - start < std::chrono::seconds(1))
        std::this_thread::yield();
    CHECK(ring.consumed() == 40);   // woken by that post, well before its 2 s timeout
    CHECK(p.channel.handshake().counters().posts == 1);
    CHECK(p.channel.handshake().counters().timeout_wakes == 0);
    p.finish();
    CHECK(p.checker.next == 40);
    CHECK(p.checker.wrong == 0);
    CHECK(p.channel.handshake().counters().lost_wakes == 0);
}

TEST_CASE("M18-D4.6: batched wakes: a forced check point wakes a sleeping back whatever is unread") {
    Pair p(64u << 10, 2'000'000, 1u << 20);   // a threshold no test packet reaches
    p.start(false);
    for (int i = 0; i < 2000 && p.channel.handshake().counters().back_sleeps == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(p.channel.handshake().counters().back_sleeps > 0);
    PacketRing& ring = p.channel.ring();
    REQUIRE(push(ring, kPresent, 0, 16));
    const auto start = std::chrono::steady_clock::now();
    p.channel.check_point(true);
    while (ring.consumed() < 1 && std::chrono::steady_clock::now() - start < std::chrono::seconds(1))
        std::this_thread::yield();
    CHECK(ring.consumed() == 1);
    CHECK(p.channel.handshake().counters().posts == 1);
    CHECK(p.channel.handshake().counters().held_posts == 0);
    p.finish();
    CHECK(p.checker.next == 1);
}

TEST_CASE("M18-D4.6: batched wakes: a back asleep with less than the threshold unread runs it after its timeout") {
    // The recorder's sleeps are timed (1 ms): packets whose post was held run by the timeout at the latest, which is a
    // timeout wake, never a lost one (the front read the back's flag set and chose not to post).
    Pair p(64u << 10, 20'000, 1u << 20);   // 20 ms timeouts
    p.start(false);
    for (int i = 0; i < 2000 && p.channel.handshake().counters().back_sleeps == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(p.channel.handshake().counters().back_sleeps > 0);
    PacketRing& ring = p.channel.ring();
    REQUIRE(push(ring, kDraw, 0, 16));
    p.channel.check_point(false);
    for (int i = 0; i < 2000 && ring.consumed() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(ring.consumed() == 1);
    CHECK(p.channel.handshake().counters().held_posts >= 1);
    CHECK(p.channel.handshake().counters().timeout_wakes >= 1);
    CHECK(p.channel.handshake().counters().lost_wakes == 0);
    p.finish();
    CHECK(p.checker.next == 1);
}

TEST_CASE("M18-D4.6: PLANTED: a front that reads the back's flag as clear makes the back count a lost wake") {
    Pair p(64u << 10, 20'000);   // 20 ms timeouts: the back's sleep through the missed post ends by itself
    p.start(false);
    // Wait until the back sleeps on an empty ring.
    for (int i = 0; i < 2000 && p.channel.handshake().counters().back_sleeps == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    REQUIRE(p.channel.handshake().counters().back_sleeps > 0);
    p.channel.handshake().plant_front_reads_flag_clear(true);
    REQUIRE(push(p.channel.ring(), kDraw, 0, 16));
    p.channel.check_point();   // no post: the planted front thinks the back is awake
    // The back's own checker is read only after finish() joins it; until then the ring's count (an atomic) says.
    for (int i = 0; i < 2000 && p.channel.ring().consumed() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(p.channel.ring().consumed() == 1);   // the back ran it after its timeout
    CHECK(p.channel.handshake().counters().lost_wakes >= 1);
    p.channel.handshake().plant_front_reads_flag_clear(false);
    p.finish();
    CHECK(p.checker.next == 1);
    CHECK(p.checker.wrong == 0);
}

TEST_CASE("M18-D4.6: a back asleep between check points sees nothing until the next check point wakes it") {
    Pair p(64u << 10, 2'000'000);
    p.start(false);
    PacketRing& ring = p.channel.ring();
    for (uint64_t n = 0; n < 10; ++n) REQUIRE(push(ring, kPlain, n, 100));   // committed, not published
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(ring.consumed() == 0);
    const auto start = std::chrono::steady_clock::now();
    p.channel.check_point();
    while (ring.consumed() < 10 && std::chrono::steady_clock::now() - start < std::chrono::seconds(1))
        std::this_thread::yield();
    CHECK(ring.consumed() == 10);   // woken by the check point's post, well before its 2 s timeout
    CHECK(p.channel.handshake().counters().timeout_wakes == 0);
    p.finish();
    CHECK(p.checker.wrong == 0);
}

TEST_CASE("M18-D4.6: a front wait returns once the back has run up to its position, and a stopped back ends") {
    Pair p(1u << 20, 2'000'000);
    p.start(false);
    PacketRing& ring = p.channel.ring();
    for (uint64_t n = 0; n < 100; ++n) REQUIRE(push(ring, kDraw, n, 500));
    const uint64_t end = ring.write_position();
    p.channel.wait_until_released(end);
    CHECK(ring.read_position() >= end);
    CHECK(p.channel.handshake().progress() >= end);
    p.finish();
    CHECK(p.checker.next == 100);
}

namespace {
// The front's sleep for the test below: counts posts, and its wait parks until the test lets it go, as a front that is
// not scheduled would (the PS Vita, --draw-thread overlap: the draw thread shares CPU2 with the timer/DPC thread).
struct ParkedFront {
    std::mutex m;
    std::condition_variable cv;
    bool entered = false, released = false;
    uint64_t posts = 0;
    static void post_fn(void* ctx) {
        auto* self = static_cast<ParkedFront*>(ctx);
        std::lock_guard<std::mutex> lock(self->m);
        ++self->posts;
    }
    static bool wait_fn(void* ctx, uint32_t) {
        auto* self = static_cast<ParkedFront*>(ctx);
        std::unique_lock<std::mutex> lock(self->m);
        self->entered = true;
        self->cv.notify_all();
        self->cv.wait(lock, [self] { return self->released; });
        return self->posts > 0;
    }
};
}  // namespace

TEST_CASE("M19: the back posts a waiting front once per wait, however many packets it publishes before the front runs") {
    // The p21 device run stopped on SCE_KERNEL_ERROR_SEMA_OVF: the back posted after every packet while the front had
    // not yet woken to clear its flag, past the Vita semaphore's 255.
    ParkedFront front;
    Semaphore back;
    xd3d8::detail::Handshake h(Waker{&ParkedFront::post_fn, &ParkedFront::wait_fn, &front}, back.waker(),
                               xd3d8::detail::Handshake::Config{1000, 0, 0});
    std::thread waiter([&] { h.front_wait_until(100); });
    {
        std::unique_lock<std::mutex> lock(front.m);
        front.cv.wait(lock, [&] { return front.entered; });
    }
    for (uint64_t progress = 100; progress < 300; ++progress) h.back_published(progress);
    {
        std::lock_guard<std::mutex> lock(front.m);
        CHECK(front.posts == 1);
        front.released = true;
    }
    front.cv.notify_all();
    waiter.join();
    CHECK(h.progress() == 299);
}

TEST_CASE("M19: the front posts a sleeping back once, however many check points and waits come before the back runs") {
    // The p24 device run stopped on SCE_KERNEL_ERROR_SEMA_OVF on the draw thread: the front posted the back at every
    // forced check point and every wait while the back, not yet scheduled, still had its flag set.
    Semaphore front;
    ParkedFront back;   // a sleep that parks until released and counts posts, used here for the back
    xd3d8::detail::Handshake h(front.waker(), Waker{&ParkedFront::post_fn, &ParkedFront::wait_fn, &back},
                               xd3d8::detail::Handshake::Config{1000, 0, 0});
    std::thread sleeper([&] { h.back_wait_for(0, false); });
    {
        std::unique_lock<std::mutex> lock(back.m);
        back.cv.wait(lock, [&] { return back.entered; });
    }
    for (uint64_t head = 1; head <= 200; ++head) h.front_check_point(head, true);
    {
        std::lock_guard<std::mutex> lock(back.m);
        CHECK(back.posts == 1);
        back.released = true;
    }
    back.cv.notify_all();
    sleeper.join();
    CHECK(h.counters().lost_wakes == 0);
}

TEST_CASE("M22: the back publishes its progress in batches, and at once when the front waits or a packet may block") {
    // One thread plays both sides: the loop is driven by hand through a run callback that records the progress the front
    // would see after each packet.
    Semaphore front_sem, back_sem;
    Handshake::Config config{1000, 0, 0};
    RingChannel channel(1u << 16, front_sem.waker(), back_sem.waker(), config);
    PacketRing& ring = channel.ring();
    for (uint64_t i = 0; i < 40; ++i) {
        uint8_t* payload = nullptr;
        TestBody* body = ring.begin<TestBody>(i == 20 ? 9 : 7, 0, payload);
        REQUIRE(body);
        ring.commit();
    }
    channel.check_point();
    const uint64_t each = PacketRing::packet_bytes(sizeof(TestBody), 0);
    std::vector<uint64_t> seen;   // the handshake's progress at the start of each packet
    int ran = 0;
    channel.handshake().stop();   // the loop ends once the ring is empty
    channel.back_loop(
        [&](const PacketHeader&) {
            seen.push_back(channel.handshake().progress());
            ++ran;
        },
        false, [](const PacketHeader& h) { return h.type == 9; });
    REQUIRE(ran == 40);
    // Packets 0-15 see no progress until the 16th is done; the one that may block (number 20) sees the 16 before it
    // published; packet 21 starts a new batch of 16 (21..36), and the last 3 are published when the ring runs dry.
    CHECK(seen[0] == 0);
    CHECK(seen[15] == 0);
    CHECK(seen[16] == 16 * each);
    CHECK(seen[19] == 16 * each);
    CHECK(seen[20] == 20 * each);   // flushed before the blocking packet
    CHECK(seen[39] == 36 * each);
    CHECK(channel.handshake().progress() == 40 * each);
    CHECK(ring.consumed() == 40);
}
