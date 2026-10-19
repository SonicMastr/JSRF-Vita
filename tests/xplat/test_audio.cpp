// xplat audio output (spec M6-D7) on SDL's dummy driver, which needs no sound card: queued frames are counted and
// played out at the device's pace.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "common/underrun_counter.h"

TEST_CASE("xplat audio queues frames on the default device and counts what is still to play") {
    xplat_audio* audio = xplat_audio_open("dummy", 48000, 2);   // plays nothing, needs no device
    REQUIRE_MESSAGE(audio, xplat_last_error());
    CHECK(std::string(xplat_audio_device_name(audio)).size() > 0);
    const std::vector<int16_t> silence(48000 * 2, 0);   // one second
    CHECK(xplat_audio_queue(audio, silence.data(), 48000) == 1);
    const uint32_t queued = xplat_audio_queued_frames(audio);
    CHECK(queued > 0);
    CHECK(queued <= 48000);
    xplat_audio_close(audio);
}


// Spec M18-D5: an underrun is SDL asking the stream for more than it holds once audio has been queued for 2 s, so the
// start of output, before the game's mix clock settles, is not counted.
TEST_CASE("M18-D5: the underrun counter waits for 2 s of queued audio and counts requests beyond the queue") {
    xplat::detail::UnderrunCounter c;
    constexpr uint64_t kSecond = 1'000'000'000;
    c.requested(5 * kSecond, 960);   // nothing queued yet: the device has nothing to run short of
    CHECK(c.underruns() == 0);
    c.queued(10 * kSecond);
    c.queued(11 * kSecond);          // only the first queue starts the 2 s
    c.requested(11 * kSecond, 960);  // 1 s in: still settling
    c.requested(12 * kSecond - 1, 960);
    CHECK(c.underruns() == 0);
    c.requested(12 * kSecond, 0);    // asked for nothing extra: the queue held enough
    c.requested(12 * kSecond, 960);
    c.requested(13 * kSecond, 4);
    CHECK(c.underruns() == 2);
}

TEST_CASE("M18-D5: a freshly opened device has counted no underrun") {
    xplat_audio* audio = xplat_audio_open("dummy", 48000, 2);
    REQUIRE_MESSAGE(audio, xplat_last_error());
    CHECK(xplat_audio_underruns(audio) == 0);
    xplat_audio_close(audio);
    CHECK(xplat_audio_underruns(nullptr) == 0);
}

// Spec M18-D5: SDL's audio thread is not xplat's, so it takes its role's placement itself, at its next get-callback,
// whoever created it (on the Vita SDL starts it one step above its creator's priority). Here the dummy driver's thread
// lowers itself; the first-callback flag is what the Vita's render thread waits for before raising itself to 96.
TEST_CASE("M18-D5: SDL's audio thread applies its placement at its first callback, and says it has called") {
    xplat_audio* audio = xplat_audio_open("dummy", 48000, 2);
    REQUIRE_MESSAGE(audio, xplat_last_error());
    xplat_placement low{};
    low.vita_priority = 159;
    low.desktop_level = XPLAT_PRIORITY_LOW;
    xplat_audio_set_role_priority(audio, low);
    const std::vector<int16_t> silence(4800 * 2, 0);
    for (int i = 0; i < 2000 && !xplat_audio_first_callback_seen(audio); ++i) {
        xplat_audio_queue(audio, silence.data(), 4800);
        xplat_sleep_ns(1'000'000);
    }
    REQUIRE(xplat_audio_first_callback_seen(audio) == 1);
#if defined(_WIN32)
    // The thread named itself "SDL audio" in the census registry; its level is now LOW (THREAD_PRIORITY_LOWEST).
    std::vector<xplat_thread_record> records(xplat_thread_registry(nullptr, 0));
    records.resize(xplat_thread_registry(records.data(), records.size()));
    uint64_t audio_thread = 0;
    for (const xplat_thread_record& r : records)
        if (std::string(r.name) == "SDL audio") audio_thread = r.id;
    REQUIRE(audio_thread != 0);
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, DWORD(audio_thread));
    REQUIRE(h != nullptr);
    CHECK(GetThreadPriority(h) == THREAD_PRIORITY_LOWEST);
    CloseHandle(h);
#endif
    xplat_audio_close(audio);
    CHECK(xplat_audio_first_callback_seen(nullptr) == 0);
}
