// The talk events' is_loaded handler (game/src/media/talk_loaded.cpp, 0x00038B10).
#include <doctest/doctest.h>

#include <cstdint>
#include <string>

#include "media/media.h"
#include "media_fixture.h"

namespace ld = game::media;
using test_support::MediaFixture;

namespace {

// Three events linked by hand at kFiles, 0x100 apart, with ids 4, 5 and 6 and loading 0, 1 and 0.
void link_events(MediaFixture& f) {
    const int32_t ids[] = {4, 5, 6};
    for (uint32_t i = 0; i < 3; ++i) {
        ld::TalkEvent& event = f.at<ld::TalkEvent>(MediaFixture::kFiles + i * 0x100);
        event.id = ids[i];
        event.loading = i == 1 ? 1 : 0;
        event.next = i < 2 ? MediaFixture::kFiles + (i + 1) * 0x100 : 0;
    }
    f.loader().talk_events = MediaFixture::kFiles;
}

}  // namespace

TEST_CASE("media: a talk event is loaded when the event with its id has loading 0") {
    MediaFixture f;
    link_events(f);
    CHECK(ld::talk_is_loaded(&f.loader(), 4) == 1u);   // the first event
    CHECK(ld::talk_is_loaded(&f.loader(), 5) == 0u);   // still loading
    CHECK(ld::talk_is_loaded(&f.loader(), 6) == 1u);   // the last event
}

TEST_CASE("media: asking about a talk event that is not in the list stops the program") {
    MediaFixture f;
    // The original reads the loading flag of the null link's event, [0 + 0xCC], which faults.
    CHECK(test_support::stop_message([&] { ld::talk_is_loaded(&f.loader(), 4); }).find("0x00038B10") !=
          std::string::npos);
    link_events(f);
    CHECK(test_support::stop_message([&] { ld::talk_is_loaded(&f.loader(), 7); }).find("0x00038B10") !=
          std::string::npos);
}
