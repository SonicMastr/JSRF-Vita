// Spec M19-D6's page census (host_native/runtime/page_census.h): the classes of the lines two threads share, and, in a
// build that reports loads (JSRF_RECOMP_TRACK_LOADS), that a load and a store made through game::recomp land in it.
#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <page_census.h>

#include <cstdint>
#include <cstdio>
#include <string>

#include "../game/guest_memory.h"

namespace {

using native::census::LineClass;
using native::census::PageCensus;
using native::census::Role;

constexpr uint32_t kLineA = 0x00100000, kLineB = 0x00100040, kLineC = 0x00100080, kLineD = 0x001000C0,
                   kLineE = 0x00101000, kLineF = 0x00101040, kLineG = 0x00101080;

std::FILE* open_file(const char* path, const char* mode) {
    std::FILE* file = nullptr;
#if defined(_WIN32)
    if (fopen_s(&file, path, mode) != 0) file = nullptr;
#else
    file = std::fopen(path, mode);
#endif
    return file;
}

std::string read_all(std::FILE* file) {
    std::string text;
    char buffer[512];
    while (std::fgets(buffer, sizeof buffer, file)) text += buffer;
    return text;
}

TEST_CASE("page census: a window's lines are classed by who wrote and read them") {
    PageCensus census;
    census.begin_window();
    census.access(Role::Game, true, kLineA, 4, 0x11);   // the update writes A, the draw reads it: snapshot
    census.access(Role::Draw, false, kLineA, 4, 0);
    census.access(Role::Draw, true, kLineB, 4, 0x22);   // the draw writes B, the update reads it: reverse
    census.access(Role::Game, false, kLineB, 4, 0);
    census.access(Role::Game, true, kLineC, 4, 0x33);   // both write C, nobody reads it: blind
    census.access(Role::Draw, true, kLineC, 4, 0x44);
    census.access(Role::Game, true, kLineD, 4, 0x55);   // both write D and the draw reads it first: mixed
    census.access(Role::Draw, false, kLineD, 4, 0);
    census.access(Role::Draw, true, kLineD, 4, 0x66);
    census.access(Role::Game, true, kLineG, 4, 0x88);   // each thread writes G and then reads its own value: scratch
    census.access(Role::Game, false, kLineG, 4, 0);
    census.access(Role::Draw, true, kLineG, 4, 0x99);
    census.access(Role::Draw, false, kLineG, 4, 0);
    census.access(Role::Game, true, kLineE, 4, 0x77);   // only the update touches E: nothing shared
    census.access(Role::Game, false, kLineF, 4, 0);     // both only read F: nothing shared
    census.access(Role::Draw, false, kLineF, 4, 0);

    CHECK(census.window_class_of(kLineA) == LineClass::Snapshot);
    CHECK(census.window_class_of(kLineB) == LineClass::Reverse);
    CHECK(census.window_class_of(kLineC) == LineClass::Blind);
    CHECK(census.window_class_of(kLineD) == LineClass::Mixed);
    CHECK(census.window_class_of(kLineG) == LineClass::Blind);
    CHECK(census.window_class_of(kLineE) == LineClass::None);
    CHECK(census.window_class_of(kLineF) == LineClass::None);

    census.end_window();
    const native::census::Totals& t = census.totals();
    CHECK(t.windows == 1);
    CHECK(t.lines_by_class[unsigned(LineClass::Snapshot)] == 1);
    CHECK(t.lines_by_class[unsigned(LineClass::Reverse)] == 1);
    CHECK(t.lines_by_class[unsigned(LineClass::Blind)] == 2);   // C and G
    CHECK(t.lines_by_class[unsigned(LineClass::Mixed)] == 1);
    // Page 0x00100000 holds A to D (its worst class is mixed); page 0x00101000 holds E (update only) and F (read only).
    CHECK(t.pages_by_worst[unsigned(LineClass::Mixed)] == 1);
    CHECK(t.pages_written[0] == 2);   // the update stored into both pages
    CHECK(t.pages_written[1] == 2);   // the draw into both (G is in the second)
    CHECK(t.pages_both_written == 2);
    CHECK(t.lines_written[0] == 5);   // A, C, D, E, G
    CHECK(t.stores[0] == 5);
    CHECK(t.loads[1] == 4);

    // The window's bits and byte counts are cleared; the cumulative counts and the class counts stay.
    CHECK(census.window_class_of(kLineA) == LineClass::None);
    const native::census::Line* a = census.line_at(kLineA);
    REQUIRE(a != nullptr);
    CHECK(a->cum[native::census::kGameWrite] == 4);
    CHECK(a->cum[native::census::kDrawRead] == 4);
    CHECK(a->win[native::census::kGameWrite] == 0);
    CHECK(a->windows[0] == 1);
}

TEST_CASE("page census: an access that crosses a line counts each line's own bytes") {
    PageCensus census;
    census.begin_window();
    census.access(Role::Game, true, kLineA + 60, 8, 0);   // 4 bytes in line A, 4 in line B
    census.access(Role::Draw, false, kLineB, 1, 0);
    census.end_window();
    CHECK(census.line_at(kLineA)->cum[native::census::kGameWrite] == 4);
    CHECK(census.line_at(kLineB)->cum[native::census::kGameWrite] == 4);
    CHECK(census.line_at(kLineB)->windows[0] == 1);   // B: written by the update, read by the draw
}

TEST_CASE("page census: classes are decided per 4-byte word, so a line shared by different words is only false sharing") {
    PageCensus census;
    census.begin_window();
    census.access(Role::Game, true, kLineA, 4, 0);       // the update writes word 0 of the line
    census.access(Role::Draw, false, kLineA + 4, 4, 0);  // the draw reads word 1: no dependency
    census.access(Role::Game, true, kLineB, 1, 0);       // a byte store marks its word
    census.access(Role::Draw, false, kLineB + 3, 1, 0);  // another byte of the same word: a snapshot word
    CHECK(census.window_class_of(kLineA) == LineClass::None);
    CHECK(census.window_class_of(kLineB) == LineClass::Snapshot);
    census.end_window();
    CHECK(census.totals().lines_false_shared == 1);
    CHECK(census.totals().dwords_by_class[unsigned(LineClass::Snapshot)] == 1);
}

TEST_CASE("page census: other threads and addresses beyond the limit are not classed") {
    PageCensus census;
    census.begin_window();
    census.access(Role::Other, true, kLineA, 4, 0);
    census.access(Role::Draw, true, 0x0B000000, 4, 0);   // beyond the guest limit
    census.end_window();
    CHECK(census.totals().stores[0] == 0);
    CHECK(census.totals().out_of_range == 1);
    CHECK(census.line_at(kLineA) == nullptr);
}

TEST_CASE("page census: the report names the shared page, its line and its writers") {
    PageCensus census;
    census.begin_window();
    census.access(Role::Game, true, kLineA, 4, 0xABC);
    census.access(Role::Draw, false, kLineA, 4, 0);
    census.end_window();
    std::FILE* file = open_file("page_census_dump_test.txt", "wb");
    REQUIRE(file != nullptr);
    census.dump(file, 4, [](uint64_t w) { return "writer_" + std::to_string(w); },
                [](uint32_t) -> const uint8_t* { return nullptr; });
    std::fclose(file);
    file = open_file("page_census_dump_test.txt", "rb");
    REQUIRE(file != nullptr);
    const std::string text = read_all(file);
    std::fclose(file);
    std::remove("page_census_dump_test.txt");
    CHECK(text.find("P 0x00100000 worst=snapshot") != std::string::npos);
    CHECK(text.find("LINE 0x00100000") != std::string::npos);
    CHECK(text.find("WRITER game count=1 writer_2748") != std::string::npos);
}

#if defined(JSRF_RECOMP_TRACK_LOADS)
TEST_CASE("page census: a load and a store made through game::recomp reach the census") {
    test_support::GuestMemory memory(0x00100000, 0x00104000);
    std::string error;
    REQUIRE(native::enable_page_census("page_census_test_unused.txt", 1, 1, error));
    native::page_census_activate_hooks();
    // Frame 1 opens the window and marks the test thread the game thread; the draw's role is faked by marking it.
    native::page_census_job_posted(1);
    game::recomp::store32(kLineA, 7);   // the update writes A
    native::page_census_mark_draw_thread(true);
    const uint32_t seen = game::recomp::load32(kLineA);   // the draw reads A
    native::page_census_mark_draw_thread(false);
    CHECK(seen == 7);
    // Frame 2 is beyond the range: the report is written (to the current directory) and the hooks go.
    native::page_census_job_posted(2);
    CHECK(game::recomp::g_write_hook == nullptr);
    CHECK(game::recomp::g_load_hook == nullptr);
    std::FILE* report = open_file("page_census_test_unused.txt", "rb");
    REQUIRE(report != nullptr);
    const std::string text = read_all(report);
    std::fclose(report);
    std::remove("page_census_test_unused.txt");
    CHECK(text.find("P 0x00100000 worst=snapshot") != std::string::npos);
    CHECK(text.find("EVENTS role=game stores=1") != std::string::npos);
    CHECK(text.find("EVENTS role=draw stores=0 store_bytes=0 loads=1 load_bytes=4") != std::string::npos);
}
#endif

}  // namespace
