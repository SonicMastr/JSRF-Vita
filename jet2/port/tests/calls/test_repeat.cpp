// An object like the one before played again from one record (calls/repeat.h, spec M73): the list played with repeats
// has the same device calls with the same arguments and state as the list made in full, at the ring's end too, with a
// ring too small for the records, with a wait in between, and with state left over from before the run.
#include <string.h>

#include <string>
#include <vector>

#include "recording.h"
#include "repeat.h"
#include "sizes.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using jet2::calls::RecordType;
using test::Engine;
using test::LowMemory;
using test::Matrix;
using test::Resource;

namespace {

constexpr uint32_t kStride = 16;
constexpr uint32_t kList = 5;   // D3DPT_TRIANGLELIST
constexpr uint32_t kWorld = 6, kTexture1 = 3;
constexpr uint32_t kCreated = 0x01000001, kRefOne = 1;

struct Buffers {
    LowMemory memory;
    Resource vertices{kCreated, 0, 0}, indices{kRefOne, 0, 0};
    Buffers() {
        memory.number();
        for (uint32_t i = 512; i < LowMemory::kBytes / 2; i++)
            reinterpret_cast<uint16_t*>(memory.bytes())[i] = static_cast<uint16_t>(i * 7 % 20);
        vertices.data = memory.address();
        indices.data = memory.address() + 1024;
    }
};

// One object of a list, as a pickup draws: two meshes, the first of two parts (the second part's world matrix is the
// same, so only the first records it), a texture matrix made of the light, state words set before a draw and put back
// after it, a material, and a write after the last draw.
struct Object {
    Matrix first, second;
    float light = 0.5f;
    bool constants = false;   // writes a vertex shader constant, which an object with a program would
};

Object object_at(int i) {
    Object o;
    o.first = test::numbered_matrix(100.0f + 100.0f * static_cast<float>(i));
    o.second = test::numbered_matrix(2000.0f + 100.0f * static_cast<float>(i));
    return o;
}

// Out of line: the draws' callers, which the records carry, are then the same from every place an object is drawn.
__attribute__((noinline)) void draw(Buffers& buffers, const Object& o) {
    Matrix texture_matrix = test::numbered_matrix(o.light);
    D3D__TextureState[1][21] = 2;
    D3DDevice_SetTexture(1, test::pointer(0x9000));
    D3DDevice_SetTransform(kTexture1, &texture_matrix);
    D3DDevice_SetTransform(kWorld, &o.first);
    D3DDevice_SetTexture(0, test::pointer(0x1000));
    jet2_draw_mesh(&buffers.vertices, &buffers.indices, kStride, kList, 6, 0);
    D3D__TextureState[1][21] = 0;
    D3D__RenderState[57] = 1;   // lighting on for the second part
    uint8_t material[jet2::calls::kMaterialBytes];
    memset(material, 7, sizeof material);
    D3DDevice_SetMaterial(material);
    D3DDevice_SetTransform(kWorld, &o.first);
    jet2_draw_mesh(&buffers.vertices, &buffers.indices, kStride, kList, 3, 6);
    D3D__RenderState[57] = 0;
    D3DDevice_SetTransform(kWorld, &o.second);
    D3DDevice_SetTexture(0, test::pointer(0x2000));
    D3DDevice_SetTexture(1, nullptr);
    if (o.constants) D3DDevice_SetVertexShaderConstant(1, o.first.m, 1);
    jet2_draw_mesh(&buffers.vertices, &buffers.indices, kStride, kList, 9, 0);
    D3D__TextureState[1][28] = 0x10000;   // written after the last draw only
}

std::vector<float> world_of(const Object& o) {
    std::vector<float> world(32);
    memcpy(world.data(), o.first.m, 64);
    memcpy(world.data() + 16, o.second.m, 64);
    return world;
}

struct Outcome {
    std::vector<std::string> lines;   // the device layer's calls, with arguments and state
    int repeated = 0, refused = 0, differing = 0;
    uint64_t repeat_records = 0, record_bytes = 0;
    int last_refusal = 0;
};

struct Run {
    Mode mode = Mode::Thread;
    uint32_t ring_bytes = 4096;
    bool repeat = true;
    bool check = false;              // every repeat is made in full as well and compared (JET2_M73_CHECK)
    int wait_before = -1;            // a waiting entry before this object
    int buffers_change_before = -1;  // a buffer change before this object
    void (*before)() = nullptr;      // state left over from before the run
};

// One set of buffers for every run: two runs' draws name the same memory.
Buffers& shared_buffers() {
    static Buffers buffers;
    return buffers;
}

Outcome play(const Run& run, const std::vector<Object>& list) {
    Buffers& buffers = shared_buffers();
    test::Platform platform;
    fake::reset();
    jet2::calls::start(jet2::calls::Options{run.mode, run.ring_bytes}, &platform);
    Outcome out;
    if (run.before) run.before();
    bool kept = false;
    for (size_t i = 0; i < list.size(); i++) {
        const Object& o = list[i];
        if (static_cast<int>(i) == run.wait_before) jet2_calls_enter_waiting(0);
        if (static_cast<int>(i) == run.buffers_change_before) jet2::calls::buffers_changed();
        const std::vector<float> world = world_of(o);
        // The third object is the one kept: the second's records may still say a word that was written only after the
        // first's last draw (the device has it by the third).
        if (!run.repeat || i < 2) {
            draw(buffers, o);
            continue;
        }
        if (!kept) {
            jet2_calls_keep_begin(0);
            draw(buffers, o);
            const int status = jet2_calls_keep_end(world.data(), 2, 0);
            kept = status == JET2_REPEAT_OK;
            if (!kept) out.last_refusal = status;
            continue;
        }
        const int status = run.check ? jet2_calls_repeat_would(world.data(), 2) : jet2_calls_repeat(world.data(), 2);
        if (status != JET2_REPEAT_OK) {
            out.refused++;
            out.last_refusal = status;
            kept = false;
            draw(buffers, o);   // in full; the next one is kept
            continue;
        }
        out.repeated++;
        if (run.check) {
            jet2_calls_keep_begin(1);
            draw(buffers, o);
            jet2_calls_keep_end(world.data(), 2, 1);
        }
    }
    D3DDevice_DrawVertices(4, 0, 3);   // the draw after the list: what the list left is what it sees
    out.repeat_records = jet2::calls::counters().records_by_type[static_cast<uint32_t>(RecordType::kRepeat)];
    out.record_bytes = jet2::calls::counters().record_bytes;
    jet2::calls::stop();
    out.differing = static_cast<int>(jet2_calls_repeat_differing());
    out.lines = fake::device_lines();
    return out;
}

std::vector<Object> list_of(int count) {
    std::vector<Object> list;
    for (int i = 0; i < count; i++) list.push_back(object_at(i));
    return list;
}

Outcome full(const Run& run, const std::vector<Object>& list) {
    Run plain = run;
    plain.repeat = false;
    plain.check = false;
    return play(plain, list);
}

// The device layer's calls without the line of which caller: the draws' return addresses are the test's two loops.
std::vector<std::string> callerless(std::vector<std::string> lines) {
    for (std::string& line : lines) {
        const size_t at = line.find(" caller=");
        if (at != std::string::npos) {
            const size_t end = line.find(' ', at + 1);
            line.erase(at, end == std::string::npos ? std::string::npos : end - at);
        }
    }
    return lines;
}

// Where two lists of calls first differ, for the failure's message.
std::string first_difference(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    for (size_t i = 0; i < a.size() || i < b.size(); i++) {
        const std::string x = i < a.size() ? a[i] : "(none)", y = i < b.size() ? b[i] : "(none)";
        if (x != y) return "call " + std::to_string(i) + ": repeated " + x + " / full " + y;
    }
    return "equal";
}

void dirty_state() {
    D3D__RenderState[57] = 1;
    D3D__RenderState[20] = 33;
    D3D__TextureState[1][21] = 5;
    D3D__TextureState[1][28] = 77;   // the word written after the objects' last draw only
    D3DDevice_SetTexture(1, test::pointer(0x7777));
    D3DDevice_SetTexture(0, test::pointer(0x1000));
    Matrix world = test::numbered_matrix(5.0f);
    D3DDevice_SetTransform(kWorld, &world);
}

}  // namespace

TEST_CASE("repeat: the list played with repeats makes the same calls with the same arguments and state") {
    const std::vector<Object> list = list_of(6);
    Run run;
    const Outcome repeated = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(repeated.repeated == 3);
    CHECK(repeated.repeat_records == 3);
    CHECK(repeated.refused == 0);
    CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
    CHECK(repeated.record_bytes < whole.record_bytes);
}

TEST_CASE("repeat: at the ring's end, many times round") {
    const std::vector<Object> list = list_of(60);
    Run run;
    const Outcome repeated = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(repeated.repeated == 57);
    CHECK(repeated.record_bytes > 2 * run.ring_bytes);
    CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
}

TEST_CASE("repeat: state left dirty before the run changes nothing") {
    const std::vector<Object> list = list_of(5);
    Run run;
    run.before = dirty_state;
    const Outcome repeated = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(repeated.repeated == 2);
    CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
}

TEST_CASE("repeat: a waiting call or a buffer change between two objects ends the keep") {
    const std::vector<Object> list = list_of(7);
    for (bool wait : {true, false}) {
        CAPTURE(wait);
        Run run;
        (wait ? run.wait_before : run.buffers_change_before) = 4;
        const Outcome repeated = play(run, list);
        const Outcome whole = full(run, list);
        CHECK(repeated.refused == 1);
        CHECK(repeated.last_refusal == JET2_REPEAT_CALLS);
        CHECK(repeated.repeated == 2);   // objects 3 and 6: 2 and 5 are kept, 4 is refused
        CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
    }
}

TEST_CASE("repeat: a ring too small for the repeat record, or for a record of the object") {
    const std::vector<Object> list = list_of(5);
    for (uint32_t ring : {256u, 64u}) {
        CAPTURE(ring);
        Run run;
        run.ring_bytes = ring;
        const Outcome repeated = play(run, list);
        const Outcome whole = full(run, list);
        CHECK(repeated.repeated == 0);
        CHECK(repeated.last_refusal == JET2_REPEAT_CALLS);
        CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
    }
}

TEST_CASE("repeat: matrices that would be left out differently are not repeated") {
    std::vector<Object> list = list_of(6);
    list[3].second = list[3].first;   // its second mesh records no world matrix
    Run run;
    const Outcome repeated = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(repeated.refused == 1);
    CHECK(repeated.last_refusal == JET2_REPEAT_PATTERN);
    CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
}

TEST_CASE("repeat: an object whose records point elsewhere or are of another kind is not kept") {
    std::vector<Object> list = list_of(5);
    for (Object& o : list) o.constants = true;
    Run run;
    const Outcome repeated = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(repeated.repeated == 0);
    CHECK(repeated.last_refusal == JET2_REPEAT_RECORDS);
    CHECK(first_difference(callerless(repeated.lines), callerless(whole.lines)) == "equal");
}

TEST_CASE("repeat: the keep refuses matrices that are not the ones the object recorded") {
    Buffers buffers;
    Engine engine(Mode::Thread);
    const Object a = object_at(0), b = object_at(1);
    draw(buffers, a);
    jet2_calls_keep_begin(0);
    draw(buffers, b);
    std::vector<float> wrong = world_of(b);
    wrong[16] += 1.0f;
    CHECK(jet2_calls_keep_end(wrong.data(), 2, 0) == JET2_REPEAT_RECORDS);
    CHECK(jet2_calls_repeat(world_of(object_at(2)).data(), 2) != JET2_REPEAT_OK);
}

TEST_CASE("repeat: the game thread's world matrix is the object's last, as after the full draw") {
    Buffers buffers;
    Engine engine(Mode::Thread);
    const Object a = object_at(0), b = object_at(1), c = object_at(2);
    draw(buffers, a);
    jet2_calls_keep_begin(0);
    draw(buffers, b);
    REQUIRE(jet2_calls_keep_end(world_of(b).data(), 2, 0) == JET2_REPEAT_OK);
    REQUIRE(jet2_calls_repeat(world_of(c).data(), 2) == JET2_REPEAT_OK);
    Matrix now{};
    D3DDevice_GetTransform(kWorld, &now);
    CHECK(memcmp(now.m, c.second.m, 64) == 0);
}

TEST_CASE("repeat: in check mode the full draw is compared with the kept records, matrices apart") {
    const std::vector<Object> list = list_of(6);
    Run run;
    run.check = true;
    const Outcome checked = play(run, list);
    const Outcome whole = full(run, list);
    CHECK(checked.repeated == 3);
    CHECK(checked.repeat_records == 0);
    CHECK(checked.differing == 0);
    CHECK(first_difference(callerless(checked.lines), callerless(whole.lines)) == "equal");

    std::vector<Object> other = list;
    other[3].light = 0.25f;   // the texture matrix differs: not a repeat of the kept one
    const Outcome differing = play(run, other);
    CHECK(differing.differing >= 1);
}

TEST_CASE("repeat: nothing is repeated in inline and check mode") {
    for (Mode mode : {Mode::Inline, Mode::Check}) {
        CAPTURE(static_cast<int>(mode));
        Engine engine(mode);
        CHECK(jet2_calls_repeat_ready() == 0);
        jet2_calls_keep_begin(0);
        const float world[32] = {};
        CHECK(jet2_calls_keep_end(world, 2, 0) == JET2_REPEAT_CALLS);
        CHECK(jet2_calls_repeat(world, 2) == JET2_REPEAT_CALLS);
        CHECK(fake::device_calls().empty());
    }
    Engine engine(Mode::Thread);
    CHECK(jet2_calls_repeat_ready() == 1);
}
