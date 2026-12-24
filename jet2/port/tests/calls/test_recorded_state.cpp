// A call that says what the game thread last recorded is left out of the ring (calls/recorded_state.h, spec M33): the
// device layer only stores what it says. Everything that may change that state on the device layer's side makes the next
// call be recorded again.
#include <stdint.h>

#include <string>
#include <vector>

#include "../../profile/ab_switch.h"
#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;
using test::LowMemory;
using test::Matrix;
using test::numbered_matrix;
using test::pointer;
using test::Resource;

namespace {

// The device layer's calls of one name, in order, once the device thread has played everything.
size_t played(const char* name) {
    jet2_calls_wait_played();
    size_t count = 0;
    for (const std::string& text : fake::device_texts())
        if (text.find(name) == 0) count++;
    return count;
}

// Records without the wait that would forget: the ring holds them until the next played().
void say_everything_twice(Resource& buffer, const Matrix& world) {
    for (int i = 0; i < 2; i++) {
        D3DDevice_SetTexture(0, pointer(0x1000));
        D3DDevice_SetStreamSource(0, &buffer, 12);
        D3DDevice_SetIndices(&buffer, 5);
        D3DDevice_SetTransform(6, world.m);
    }
}

constexpr const char* kKinds[] = {"D3DDevice_SetTexture ", "D3DDevice_SetStreamSource ", "D3DDevice_SetIndices ",
                                  "D3DDevice_SetTransform "};

}  // namespace

TEST_CASE("left out: a repeated call reaches the device layer once, and a changed one again") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    Engine engine(Mode::Thread);
    Resource buffer{1, 0x2000, 0};
    Matrix world = numbered_matrix(1);
    say_everything_twice(buffer, world);
    for (const char* kind : kKinds) CHECK_MESSAGE(played(kind) == 1, kind);

    // the wait above forgot: said once more, then repeated without a wait, then changed
    say_everything_twice(buffer, world);
    D3DDevice_SetTexture(0, pointer(0x1004));
    D3DDevice_SetTexture(1, pointer(0x1004));   // another stage
    D3DDevice_SetStreamSource(0, &buffer, 16);   // another stride
    D3DDevice_SetStreamSource(1, &buffer, 16);   // another stream
    D3DDevice_SetIndices(&buffer, 6);
    world.m[15] += 1;                            // the last word alone
    D3DDevice_SetTransform(6, world.m);
    D3DDevice_SetTransform(0, world.m);          // another state
    CHECK(played("D3DDevice_SetTexture ") == 4);
    CHECK(played("D3DDevice_SetStreamSource ") == 4);
    CHECK(played("D3DDevice_SetIndices ") == 3);
    CHECK(played("D3DDevice_SetTransform ") == 4);
}

TEST_CASE("left out: the index buffer's memory is part of what SetIndices says") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource indices{1, memory.address(), 0};
    D3DDevice_SetIndices(&indices, 0);
    indices.data = memory.address() + 64;
    D3DDevice_SetIndices(&indices, 0);
    D3DDevice_SetIndices(&indices, 0);
    CHECK(played("D3DDevice_SetIndices ") == 2);
    CHECK(D3D__IndexData == reinterpret_cast<uint32_t*>(memory.bytes() + 64));
}

TEST_CASE("left out: above stream 0, the buffer's memory is part of what SetStreamSource says") {
    // a buffer bound there is marked as read by reference (buffers.h), which a changed Data needs again
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    D3DDevice_SetStreamSource(1, &buffer, 16);
    buffer.data = memory.address() + 64;
    D3DDevice_SetStreamSource(1, &buffer, 16);
    D3DDevice_SetStreamSource(1, &buffer, 16);
    CHECK(played("D3DDevice_SetStreamSource ") == 2);
}

TEST_CASE("left out: the projection is recorded every time") {
    Engine engine(Mode::Thread);
    const Matrix projection = numbered_matrix(3);
    D3DDevice_SetTransform(1, projection.m);
    D3DDevice_SetTransform(1, projection.m);
    CHECK(played("D3DDevice_SetTransform ") == 2);
}

TEST_CASE("left out: after a release that frees, the same texture is recorded again") {
    Engine engine(Mode::Thread);
    Resource texture{1, 0x3000, 0};
    D3DDevice_SetTexture(0, &texture);
    D3DResource_Release(&texture);   // the last reference: Jet2's empties the stage
    D3DDevice_SetTexture(0, &texture);
    CHECK(played("D3DDevice_SetTexture ") == 2);
}

TEST_CASE("left out: nothing is left out in inline mode") {
    Engine engine(Mode::Inline);
    Resource buffer{1, 0x2000, 0};
    say_everything_twice(buffer, numbered_matrix(1));
    for (const char* kind : kKinds) CHECK_MESSAGE(played(kind) == 2, kind);
}

TEST_CASE("left out: with JET2_M33_SAME_STATE=0 every call is recorded, and switching on leaves out at once") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case counts SetTexture records
    Engine engine(Mode::Thread);
    Resource buffer{1, 0x2000, 0};
    {
        test::Environment off("JET2_M33_SAME_STATE", "0");
        jet2::ab::start([](const char*) {});
        say_everything_twice(buffer, numbered_matrix(1));
    }
    jet2::ab::start([](const char*) {});   // on again, for this test and those after it
    // what was recorded while off is what the device layer has: switched on, the same is left out at once
    D3DDevice_SetTexture(0, pointer(0x1000));
    D3DDevice_SetStreamSource(0, &buffer, 12);
    D3DDevice_SetIndices(&buffer, 5);
    D3DDevice_SetTransform(6, numbered_matrix(1).m);
    for (const char* kind : kKinds) CHECK_MESSAGE(played(kind) == 2, kind);
}
