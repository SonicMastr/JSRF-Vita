// thread mode (spec M30-D3, D7): the entry points record, a device thread plays. It reaches the device layer with the
// same calls in the same order with the same bytes as inline mode, and the game thread can wait for it.
//
// CALLS_STRESS_CALLS sets how many calls the long script makes (20000 without it).
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "../../profile/ab_switch.h"
#include "doctest.h"
#include "entry_points.h"
#include "game_side.h"
#include "recording.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::bound_targets;
using test::Engine;
using test::eventually;
using test::kDynamicStride;
using test::LowMemory;
using test::make_dynamic;
using test::returns_while_held;
using test::Matrix;
using test::pointer;
using test::Resource;

namespace {

// The game's memory the script reads and writes. One object, so that both runs hand the device layer the same pointers.
struct ScriptMemory {
    uint8_t vertices[4096];
    float constants[96 * 4];
    Matrix matrix;
    uint16_t indices[256];
    Resource buffers[4];
    uint32_t light[26], material[17], viewport[6];
    int32_t rects[3][4];
    int vtables[3], objects[3];
    // the constants of the call before, which the game often says again
    float said[96 * 4];
    int32_t first;
    uint32_t registers;
};
ScriptMemory s_memory;

void fill(std::mt19937& random, void* to, size_t bytes) {
    uint8_t* at = static_cast<uint8_t*>(to);
    for (size_t i = 0; i < bytes; i++) at[i] = static_cast<uint8_t>(random());
}

// One recorded call of a seeded choice. What the caller keeps owning (vertices, constants, matrices...) is overwritten
// right after the call, as the game may.
void script_call(std::mt19937& random) {
    ScriptMemory& memory = s_memory;
    const uint32_t a = random() % 16, b = random() % 16;
    switch (random() % 21) {
    case 0: D3DDevice_DrawVertices(a, b, random() % 100); break;
    case 1: {
        const uint32_t count = random() % 20, stride = 4 * (1 + random() % 8);
        fill(random, memory.vertices, count * stride);
        D3DDevice_DrawVerticesUP(a, count, memory.vertices, stride);
        fill(random, memory.vertices, count * stride);
        break;
    }
    case 2: {
        // the game changes index memory only after announcing it (spec M30-D8)
        jet2_calls_before_announcement();
        memory.indices[random() % 256] = static_cast<uint16_t>(random());
        D3DDevice_DrawIndexedVertices(a, 1 + random() % 256, memory.indices);
        break;
    }
    case 3: D3DDevice_Begin(a); break;
    case 4: D3DDevice_SetVertexData2f(static_cast<int32_t>(a) - 8, float(b), float(a)); break;
    case 5: D3DDevice_SetVertexData4f(static_cast<int32_t>(a) - 8, float(b), float(a), float(b + 1), 0.5f); break;
    case 6: D3DDevice_End(); break;
    case 7:
        // every third time the matrix of the time before, to one of few states, as the game says the world matrix again
        if (random() % 3) fill(random, &memory.matrix, sizeof memory.matrix);
        D3DDevice_SetTransform(random() % (random() % 2 ? 2 : 12), &memory.matrix);
        break;
    case 8: D3DDevice_SetTexture(random() % 4, pointer(0x1000 + a * 64)); break;
    // the engine reads a bound buffer's header (spec M30-D13), so these are resources
    case 9: D3DDevice_SetStreamSource(random() % 4, random() % 5 ? &memory.buffers[a % 4] : nullptr, 4 * b); break;
    case 10: D3DDevice_SetIndices(random() % 5 ? &memory.buffers[a % 4] : nullptr, b); break;
    case 11: D3DDevice_SetVertexShader(random() % 2 ? random() : 0x100 + a % 2); break;
    case 12: {
        // every third time the registers and the values of the time before, sometimes with one row changed
        if (random() % 3 || !memory.registers) {
            memory.first = static_cast<int32_t>(random() % 220) - 110;
            memory.registers = random() % 97;
            fill(random, memory.said, sizeof memory.said);
        } else if (random() % 2) {
            fill(random, memory.said + 4 * (random() % memory.registers), 16);
        }
        memcpy(memory.constants, memory.said, sizeof memory.said);
        D3DDevice_SetVertexShaderConstant(memory.first, memory.constants, memory.registers);
        fill(random, memory.constants, sizeof memory.constants);
        break;
    }
    case 13: D3DDevice_SetShaderConstantMode(a); break;
    case 14:
        fill(random, memory.light, sizeof memory.light);
        D3DDevice_SetLight(a, random() % 8 ? memory.light : nullptr);
        fill(random, memory.light, sizeof memory.light);
        break;
    case 15: D3DDevice_LightEnable(a, static_cast<int32_t>(b & 1)); break;
    case 16:
        fill(random, memory.material, sizeof memory.material);
        D3DDevice_SetMaterial(memory.material);
        fill(random, memory.material, sizeof memory.material);
        break;
    case 17:
        fill(random, memory.viewport, sizeof memory.viewport);
        D3DDevice_SetViewport(memory.viewport);
        fill(random, memory.viewport, sizeof memory.viewport);
        break;
    case 18: {
        const uint32_t count = random() % 4;
        fill(random, memory.rects, sizeof memory.rects);
        D3DDevice_Clear(count, count ? memory.rects : nullptr, a, b, float(a) / 16, b);
        fill(random, memory.rects, sizeof memory.rects);
        break;
    }
    case 19: HostBackdrop(static_cast<int>(a & 1)); break;
    default: HostEndScene(); break;
    }
}

// A game: recorded calls, the state words it writes between them, the draw's action it changes and, every 300 calls, a
// call that waits.
void run_script(uint32_t calls) {
    std::mt19937 random(1234);
    memset(&s_memory, 0, sizeof s_memory);
    for (int i = 0; i < 4; i++) s_memory.buffers[i] = Resource{1, 0x100u * (i + 1), 0};
    for (uint32_t i = 0; i < calls; i++) {
        if (i % 300 == 299) jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
        if (random() % 5 == 0) D3D__RenderState[random() % 146] = random() % 4;
        if (random() % 7 == 0) D3D__TextureState[random() % 4][random() % 32] = random() % 4;
        if (random() % 11 == 0) {
            const int action = static_cast<int>(random() % 3);
            fake::set_draw_action(action - 1, &s_memory.vtables[action], &s_memory.objects[random() % 3]);
        }
        script_call(random);
    }
}

uint32_t script_calls() {
    const char* wanted = getenv("CALLS_STRESS_CALLS");
    return wanted ? static_cast<uint32_t>(strtoul(wanted, nullptr, 10)) : 20000;
}

struct Run {
    std::vector<std::string> device, game;
    bool some_off_the_game_thread = false;
};

Run run_in(Mode mode, uint32_t calls) {
    Engine engine(mode);
    REQUIRE(jet2::calls::mode() == mode);
    run_script(calls);
    jet2::calls::stop();
    Run run;
    run.device = fake::device_lines();
    for (const fake::Call& call : fake::game_calls()) run.game.push_back(call.text);
    for (const fake::Call& call : fake::device_calls()) run.some_off_the_game_thread |= !call.on_game_thread;
    return run;
}

void check_same(const std::vector<std::string>& one, const std::vector<std::string>& other) {
    CHECK(one.size() == other.size());
    for (size_t i = 0; i < one.size() && i < other.size(); i++) {
        if (one[i] == other[i]) continue;
        CAPTURE(i);
        CHECK(one[i] == other[i]);
        return;
    }
}

// The calls that only store (calls/recorded_state.h) taken out of the device layer's log, and what they had stored put
// behind every other line: what each of those found bound. The constants' calls, whose rows are held back until a draw
// (held_constants.h), are taken out too: each draw's line says what the registers held.
std::vector<std::string> what_each_call_found(const std::vector<std::string>& lines) {
    std::map<std::string, std::string> bound;
    std::vector<std::string> found;
    for (const std::string& line : lines) {
        const std::string said = line.substr(0, line.find(" | "));
        const std::string name = said.substr(0, said.find(' '));
        const bool by_index = name == "D3DDevice_SetStreamSource" || name == "D3DDevice_SetTransform";
        if (by_index || name == "D3DDevice_SetIndices" || name == "D3DDevice_SetVertexShader") {
            const std::string key = by_index ? said.substr(0, said.find(' ', name.size() + 1)) : name;
            bound[key] = said;
            continue;
        }
        if (name == "D3DDevice_SetVertexShaderConstant" || name == "D3DDevice_SetTexture") continue;
        std::string with = line;
        for (const auto& entry : bound) with += " & " + entry.second;
        found.push_back(with);
    }
    return found;
}

// The game's half of SetTransform does something for the projection alone (Jet2's widens the view volume for it), and
// is not made where a transform is left out: its other calls are taken out of the game's log.
std::vector<std::string> without_no_op_halves(const std::vector<std::string>& lines) {
    std::vector<std::string> left;
    for (const std::string& line : lines)
        if (line.find("SetTransform_game ") != 0 || line.find("SetTransform_game 0x1 ") == 0) left.push_back(line);
    return left;
}

// The script with JET2_M33_SAME_STATE, JET2_M33_CONSTANTS, JET2_M33_HELD_TEXTURES and JET2_M33_SAME_SHADER as given,
// "0" or "1".
Run run_with_repeats_left_out(const char* left_out, Mode mode, uint32_t calls) {
    const test::Environment switched("JET2_M33_SAME_STATE", left_out);
    const test::Environment held("JET2_M33_CONSTANTS", left_out);
    const test::Environment textures("JET2_M33_HELD_TEXTURES", left_out);
    const test::Environment shaders("JET2_M33_SAME_SHADER", left_out);
    jet2::ab::start([](const char*) {});
    return run_in(mode, calls);
}

}  // namespace

TEST_CASE("thread: with repeated calls left out, every other call finds bound what it finds inline") {
    const uint32_t calls = script_calls();
    const Run inline_run = run_with_repeats_left_out("1", Mode::Inline, calls);
    const Run thread_run = run_with_repeats_left_out("1", Mode::Thread, calls);
    jet2::ab::start([](const char*) {});
    CHECK(thread_run.device.size() < inline_run.device.size());   // some were left out
    check_same(what_each_call_found(inline_run.device), what_each_call_found(thread_run.device));
    check_same(without_no_op_halves(inline_run.game), without_no_op_halves(thread_run.game));
}

TEST_CASE("thread: a script of calls reaches the device layer in the order and with the bytes of inline") {
    const uint32_t calls = script_calls();
    const Run inline_run = run_with_repeats_left_out("0", Mode::Inline, calls);
    const Run thread_run = run_with_repeats_left_out("0", Mode::Thread, calls);
    jet2::ab::start([](const char*) {});
    CHECK(inline_run.device.size() > calls / 2);
    CHECK_FALSE(inline_run.some_off_the_game_thread);
    CHECK(thread_run.some_off_the_game_thread);   // the device thread really played it
    check_same(inline_run.device, thread_run.device);
    check_same(inline_run.game, thread_run.game);
}

TEST_CASE("thread: a draw too large for the ring waits and is made on the game thread") {
    Engine engine(Mode::Thread);
    static uint8_t data[200 * 24];
    for (size_t i = 0; i < sizeof data; i++) data[i] = static_cast<uint8_t>(i);
    const std::string expected = "D3DDevice_DrawVerticesUP 0x5 0xc8 0x18" + fake::bytes_text(data, sizeof data);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_DrawVerticesUP(5, 200, data, 24);   // 4800 bytes: a record is at most half the 4 KB ring
    memset(data, 0, sizeof data);
    REQUIRE(fake::device_calls().size() == 2);
    CHECK(fake::device_calls()[1].text == expected);
    CHECK(fake::device_calls()[1].on_game_thread);
    CHECK(fake::device_calls()[1].caller != nullptr);
}

TEST_CASE("thread: a waiting entry returns when every earlier call has been played") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case fills the ring with SetTexture records
    Engine engine(Mode::Thread);
    fake::hold_draws(true);
    for (uint32_t i = 0; i < 100; i++) D3DDevice_SetTexture(0, pointer(i));
    D3DDevice_DrawVertices(4, 0, 3);
    std::thread releaser([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        fake::hold_draws(false);
    });
    D3D__RenderState[9] = 3;
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    CHECK(fake::device_calls().size() == 101);
    CHECK(jet2dev_RenderState[9] == 3);
    releaser.join();
}

TEST_CASE("thread: an announcement waits on the game thread and not on any other") {
    Engine engine(Mode::Thread);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 3);
    std::atomic<bool> returned{false};
    std::thread other([&] {
        jet2_calls_before_announcement();
        returned = true;
    });
    const bool at_once = eventually([&] { return returned.load(); });
    if (!at_once) fake::hold_draws(false);   // so that the thread can be joined
    other.join();
    CHECK(at_once);

    D3D__RenderState[5] = 1;
    std::thread releaser([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        fake::hold_draws(false);
    });
    jet2_calls_before_announcement();
    CHECK(fake::device_calls().size() == 1);
    CHECK(jet2dev_RenderState[5] == 0);   // an announcement is not a sync point
    releaser.join();
    for (const std::string& line : engine.platform.lines()) CHECK(line.find("off the game thread") == std::string::npos);
}

TEST_CASE("thread: without a fourth core the engine runs as inline") {
    fake::reset();
    test::Platform platform;
    platform.has_fourth_core = false;
    jet2::calls::start(jet2::calls::Options{Mode::Thread, 4096}, &platform);
    CHECK(jet2::calls::mode() == Mode::Inline);
    CHECK(platform.lines() == std::vector<std::string>{"calls: mode inline (thread asked: no fourth core)"});
    D3DDevice_SetTexture(1, pointer(0x10));
    REQUIRE(fake::device_calls().size() == 1);
    CHECK(fake::device_calls()[0].on_game_thread);
    jet2::calls::stop();
}

TEST_CASE("thread: the device thread runs with the game thread's float control word") {
    fake::reset();
    test::Platform platform;
    platform.game_float_control = 0x01000000u;   // flush-to-zero, as the Vita's FPSCR has it
    jet2::calls::start(jet2::calls::Options{Mode::Thread, 4096}, &platform);
    D3DDevice_DrawVertices(4, 0, 3);
    jet2::calls::stop();
    CHECK(platform.float_control_sets == 1);
    CHECK(platform.device_float_control == 0x01000000u);
    CHECK(platform.lines() == std::vector<std::string>{"calls: mode thread, ring 4 KB"});
}

TEST_CASE("thread: the ring size is rounded up to a power of two") {
    fake::reset();
    test::Platform platform;
    jet2::calls::start(jet2::calls::Options{Mode::Thread, 100 * 1024}, &platform);
    jet2::calls::stop();
    CHECK(platform.lines() == std::vector<std::string>{"calls: mode thread, ring 128 KB"});
}

TEST_CASE("thread: stop returns with the ring played, and twice in a row is harmless") {
    const test::Switched as_records("JET2_M33_HELD_TEXTURES", "0");   // this case fills the ring with SetTexture records
    Engine engine(Mode::Thread);
    for (uint32_t i = 0; i < 500; i++) D3DDevice_SetTexture(0, pointer(i));
    jet2::calls::stop();
    CHECK(fake::device_calls().size() == 500);
    jet2::calls::stop();
    CHECK(jet2::calls::mode() == Mode::Inline);
}

// ---- dynamic vertex buffers (spec M30-D13) --------------------------------------------------------------------------

namespace {

const fake::Call& last_call() { return fake::device_calls().back(); }

uint64_t lock_waits() { return jet2::calls::counters().waits[JET2_WAITING_D3DVertexBuffer_Lock]; }

std::vector<uint8_t> bytes_at(const uint8_t* from, size_t count) { return std::vector<uint8_t>(from, from + count); }

}  // namespace

TEST_CASE("thread: the first lock of a buffer with a header alone waits and answers its data plus the offset") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    D3DDevice_SetTexture(0, pointer(0x40));
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 16, 0, &data, 0);
    CHECK(data == memory.bytes() + 16);
    CHECK(lock_waits() == 1);
    CHECK(jet2::calls::counters().dynamic_locks == 0);
    REQUIRE(fake::device_calls().size() == 2);   // the texture was played before the lock
    CHECK(last_call().text == "D3DVertexBuffer_Lock " + fake::hex_text(&buffer) + " 0x10");
    CHECK(last_call().on_game_thread);
}

TEST_CASE("thread: the lock of a created buffer that no draw has named does not wait, and the replay locks it") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{0x01000001, memory.address(), 0};   // XCOMMON_CREATED: the memory is this buffer's alone
    uint8_t* data = nullptr;
    CHECK(returns_while_held([&] {
        D3DDevice_SetStreamSource(0, &buffer, kDynamicStride);
        D3DDevice_DrawVertices(4, 0, 0);   // no vertices: the draw reads nothing. The device thread is held here
        D3DVertexBuffer_Lock(&buffer, 24, 0, &data, 0);
    }));
    CHECK(data == memory.bytes() + 24);
    CHECK(lock_waits() == 0);
    CHECK(jet2::calls::counters().dynamic_locks == 1);
    fake::hold_draws(false);
    D3DDevice_DrawVertices(4, 0, 3);   // by reference: the next lock waits until it is played
    CHECK(jet2::calls::counters().copied_draws == 0);
    D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);
    CHECK(lock_waits() == 1);
    jet2::calls::stop();
    const std::vector<fake::Call>& calls = fake::device_calls();
    REQUIRE(calls.size() == 5);
    CHECK(calls[2].text == "D3DVertexBuffer_Lock " + fake::hex_text(&buffer) + " 0x18");
    CHECK_FALSE(calls[2].on_game_thread);
    CHECK(calls[3].text == "D3DDevice_DrawVertices 0x4 0x0 0x3");
    CHECK(calls[4].on_game_thread);
}

TEST_CASE("thread: a buffer written again after a draw waits once more, then no more, and the replay locks it") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    CHECK(lock_waits() == 2);
    CHECK(jet2::calls::counters().dynamic_locks == 0);

    uint8_t* data = nullptr;
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);   // the device thread is held here
        D3DVertexBuffer_Lock(&buffer, 24, 0, &data, 0);
    }));
    CHECK(data == memory.bytes() + 24);
    CHECK(lock_waits() == 2);
    CHECK(jet2::calls::counters().dynamic_locks == 1);
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(last_call().text == "D3DVertexBuffer_Lock " + fake::hex_text(&buffer) + " 0x18");
    CHECK_FALSE(last_call().on_game_thread);
}

TEST_CASE("thread: a draw from a dynamic buffer carries its vertices as they were at the call") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    memory.number();
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    D3DDevice_SetVertexShader(0x77);
    const std::vector<uint8_t> original = bytes_at(memory.bytes() + kDynamicStride, 3 * kDynamicStride);
    fake::keep_drawn_vertices(true);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 0);   // the device thread plays nothing after this until it is released
    D3DDevice_DrawVertices(4, 1, 3);
    memset(memory.bytes(), 0, LowMemory::kBytes);
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(last_call().text ==
          "D3DDevice_DrawVerticesUP 0x4 0x3 0xc" + fake::bytes_text(original.data(), original.size()));
    CHECK(last_call().vertices == original);
    CHECK_FALSE(last_call().on_game_thread);
    CHECK(fake::single_stream_asked() == 0x77);
    CHECK(jet2::calls::counters().copied_draws == 1);
    CHECK(jet2::calls::counters().copied_bytes == 3 * kDynamicStride);
}

TEST_CASE("thread: an indexed draw from a dynamic buffer carries the vertices of its range and counts from them") {
    LowMemory memory;
    memory.number();
    Resource buffer{1, memory.address(), 0};
    Resource index_buffer{1, memory.address() + 2048, 0};
    static const uint16_t indices[] = {2, 4, 3, 5, 2};
    const auto draw = [&] {
        D3DDevice_SetIndices(&index_buffer, 3);
        D3DDevice_DrawIndexedVertices(4, 5, indices);
    };
    // what Jet2's draw by reference reads: the vertex 3 + each index
    std::vector<uint8_t> expected;
    for (uint16_t index : indices) {
        const std::vector<uint8_t> vertex = bytes_at(memory.bytes() + (3 + index) * kDynamicStride, kDynamicStride);
        expected.insert(expected.end(), vertex.begin(), vertex.end());
    }
    {
        Engine by_reference;
        D3DDevice_SetStreamSource(0, &buffer, kDynamicStride);
        fake::keep_drawn_vertices(true);
        draw();
        CHECK(last_call().vertices == expected);
    }

    Engine engine(Mode::Thread);
    make_dynamic(buffer);
    fake::keep_drawn_vertices(true);
    draw();
    jet2::calls::stop();
    const uint16_t rebased[] = {0, 2, 1, 3, 0};
    CHECK(last_call().text ==
          "D3DDevice_DrawIndexedVerticesUP 0x4 0x5 0xc" + fake::bytes_text(rebased, sizeof rebased));
    CHECK(last_call().vertices == expected);
    CHECK(jet2::calls::counters().copied_draws == 1);
    CHECK(jet2::calls::counters().copied_bytes == sizeof indices + 4 * kDynamicStride);
}

TEST_CASE("thread: a dynamic draw that reads more than stream 0 waits and is made by reference") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    SUBCASE("a layout of two streams") { fake::set_single_stream(false); }
    SUBCASE("no stride") { D3DDevice_SetStreamSource(0, &buffer, 0); }
    D3DDevice_SetTexture(0, pointer(0x40));   // played before the draw is made
    D3DDevice_DrawVertices(4, 0, 3);
    REQUIRE(fake::device_calls().size() >= 2);
    CHECK(fake::device_calls()[fake::device_calls().size() - 2].text == "D3DDevice_SetTexture 0x0 0x40");
    CHECK(last_call().text == "D3DDevice_DrawVertices 0x4 0x0 0x3");
    CHECK(last_call().on_game_thread);
    const uint16_t indices[] = {0, 1, 2};
    D3DDevice_DrawIndexedVertices(4, 3, indices);
    CHECK(last_call().text.find("D3DDevice_DrawIndexedVertices ") == 0);
    CHECK(last_call().on_game_thread);
    CHECK(jet2::calls::counters().copied_draws == 0);
    CHECK(jet2::calls::counters().reference_draws == 2);   // counted: each of them made the game thread wait
}

TEST_CASE("thread: a copy too large for the ring waits and the draw is made by reference") {
    Engine engine(Mode::Thread);   // a 4 KB ring: a record of at most 2048 bytes
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    D3DDevice_DrawVertices(4, 0, 200);   // 2400 bytes of vertices
    CHECK(last_call().text == "D3DDevice_DrawVertices 0x4 0x0 0xc8");
    CHECK(last_call().on_game_thread);
    CHECK(last_call().caller != nullptr);
    const uint16_t indices[] = {0, 200, 1};   // vertices 0 to 200: 2412 bytes
    D3DDevice_DrawIndexedVertices(4, 3, indices);
    CHECK(last_call().text.find("D3DDevice_DrawIndexedVertices ") == 0);
    CHECK(last_call().on_game_thread);
    CHECK(jet2::calls::counters().copied_draws == 0);
}

TEST_CASE("thread: a draw from a buffer that is not dynamic is recorded by reference") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    D3DDevice_SetStreamSource(0, &buffer, kDynamicStride);
    D3DDevice_DrawVertices(4, 0, 3);
    jet2::calls::stop();
    CHECK(last_call().text == "D3DDevice_DrawVertices 0x4 0x0 0x3");
    CHECK_FALSE(last_call().on_game_thread);
    CHECK(jet2::calls::counters().copied_draws == 0);
}

TEST_CASE("thread: a buffer a stream above 0 named keeps waiting at every lock") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    D3DDevice_SetStreamSource(1, &buffer, kDynamicStride);
    make_dynamic(buffer);   // and it does not become dynamic
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);
    CHECK(lock_waits() == 3);
    CHECK(jet2::calls::counters().dynamic_locks == 0);
    D3DDevice_DrawVertices(4, 0, 3);
    jet2::calls::stop();
    CHECK(last_call().text == "D3DDevice_DrawVertices 0x4 0x0 0x3");
}

// ---- reference counts, render targets and the bars (spec M30-D14, D15) ----------------------------------------------

namespace {

uint64_t waits_of(uint32_t index) { return jet2::calls::counters().waits[index]; }

// The text of the device layer's call `back` calls before the last.
std::string call_before_last(size_t back) {
    const std::vector<fake::Call>& calls = fake::device_calls();
    REQUIRE(calls.size() > back);
    return calls[calls.size() - 1 - back].text;
}

std::string pair_text(const std::string& name, const void* colour, const void* depth) {
    return name + " " + fake::hex_text(colour) + " " + fake::hex_text(depth);
}

}  // namespace

TEST_CASE("thread: a release that leaves references only counts, on the game thread") {
    Engine engine(Mode::Thread);
    Resource resource{0x01000003, 0x1000, 0};   // 3 references; the flags above the count stay
    uint32_t answer = 0;
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        answer = D3DResource_Release(&resource);
    }));
    CHECK(answer == 2);
    CHECK(resource.common == 0x01000002);
    CHECK(waits_of(JET2_WAITING_D3DResource_Release) == 0);
    fake::hold_draws(false);
    jet2::calls::stop();
    for (const fake::Call& call : fake::device_calls()) CHECK(call.text.find("D3DResource_Release") != 0);
}

TEST_CASE("thread: a buffer's last release waits, runs Jet2's and forgets the buffer") {
    Engine engine(Mode::Thread);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    CHECK(D3DResource_Release(&buffer) == 0);
    CHECK(waits_of(JET2_WAITING_D3DResource_Release) == 1);
    CHECK(last_call().text == "D3DResource_Release " + fake::hex_text(&buffer));
    CHECK(last_call().on_game_thread);
    CHECK(jet2::calls::game_copies().stream_buffer == nullptr);   // stream 0 named it
    Resource again{1, memory.address(), 0};   // a new buffer at the same address: nothing is known of it
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&again, 0, 0, &data, 0);
    CHECK(lock_waits() == 3);
    CHECK(jet2::calls::counters().dynamic_locks == 0);
}

TEST_CASE("thread: a release of nothing, or of a count already 0, waits and answers what Jet2's does") {
    Engine engine(Mode::Thread);
    Resource gone{0, 0x1000, 0};
    CHECK(D3DResource_Release(nullptr) == 0);
    CHECK(D3DResource_Release(&gone) == 0);
    CHECK(waits_of(JET2_WAITING_D3DResource_Release) == 2);
    CHECK(fake::device_calls().size() == 2);
}

TEST_CASE("thread: SetRenderTarget takes and drops the references on the game thread, and the replay binds") {
    Engine engine(Mode::Thread);
    Resource a{1, 0x1000, 0}, b{2, 0x2000, 0}, depth{2, 0x3000, 0};
    bound_targets(b, depth);
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        D3DDevice_SetRenderTarget(&a, &depth);
        D3DDevice_DrawVertices(4, 0, 0);
    }));
    CHECK(a.common == 2);
    CHECK(b.common == 1);
    CHECK(depth.common == 2);   // unchanged
    CHECK(waits_of(JET2_WAITING_D3DDevice_SetRenderTarget) == 0);
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(call_before_last(0) == "D3DDevice_DrawVertices 0x4 0x0 0x0");
    CHECK(call_before_last(1) == pair_text("bind_targets", &a, &depth));
    CHECK(call_before_last(2) == "D3DDevice_DrawVertices 0x4 0x0 0x0");
}

TEST_CASE("thread: an old target that only the device held is released after the replay bound the new one") {
    Engine engine(Mode::Thread);
    Resource a{1, 0x1000, 0}, b{1, 0x2000, 0}, depth{2, 0x3000, 0};
    bound_targets(b, depth);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_SetRenderTarget(&a, &depth);
    CHECK(waits_of(JET2_WAITING_D3DDevice_SetRenderTarget) == 1);
    CHECK(b.common == 0);
    CHECK(fake::destroyed() == std::vector<const void*>{&b});
    CHECK(call_before_last(0) == "D3DResource_Release " + fake::hex_text(&b));
    CHECK(call_before_last(1) == pair_text("bind_targets", &a, &depth));
    CHECK(last_call().on_game_thread);
}

TEST_CASE("thread: the last reference to a level of a texture is dropped without a wait, and played in order") {
    Engine engine(Mode::Thread);
    Resource a{1, 0x1000, 0}, level{1, 0x2000, 0}, depth{2, 0x3000, 0}, texture{3, 0x2000, 0};
    bound_targets(level, depth);
    fake::set_level(&level, &texture);
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        D3DDevice_SetRenderTarget(&a, &depth);
    }));
    CHECK(waits_of(JET2_WAITING_D3DDevice_SetRenderTarget) == 0);
    CHECK(texture.common == 2);   // the level's reference went at once
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(fake::destroyed() == std::vector<const void*>{&level});
    CHECK(call_before_last(0) == "D3DResource_Release " + fake::hex_text(&level));
    CHECK(call_before_last(1) == pair_text("bind_targets", &a, &depth));
    CHECK_FALSE(last_call().on_game_thread);
}

TEST_CASE("thread: the boost's small picture is asked for without a wait") {
    Engine engine(Mode::Thread);
    Resource from{1, 0x1000, 0}, to{1, 0x2000, 0};
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        HostShrinkScene(&from, &to);
    }));
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(call_before_last(0) == pair_text("HostShrinkScene", &from, &to));
    CHECK_FALSE(last_call().on_game_thread);
}

TEST_CASE("thread: the boost's one draw is recorded without a wait, its matrix copied") {
    Engine engine(Mode::Thread);
    Resource texture{1, 0x1000, 0};
    float matrix[4] = {0.8f, 0, 0, 0.8f};
    const float copy[4] = {0.8f, 0, 0, 0.8f};
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        D3D__RenderState[62] = 0x302;
        HostBoostPicture(&texture, &texture, &texture, 0.0f, 128, matrix, 0.5f, 1);
        matrix[0] = 9;   // the game's memory is free again
    }));
    fake::hold_draws(false);
    jet2::calls::stop();
    CHECK(last_call().words[62] == 0x302);
    const std::string at = fake::hex_text(&texture);
    auto scalar = [](uintptr_t value) { return " " + fake::hex_text(reinterpret_cast<const void*>(value)); };
    CHECK(last_call().text == "HostBoostPicture " + at + " " + at + " " + at + scalar(0) + scalar(128) +
                                  scalar(0x3f000000) + scalar(1) + fake::bytes_text(copy, sizeof copy));
    CHECK_FALSE(last_call().on_game_thread);
}

TEST_CASE("thread: a null colour keeps the bound one, and an unchanged pair changes no count") {
    Engine engine(Mode::Thread);
    Resource a{2, 0x1000, 0}, depth{2, 0x3000, 0}, other{1, 0x4000, 0};
    bound_targets(a, depth);
    D3DDevice_SetRenderTarget(nullptr, &depth);
    D3DDevice_SetRenderTarget(&a, &depth);
    CHECK(a.common == 2);
    CHECK(depth.common == 2);
    D3DDevice_SetRenderTarget(&a, nullptr);   // no depth target: the old one is dropped
    CHECK(depth.common == 1);
    D3DDevice_SetRenderTarget(&a, &other);
    CHECK(other.common == 2);
    jet2::calls::stop();
    CHECK(call_before_last(3) == pair_text("bind_targets", &a, &depth));
    CHECK(call_before_last(2) == pair_text("bind_targets", &a, &depth));
    CHECK(call_before_last(1) == pair_text("bind_targets", &a, nullptr));
    CHECK(call_before_last(0) == pair_text("bind_targets", &a, &other));
    CHECK(jet2::calls::counters().waits[JET2_WAITING_D3DDevice_SetRenderTarget] == 0);
}

TEST_CASE("thread: the bars are answered from the game thread's target, without a wait") {
    Engine engine(Mode::Thread);
    Resource a{1, 0x1000, 0}, b{2, 0x2000, 0}, depth{2, 0x3000, 0};
    bound_targets(b, depth);
    fake::set_bars(7.0f, 3.5f);
    float window = 0, hud = 0;
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);
        D3DDevice_SetRenderTarget(&a, &depth);
        window = HostWindowBar();
        hud = HostHudBar();
    }));
    CHECK(window == 3.5f);
    CHECK(hud == 3.5f);
    const std::vector<fake::Call>& asked = fake::game_calls();
    REQUIRE(asked.size() == 2);
    CHECK(asked[0].text == "game_bar " + fake::hex_text(&a) + " 0x0");
    CHECK(asked[1].text == "game_bar " + fake::hex_text(&a) + " 0x1");
    CHECK(waits_of(JET2_WAITING_HostWindowBar) == 0);
    CHECK(waits_of(JET2_WAITING_HostHudBar) == 0);
    fake::hold_draws(false);
}

TEST_CASE("thread: the targets ResetSizes binds are the game thread's copy") {
    Engine engine(Mode::Thread);
    Resource a{1, 0x1000, 0}, depth{1, 0x3000, 0};
    jet2_calls_targets_bound(&a, &depth);
    HostWindowBar();
    REQUIRE(fake::game_calls().size() == 1);
    CHECK(fake::game_calls()[0].text == "game_bar " + fake::hex_text(&a) + " 0x0");
}

TEST_CASE("thread: a dynamic buffer not locked for 120 frames is static again") {
    Engine engine(Mode::Thread, true);
    LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    make_dynamic(buffer);
    for (uint32_t i = 1; i < jet2::calls::kDynamicIdleFrames; i++) jet2::calls::frame_end();
    D3DDevice_DrawVertices(4, 0, 3);
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    CHECK(last_call().text.find("D3DDevice_DrawVerticesUP ") == 0);
    jet2::calls::frame_end();
    D3DDevice_DrawVertices(4, 0, 3);
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    CHECK(last_call().text == "D3DDevice_DrawVertices 0x4 0x0 0x3");
}
