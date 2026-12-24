// The textures the game thread holds back until a draw (calls/held_textures.h, spec M33): SetTexture only stores, and
// before a draw the stages that differ from what the device layer has are bound, in the record of the draw's state
// words.
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

#include "../../profile/ab_switch.h"
#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "records.h"
#include "recording.h"
#include "test_engine.h"

using jet2::calls::Mode;
using jet2::calls::RecordType;
using test::Engine;

namespace {

void* texture(uintptr_t value) { return reinterpret_cast<void*>(value); }

std::string bound(uint32_t stage, uintptr_t value) {
    char text[64];
    snprintf(text, sizeof text, "D3DDevice_SetTexture 0x%x 0x%x", stage, static_cast<uint32_t>(value));
    return text;
}

// The device layer's binds, in order, once the device thread has played everything.
std::vector<std::string> binds() {
    jet2_calls_wait_played();
    std::vector<std::string> calls;
    for (const std::string& text : fake::device_texts())
        if (text.find("D3DDevice_SetTexture") == 0) calls.push_back(text);
    return calls;
}

uint32_t texture_records() {
    return jet2::calls::counters().records_by_type[static_cast<uint32_t>(RecordType::kSetTexture)];
}

void draw() { D3DDevice_DrawVertices(4, 0, 3); }

}  // namespace

TEST_CASE("held textures: a draw gets each stage's last texture, and one set and set back is not bound") {
    Engine engine(Mode::Thread);
    D3DDevice_SetTexture(0, texture(0x100));
    D3DDevice_SetTexture(0, texture(0x200));
    D3DDevice_SetTexture(3, texture(0x300));
    draw();
    CHECK(binds() == std::vector<std::string>{bound(0, 0x200), bound(3, 0x300)});
    draw();   // the wait forgot what was recorded, and nothing was set since
    D3DDevice_SetTexture(0, texture(0x400));
    D3DDevice_SetTexture(0, texture(0x200));
    draw();
    D3DDevice_SetTexture(0, texture(0x200));
    D3DDevice_SetTexture(1, nullptr);
    draw();
    CHECK(binds() == std::vector<std::string>{bound(0, 0x200), bound(3, 0x300), bound(0, 0x200), bound(1, 0)});
    CHECK(texture_records() == 0);
}

TEST_CASE("held textures: a wait binds what is held before the caller goes on") {
    Engine engine(Mode::Thread);
    D3DDevice_SetTexture(2, texture(0x100));
    CHECK(binds() == std::vector<std::string>{bound(2, 0x100)});
}

TEST_CASE("held textures: they are bound with a draw that has state words and with one that has none") {
    Engine engine(Mode::Thread);
    draw();
    D3D__RenderState[3] = 31337;
    D3DDevice_SetTexture(0, texture(0x100));
    draw();
    D3DDevice_SetTexture(0, texture(0x200));
    draw();
    CHECK(binds() == std::vector<std::string>{bound(0, 0x100), bound(0, 0x200)});
    CHECK(jet2dev_RenderState[3] == 31337);
    CHECK(jet2::calls::counters().state_words == 1);   // the textures are not state words
}

TEST_CASE("held textures: with a record a run, or switched off, each is a record, and a held one does not come after") {
    for (const bool one_record : {true, false}) {
        CAPTURE(one_record);
        const test::Environment state("JET2_M33_STATE_ONE", one_record ? "1" : "0");
        jet2::ab::start([](const char*) {});
        Engine engine(Mode::Thread);
        {
            const test::Environment held("JET2_M33_HELD_TEXTURES", "1");
            jet2::ab::start([](const char*) {});
            D3DDevice_SetTexture(0, texture(0x100));
        }
        {
            const test::Environment held("JET2_M33_HELD_TEXTURES", "0");   // as when a run alternates
            jet2::ab::start([](const char*) {});
            D3DDevice_SetTexture(0, texture(0x200));
            draw();
            CHECK(binds() == std::vector<std::string>{bound(0, 0x200)});
            CHECK(texture_records() == 1);
        }
    }
    jet2::ab::start([](const char*) {});
}
