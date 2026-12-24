// What went through the engine, and the line it logs every two seconds (spec M30-D12); the four waiting entries of C++
// linkage (spec M30-D1), which the engine counts as any other.
#include <stdint.h>
#include <stdio.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "../../profile/ab_switch.h"
#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "game_side.h"
#include "records.h"
#include "recording.h"
#include "test_engine.h"
#include "report.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;
using test::Environment;
using test::eventually;
using test::pointer;

namespace {

void wait_here(uint32_t index) { jet2_calls_enter_waiting(index); }

// The lines with the counts, without the one about the mode.
std::vector<std::string> counter_lines(const Engine& engine) {
    std::vector<std::string> lines;
    for (const std::string& line : engine.platform.lines())
        if (line.find("a frame:") != std::string::npos) lines.push_back(line);
    return lines;
}

// The place of a record type in the counts by type.
constexpr uint32_t at(jet2::calls::RecordType type) { return static_cast<uint32_t>(type); }

// The lines about the records by type, each with the line before it.
std::vector<std::string> type_lines(const Engine& engine) {
    std::vector<std::string> found, lines = engine.platform.lines();
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].find("records a frame by type:") == std::string::npos) continue;
        found.push_back(i > 0 ? lines[i - 1] : std::string());
        found.push_back(lines[i]);
    }
    return found;
}

// Releases the held draws after a while, so that a waiting side has something to wait for.
struct ReleaseLater {
    explicit ReleaseLater(int milliseconds)
        : thread([milliseconds] {
              std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
              fake::hold_draws(false);
          }) {}
    ~ReleaseLater() { thread.join(); }
    std::thread thread;
};

}  // namespace

TEST_CASE("counters: records, bytes, state words and runs, contexts, waiting calls by name") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    using namespace jet2::calls;
    uint32_t value = 6;
    // the runs of a draw's state words as one record, or a record each; counted by the flush or by a walk of its runs
    for (const int way : {0, 1, 2}) {
        const bool one = way != 1;
        CAPTURE(way);
        const test::Environment switched("JET2_M33_STATE_ONE", one ? "1" : "0");
        const test::Environment counting("JET2_M38_SYNC", way == 2 ? "0" : "1");
        jet2::ab::start([](const char*) {});
        Engine engine(Mode::Thread);
        value++;   // no word holds it: a word written with its own value is not sent
        D3D__RenderState[0] = D3D__RenderState[1] = D3D__RenderState[2] = D3D__RenderState[3] = value;
        D3D__RenderState[50] = value;
        D3D__TextureState[1][2] = value;
        D3DDevice_DrawVertices(4, 0, 3);   // three runs of state words and the draw
        fake::set_draw_action(3, pointer(0x10), pointer(0x20));
        D3DDevice_DrawVertices(4, 0, 3);   // the context and the draw
        D3DDevice_SetTexture(0, nullptr);
        D3DDevice_SetTexture(1, nullptr);
        wait_here(JET2_WAITING_D3DDevice_Swap);
        wait_here(JET2_WAITING_D3DDevice_Swap);
        wait_here(JET2_WAITING_D3DResource_Release);
        const Counters& counted = counters();
        const size_t runs_bytes = one ? sizeof(StateRuns) + 9 * 4   // each run's word and its words
                                      : (sizeof(StateWords) + 16) + 2 * (sizeof(StateWords) + 4);
        CHECK(counted.records == (one ? 6 : 8));
        CHECK(counted.record_bytes == runs_bytes + 2 * sizeof(DrawVertices) + sizeof(Context) + 2 * sizeof(SetTexture));
        CHECK(counted.state_words == 6);
        CHECK(counted.state_word_runs == 3);
        CHECK(counted.contexts == 1);
        REQUIRE(counted.waits.size() == JET2_WAITING_COUNT);
        CHECK(counted.waits[JET2_WAITING_D3DDevice_Swap] == 2);
        CHECK(counted.waits[JET2_WAITING_D3DResource_Release] == 1);
        CHECK(counted.waits[JET2_WAITING_HostSetVSync] == 0);
    }
    jet2::ab::start([](const char*) {});
}

TEST_CASE("counters: how long the waiting entries waited, and that an announcement did") {
    Engine engine(Mode::Thread);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 3);
    {
        ReleaseLater release(40);
        wait_here(JET2_WAITING_D3DDevice_Swap);
    }
    CHECK(jet2::calls::counters().waiting_us >= 30000);
    CHECK(jet2::calls::counters().announcements_waited == 0);
    jet2_calls_before_announcement();   // nothing to wait for
    CHECK(jet2::calls::counters().announcements_waited == 0);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 3);
    {
        ReleaseLater release(20);
        jet2_calls_before_announcement();
    }
    CHECK(jet2::calls::counters().announcements_waited == 1);
    CHECK(jet2::calls::counters().announcement_us >= 15000);   // the device thread was held for 20 ms
    // the device thread was busy while it waited at the gate
    CHECK(eventually([] { return jet2::calls::counters().device_busy_us >= 30000; }));
}

TEST_CASE("counters: a full ring is counted") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    Engine engine(Mode::Thread);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 3);
    {
        ReleaseLater release(40);
        for (int i = 0; i < 1000; i++) D3DDevice_SetTexture(0, pointer(i));   // more than the 4 KB ring holds
    }
    CHECK(jet2::calls::counters().ring_full_waits >= 1);
    jet2::calls::stop();
    CHECK(jet2::calls::counters().ring_full_waits >= 1);   // kept after the thread is gone
}

TEST_CASE("counters: a line every two seconds, per frame, with the waiting entries called, the most frequent first") {
    Engine engine(Mode::Inline, true);

    // frame one
    D3D__RenderState[1] = D3D__RenderState[2] = 1;
    D3D__RenderState[40] = 1;
    fake::set_draw_action(3, pointer(0x10), pointer(0x20));
    D3DDevice_DrawVertices(4, 0, 3);
    wait_here(JET2_WAITING_D3DDevice_Swap);
    engine.platform.fake_time_us = 1999000;
    jet2::calls::frame_end();
    CHECK(counter_lines(engine).empty());   // not yet two seconds

    // frame two
    D3DDevice_DrawVertices(4, 0, 3);
    wait_here(JET2_WAITING_D3DDevice_Swap);
    for (int i = 0; i < 3; i++) wait_here(JET2_WAITING_D3DResource_Release);
    wait_here(JET2_WAITING_D3DDevice_CreateTexture);
    HostSetVSync(true);
    engine.platform.fake_time_us = 2000000;
    jet2::calls::frame_end();
    CHECK(counter_lines(engine) ==
          std::vector<std::string>{
              "calls: inline; a frame: 0.0 records, 0.0 KB, 1.5 state words in 1.0 runs, 0.5 contexts; 3.5 waits 0.0 ms "
              "(D3DResource_Release 1.5, D3DDevice_Swap 1.0, D3DDevice_CreateTexture 0.5, HostSetVSync 0.5); frame "
              "wait 0.00 ms; 0.0 announcements waited 0.0 ms; ring full 0; device thread 0.0 ms busy; check 0 changed; "
              "0.0 dynamic locks, 0.0 draws copied 0.0 KB, 0.0 made by reference; 0 answers differing"});

    // the next interval counts only itself: one frame and no waits
    D3DDevice_DrawVertices(4, 0, 3);
    engine.platform.fake_time_us = 4100000;
    jet2::calls::frame_end();
    REQUIRE(counter_lines(engine).size() == 2);
    CHECK(counter_lines(engine)[1] ==
          "calls: inline; a frame: 0.0 records, 0.0 KB, 0.0 state words in 0.0 runs, 0.0 contexts; 0.0 waits 0.0 ms "
          "(none); frame wait 0.00 ms; 0.0 announcements waited 0.0 ms; ring full 0; device thread 0.0 ms busy; check "
          "0 changed; 0.0 dynamic locks, 0.0 draws copied 0.0 KB, 0.0 made by reference; 0 answers differing");
}

TEST_CASE("counters: the line's frame wait is a frame's mean time waiting for the frame before") {
    using namespace jet2::calls;
    static const char* const names[1] = {"A"};
    Counters before, now;
    before.waits.assign(1, 0);
    now.waits.assign(1, 0);
    before.frame_wait_us = 1000;
    now.frame_wait_us = 1000 + 2 * 1250;
    CHECK(report_line(Mode::Thread, now, before, 2, names).find("(none); frame wait 1.25 ms; ") != std::string::npos);
}

TEST_CASE("counters: the line names eight waiting entries at most, so that it stays one line") {
    using namespace jet2::calls;
    static const char* const names[9] = {"A", "B", "C", "D", "E", "F", "G", "H", "I"};
    Counters before, now;
    before.waits.assign(9, 0);
    now.waits.assign(9, 0);
    // the first is called nine times in the frame, the last once: the ninth name is the one left out
    for (uint32_t i = 0; i < 9; i++) now.waits[i] = 9 - i;
    const std::string line = report_line(Mode::Thread, now, before, 1, names);
    CHECK(line.find("45.0 waits") != std::string::npos);   // all are counted
    CHECK(line.find("(A 9.0, B 8.0, C 7.0, D 6.0, E 5.0, F 4.0, G 3.0, H 2.0)") != std::string::npos);
}

TEST_CASE("counters: the line of thread mode carries the records, and check mode's what it found changed") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    using namespace jet2::calls;
    SUBCASE("thread") {
        Engine engine(Mode::Thread, true);
        for (int i = 0; i < 100; i++) D3DDevice_SetTexture(0, pointer(i));
        engine.platform.fake_time_us = 3000000;
        frame_end();
        char expected[80];
        snprintf(expected, sizeof expected, "calls: thread; a frame: 100.0 records, %.1f KB, ",
                 100.0 * sizeof(SetTexture) / 1024);
        REQUIRE(counter_lines(engine).size() == 1);
        CHECK(counter_lines(engine)[0].find(expected) == 0);
    }
    SUBCASE("check") {
        static uint8_t memory[16];
        Engine engine(Mode::Check, true);
        fake::set_draw_reads(memory, sizeof memory, 1);
        D3DDevice_DrawVertices(4, 0, 3);
        memory[0]++;
        wait_here(JET2_WAITING_D3DDevice_Swap);
        engine.platform.fake_time_us = 3000000;
        frame_end();
        REQUIRE(counter_lines(engine).size() == 1);
        CHECK(counter_lines(engine)[0].find("check 1 changed") != std::string::npos);
    }
}

TEST_CASE("counters: the line ends with the dynamic locks and draws copied a frame and the answers that differed") {
    Engine engine(Mode::Check, true);
    test::LowMemory memory;
    test::Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    uint8_t* data = nullptr;
    fake::set_lock_answer_shift(4);
    for (int i = 0; i < 3; i++) D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);   // 3 dynamic locks, 3 differing
    fake::set_lock_answer_shift(0);
    D3DDevice_DrawVertices(4, 0, 100);   // 1200 bytes copied
    D3DDevice_DrawVertices(4, 0, 100);
    fake::set_single_stream(false);      // a layout of two streams: the next three draws cannot carry their vertices
    for (int i = 0; i < 3; i++) D3DDevice_DrawVertices(4, 0, 100);
    fake::set_single_stream(true);
    engine.platform.fake_time_us = 1999000;
    jet2::calls::frame_end();
    engine.platform.fake_time_us = 2000000;
    jet2::calls::frame_end();
    REQUIRE(counter_lines(engine).size() == 1);
    CHECK(counter_lines(engine)[0].find("check 0 changed; 1.5 dynamic locks, 1.0 draws copied 1.2 KB, 1.5 made by "
                                        "reference; 3 answers differing") != std::string::npos);
    // the next interval: the counts a frame are its own, the answers since the start
    engine.platform.fake_time_us = 4100000;
    jet2::calls::frame_end();
    REQUIRE(counter_lines(engine).size() == 2);
    CHECK(counter_lines(engine)[1].find("0.0 dynamic locks, 0.0 draws copied 0.0 KB, 0.0 made by reference; 3 answers "
                                        "differing") !=
          std::string::npos);
}

TEST_CASE("counters: the four typed waiting entries reach the device layer and are counted") {
    Engine engine(Mode::Thread);
    D3DDevice_SetTexture(0, nullptr);
    HostSetVSync(true);
    CHECK(fake::device_calls().size() == 2);   // waited: the recorded call was played first
    CHECK(HostMaxSamples() == 4);
    HostHdrChanged();
    HostHdrPeakChanged();
    CHECK(fake::device_texts() == std::vector<std::string>{"D3DDevice_SetTexture 0x0 0x0", "HostSetVSync 0x1",
                                                           "HostMaxSamples", "HostHdrChanged", "HostHdrPeakChanged"});
    const jet2::calls::Counters& counted = jet2::calls::counters();
    CHECK(counted.waits[JET2_WAITING_HostSetVSync] == 1);
    CHECK(counted.waits[JET2_WAITING_HostMaxSamples] == 1);
    CHECK(counted.waits[JET2_WAITING_HostHdrChanged] == 1);
    CHECK(counted.waits[JET2_WAITING_HostHdrPeakChanged] == 1);
}

// ---- the line by type (JET2_CALL_TYPES=1) ---------------------------------------------------------------------------

TEST_CASE("counters: the line by type names every type written in the interval, the most frequent first") {
    using namespace jet2::calls;
    Counters before, now;
    before.records_by_type[at(RecordType::kSetTexture)] = 100;
    now.records_by_type[at(RecordType::kSetTexture)] = 100 + 912;          // 456.0 a frame of two
    now.records_by_type[at(RecordType::kSetVertexShaderConstant)] = 2469;  // 1234.5
    now.records_by_type[at(RecordType::kStateWords)] = 801;                // 400.5
    now.records_by_type[at(RecordType::kTicks)] = 1;                       // 0.5
    before.records_by_type[at(RecordType::kEnd)] = 0xFFFFFFFE;             // the count wraps: four records, 2.0
    now.records_by_type[at(RecordType::kEnd)] = 2;
    before.records_by_type[at(RecordType::kClear)] = now.records_by_type[at(RecordType::kClear)] = 7;   // none
    CHECK(records_by_type_line(now, before, 2) ==
          "calls: records a frame by type: SetVertexShaderConstant 1234.5, SetTexture 456.0, StateWords 400.5, End 2.0, "
          "Ticks 0.5");
}

TEST_CASE("counters: the line by type says none for no records, and names equal counts in the order of the types") {
    using namespace jet2::calls;
    Counters before, now;
    CHECK(records_by_type_line(now, before, 3) == "calls: records a frame by type: none");
    now.records_by_type[at(RecordType::kLightEnable)] = 3;
    now.records_by_type[at(RecordType::kBegin)] = 3;
    CHECK(records_by_type_line(now, before, 3) == "calls: records a frame by type: Begin 1.0, LightEnable 1.0");
}

TEST_CASE("counters: every record type has its struct's name") {
    using namespace jet2::calls;
#define CHECK_NAME(Record) CHECK(std::string(kRecordNames[at(Record::kType)]) == #Record)
    CHECK_NAME(StateWords);
    CHECK_NAME(StateRuns);
    CHECK_NAME(Context);
    CHECK_NAME(DrawVertices);
    CHECK_NAME(DrawIndexedVertices);
    CHECK_NAME(DrawVerticesUP);
    CHECK_NAME(Begin);
    CHECK_NAME(VertexData2f);
    CHECK_NAME(VertexData4f);
    CHECK_NAME(End);
    CHECK_NAME(SetTransform);
    CHECK_NAME(SetTexture);
    CHECK_NAME(SetStreamSource);
    CHECK_NAME(SetIndices);
    CHECK_NAME(SetVertexShader);
    CHECK_NAME(SetVertexShaderConstant);
    CHECK_NAME(SetShaderConstantMode);
    CHECK_NAME(SetLight);
    CHECK_NAME(LightEnable);
    CHECK_NAME(SetMaterial);
    CHECK_NAME(SetViewport);
    CHECK_NAME(Clear);
    CHECK_NAME(Backdrop);
    CHECK_NAME(EndScene);
    CHECK_NAME(PixelShader);
    CHECK_NAME(LockVertexBuffer);
    CHECK_NAME(DrawIndexedVerticesUP);
    CHECK_NAME(BindTargets);
    CHECK_NAME(PresentFrame);
    CHECK_NAME(FrameFlags);
    CHECK_NAME(Ticks);
    CHECK_NAME(ShrinkScene);
    CHECK_NAME(BoostPicture);
    CHECK_NAME(ReleaseSurface);
#undef CHECK_NAME
}

TEST_CASE("counters: the records are counted by type, those made in place and those filled after") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    using namespace jet2::calls;
    Engine engine(Mode::Thread);
    D3DDevice_SetTexture(0, nullptr);
    D3DDevice_SetTexture(1, nullptr);
    D3DDevice_SetVertexShader(2);
    const SetTexture record{{}, 2, nullptr};
    REQUIRE(reserve_record(SetTexture::kType, &record, sizeof record, 0) != nullptr);
    commit_record();
    const Counters& counted = counters();
    CHECK(counted.records_by_type[at(RecordType::kSetTexture)] == 3);
    CHECK(counted.records_by_type[at(RecordType::kSetVertexShader)] == 1);
    uint64_t all = 0;
    for (const uint32_t of_one_type : counted.records_by_type) all += of_one_type;
    CHECK(all == counted.records);
}

TEST_CASE("counters: with JET2_CALL_TYPES=1 the line by type follows the calls line, without it there is none") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    const auto two_intervals = [](Engine& engine) {
        for (int i = 0; i < 4; i++) D3DDevice_SetTexture(0, pointer(i));
        D3DDevice_SetVertexShader(2);
        engine.platform.fake_time_us = 3000000;
        jet2::calls::frame_end();
        D3DDevice_SetVertexShader(3);   // the next interval counts its own records
        engine.platform.fake_time_us = 6000000;
        jet2::calls::frame_end();
    };
    SUBCASE("set") {
        const Environment types("JET2_CALL_TYPES", "1");
        Engine engine(Mode::Thread, true);
        two_intervals(engine);
        const std::vector<std::string> lines = type_lines(engine);
        REQUIRE(lines.size() == 4);
        CHECK(lines[0].find("calls: thread; a frame: 5.0 records, ") == 0);
        CHECK(lines[1] == "calls: records a frame by type: SetTexture 4.0, SetVertexShader 1.0");
        CHECK(lines[2].find("calls: thread; a frame: 1.0 records, ") == 0);
        CHECK(lines[3] == "calls: records a frame by type: SetVertexShader 1.0");
    }
    SUBCASE("not set") {
        Engine engine(Mode::Thread, true);
        two_intervals(engine);
        CHECK(type_lines(engine).empty());
        CHECK(counter_lines(engine).size() == 2);
    }
    SUBCASE("set to something else") {
        const Environment types("JET2_CALL_TYPES", "0");
        Engine engine(Mode::Thread, true);
        two_intervals(engine);
        CHECK(type_lines(engine).empty());
    }
}
