// The data loader's talk-event handlers (game/src/media/talk_event.cpp): the talk table lookup 0x00038860 and the
// type-8 handlers begin 0x00038460, get 0x00038B50 and release 0x00038B90, on a process heap over the fake kernel.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "crt/malloc.h"
#include "media/media.h"
#include "media_fixture.h"

namespace ld = game::media;
using test_support::FakeKernel;
using test_support::MediaFixture;

namespace {

void set_table(MediaFixture& f, std::initializer_list<int32_t> ids) {
    xmem::GuestAddr entry = ld::kTalkTable;
    for (int32_t id : ids) {
        f.at<ld::TalkEntry>(entry) = ld::TalkEntry{id, 0x001C8A14, 0};
        entry += uint32_t(sizeof(ld::TalkEntry));
    }
    f.at<int32_t>(entry) = -1;
}

ld::TalkEvent& event_at(MediaFixture& f, xmem::GuestAddr address) {
    return f.at<ld::TalkEvent>(address);
}

// The fake kernel's virtual-memory calls (the heap's critical sections left out).
std::vector<std::string> virtual_memory_calls(MediaFixture& f) {
    std::vector<std::string> out;
    for (const std::string& call : f.kernel.calls)
        if (call.rfind("allocate ", 0) == 0 || call.rfind("free ", 0) == 0) out.push_back(call);
    return out;
}

}  // namespace

TEST_CASE("media: talk_table_index finds an id's entry, and answers 0 for an unknown id or an empty table") {
    MediaFixture f;
    set_table(f, {5, 7, 9});
    CHECK(ld::talk_table_index(5) == 0u);
    CHECK(ld::talk_table_index(7) == 1u);
    CHECK(ld::talk_table_index(9) == 2u);
    CHECK(ld::talk_table_index(42) == 0u);   // not found: 0, as for the first entry
    CHECK(ld::talk_table_index(-1) == 0u);   // the end marker never matches
    set_table(f, {});
    CHECK(ld::talk_table_index(-1) == 0u);
    CHECK(ld::talk_table_index(0) == 0u);
}

TEST_CASE("media: talk_begin appends a zeroed event, makes it current and starts loading it") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    f.at<uint32_t>(ld::kLanguage) = 3;
    l.talk_state = 5;
    l.talk_substate = 7;
    // A freed block of the same size first, full of junk, so the new event's memory is dirty until begin clears it.
    const xmem::GuestAddr dirty = game::crt::malloc(uint32_t(sizeof(ld::TalkEvent)));
    for (uint32_t i = 0; i < sizeof(ld::TalkEvent); ++i) f.at<uint8_t>(dirty + i) = 0xAB;
    game::crt::free(dirty);

    CHECK(ld::talk_begin(&l, 12) == 1u);
    const xmem::GuestAddr first = l.talk_events;
    CHECK(first == dirty);
    ld::TalkEvent& e = event_at(f, first);
    CHECK(e.id == 12);
    CHECK(e.loading == 1u);
    CHECK(e.next == 0u);
    CHECK(e.previous == 0u);
    for (uint32_t i = 4; i < offsetof(ld::TalkEvent, loading); ++i) CHECK(f.at<uint8_t>(first + i) == 0);
    for (uint32_t i = uint32_t(offsetof(ld::TalkEvent, next)); i < sizeof(ld::TalkEvent); ++i)
        CHECK(f.at<uint8_t>(first + i) == 0);
    CHECK(l.talk_id == 12);
    CHECK(l.language == 3u);
    CHECK(l.talk_state == ld::kTalkStart);
    CHECK(l.talk_substate == 0u);

    // A second id is appended after the first and linked both ways.
    f.at<uint32_t>(ld::kLanguage) = 1;
    CHECK(ld::talk_begin(&l, 13) == 1u);
    const xmem::GuestAddr second = event_at(f, first).next;
    REQUIRE(second != 0u);
    CHECK(l.talk_events == first);
    CHECK(event_at(f, second).id == 13);
    CHECK(event_at(f, second).previous == first);
    CHECK(event_at(f, second).next == 0u);
    CHECK(l.talk_id == 13);
    CHECK(l.language == 1u);
}

TEST_CASE("media: talk_begin of a known id makes it current and done, and allocates nothing") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    ld::talk_begin(&l, 12);
    ld::talk_begin(&l, 13);
    const xmem::GuestAddr first = l.talk_events;
    const xmem::GuestAddr second = event_at(f, first).next;
    event_at(f, first).loading = 0;
    f.at<uint32_t>(ld::kLanguage) = 4;
    l.talk_substate = 6;

    CHECK(ld::talk_begin(&l, 12) == 1u);
    CHECK(l.talk_id == 12);
    CHECK(l.talk_state == ld::kTalkDone);
    CHECK(l.talk_substate == 6u);          // untouched
    CHECK(l.language != 4u);               // untouched
    CHECK(event_at(f, first).loading == 0u);
    CHECK(event_at(f, first).next == second);
    CHECK(event_at(f, second).next == 0u);
}

TEST_CASE("media: talk_begin of id -1 appends an event that already matches, so it is done at once") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    l.talk_state = 2;
    CHECK(ld::talk_begin(&l, -1) == 1u);
    REQUIRE(l.talk_events != 0u);
    CHECK(event_at(f, l.talk_events).id == -1);
    CHECK(event_at(f, l.talk_events).loading == 0u);
    CHECK(l.talk_id == -1);
    CHECK(l.talk_state == ld::kTalkDone);
}

TEST_CASE("media: talk_get returns the event for part 0 only, and 0 for an unknown id or an empty list") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    CHECK(ld::talk_get(&l, 3, 0, 0) == 0u);
    ld::talk_begin(&l, 3);
    ld::talk_begin(&l, 4);
    const xmem::GuestAddr first = l.talk_events;
    const xmem::GuestAddr second = event_at(f, first).next;
    CHECK(ld::talk_get(&l, 3, 0, 77) == first);
    CHECK(ld::talk_get(&l, 4, 0, 0) == second);
    CHECK(ld::talk_get(&l, 4, 1, 0) == 0u);
    CHECK(ld::talk_get(&l, 5, 0, 0) == 0u);
}

namespace {

// Gives the event every kind of block release frees: buffers (some null), buffer tables of counts[i] blocks (some
// null), a buffer table sized by counts[table_count_index], and a file from VirtualAlloc.
void fill_event(MediaFixture& f, ld::TalkEvent& e) {
    e.counts[0] = 2;
    e.counts[1] = 0;
    e.counts[2] = 3;
    e.counts[3] = 1;
    e.counts[4] = 0;
    e.table_count_index = 2;
    for (int g = 0; g < 5; ++g)
        for (int i = 0; i < 5; ++i) e.buffers[g][i] = (g + i) % 3 == 0 ? 0 : game::crt::malloc(16 + 8 * i);
    for (int t = 0; t < 5; ++t) {
        if (t == 4) continue;   // a null table is skipped
        const uint32_t count = e.counts[t];
        const xmem::GuestAddr table = game::crt::malloc(count * 4);
        for (uint32_t i = 0; i < count; ++i) f.at<uint32_t>(table + 4 * i) = i == 1 ? 0 : game::crt::malloc(24);
        e.buffer_tables[t] = table;
    }
    const xmem::GuestAddr table = game::crt::malloc(3 * 4);
    for (uint32_t i = 0; i < 3; ++i) f.at<uint32_t>(table + 4 * i) = i == 0 ? 0 : game::crt::malloc(40);
    e.buffer_table = table;
    e.file = f.virtual_block();
}

}  // namespace

TEST_CASE("media: talk_release frees every block of the only event, its file, and empties the list") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    ld::talk_begin(&l, 8);
    ld::TalkEvent& e = event_at(f, l.talk_events);
    fill_event(f, e);
    const xmem::GuestAddr file = e.file;
    f.kernel.calls.clear();

    ld::talk_release(&l, 8);
    CHECK(l.talk_events == 0u);
    CHECK(f.heap_empty());
    const std::vector<std::string> memory_calls = virtual_memory_calls(f);
    REQUIRE(memory_calls.size() == 1);
    CHECK(memory_calls[0] == "free " + FakeKernel::hex(file) + " 0x00000000 0x00008000");
    CHECK(f.kernel.reservations().count(file) == 0);
}

TEST_CASE("media: talk_release of the head makes its successor the head") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    ld::talk_begin(&l, 1);
    ld::talk_begin(&l, 2);
    const xmem::GuestAddr second = event_at(f, l.talk_events).next;
    f.kernel.calls.clear();
    ld::talk_release(&l, 1);   // no file and no buffer table: no VirtualFree, nothing but the event to free
    CHECK(virtual_memory_calls(f).empty());
    CHECK(l.talk_events == second);
    CHECK(event_at(f, second).previous == 0u);
    ld::talk_release(&l, 2);
    CHECK(l.talk_events == 0u);
    CHECK(f.heap_empty());
}

TEST_CASE("media: talk_release of a middle or last event unlinks it and keeps the head") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    ld::talk_begin(&l, 1);
    ld::talk_begin(&l, 2);
    ld::talk_begin(&l, 3);
    const xmem::GuestAddr first = l.talk_events;
    const xmem::GuestAddr second = event_at(f, first).next;
    const xmem::GuestAddr third = event_at(f, second).next;
    fill_event(f, event_at(f, second));

    ld::talk_release(&l, 2);
    CHECK(l.talk_events == first);
    CHECK(event_at(f, first).next == third);
    CHECK(event_at(f, third).previous == first);

    ld::talk_release(&l, 3);
    CHECK(l.talk_events == first);
    CHECK(event_at(f, first).next == 0u);

    ld::talk_release(&l, 99);   // unknown: nothing happens
    ld::talk_release(&l, 1);
    CHECK(l.talk_events == 0u);
    CHECK(f.heap_empty());
    ld::talk_release(&l, 1);   // an empty list: nothing happens
    CHECK(l.talk_events == 0u);
}
