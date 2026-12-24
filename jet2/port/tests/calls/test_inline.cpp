// inline mode (spec M30-D9): the entry points with no device thread. Every recorded entry reaches the device layer at
// once with its arguments, the state words and the draw's action reach it before a draw, and the game's halves run on
// the calling thread.
#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "game_side.h"
#include "recording.h"
#include "test_engine.h"
#include "waiting_names.h"

using fake::bytes_text;
using fake::hex_text;
using test::Engine;
using test::Matrix;
using test::numbered_matrix;
using test::pointer;
using test::Resource;

namespace {

std::string scalar(uint64_t value) { return " " + hex_text(reinterpret_cast<const void*>(uintptr_t(value))); }

// The log after one call: the device layer had exactly that call.
void check_one_call(const std::string& expected) {
    const std::vector<std::string> texts = fake::device_texts();
    REQUIRE(texts.size() == 1);
    CHECK(texts[0] == expected);
}

// A one-off action id for the tests of the draw's action.
int token;

}  // namespace

TEST_CASE("inline: every recorded entry reaches the device layer once with its arguments") {
    Engine engine;
    const uint8_t vertices[3 * 24] = {1, 2, 3, 4};
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    float constants[96 * 4];
    for (int i = 0; i < 96 * 4; i++) constants[i] = static_cast<float>(i);
    const Matrix matrix = numbered_matrix(1.0f);
    uint32_t light[26] = {3, 4, 5};
    uint32_t material[17] = {6};
    const uint32_t viewport[6] = {0, 0, 640, 480, 0, 0};
    const int32_t rects[2][4] = {{0, 0, 10, 10}, {20, 20, 30, 30}};
    Resource buffer = {1, 0x2000, 0};

    SUBCASE("DrawVertices") {
        D3DDevice_DrawVertices(4, 10, 30);
        check_one_call("D3DDevice_DrawVertices" + scalar(4) + scalar(10) + scalar(30));
    }
    SUBCASE("DrawVerticesUP of 3 vertices of 24 bytes") {
        D3DDevice_DrawVerticesUP(5, 3, vertices, 24);
        check_one_call("D3DDevice_DrawVerticesUP" + scalar(5) + scalar(3) + scalar(24) +
                       bytes_text(vertices, sizeof vertices));
    }
    SUBCASE("DrawIndexedVertices") {
        D3DDevice_DrawIndexedVertices(5, 6, indices);
        check_one_call("D3DDevice_DrawIndexedVertices" + scalar(5) + scalar(6) + " " + hex_text(indices) +
                       bytes_text(indices, sizeof indices));
    }
    SUBCASE("Begin") {
        D3DDevice_Begin(8);
        check_one_call("D3DDevice_Begin" + scalar(8));
    }
    SUBCASE("SetVertexData2f") {
        D3DDevice_SetVertexData2f(3, 0.5f, 0.25f);
        check_one_call("D3DDevice_SetVertexData2f" + scalar(3) + scalar(0x3f000000) + scalar(0x3e800000));
    }
    SUBCASE("SetVertexData4f") {
        D3DDevice_SetVertexData4f(-1, 1.0f, 2.0f, 4.0f, 8.0f);
        check_one_call("D3DDevice_SetVertexData4f" + scalar(0xffffffff) + scalar(0x3f800000) + scalar(0x40000000) +
                       scalar(0x40800000) + scalar(0x41000000));
    }
    SUBCASE("End") {
        D3DDevice_End();
        check_one_call("D3DDevice_End");
    }
    SUBCASE("SetTransform") {
        D3DDevice_SetTransform(1, &matrix);
        check_one_call("D3DDevice_SetTransform" + scalar(1) + bytes_text(&matrix, sizeof matrix));
    }
    SUBCASE("SetTexture") {
        D3DDevice_SetTexture(2, pointer(0x1000));
        check_one_call("D3DDevice_SetTexture" + scalar(2) + scalar(0x1000));
    }
    SUBCASE("SetStreamSource") {
        D3DDevice_SetStreamSource(1, pointer(0x1100), 32);
        check_one_call("D3DDevice_SetStreamSource" + scalar(1) + scalar(0x1100) + scalar(32));
    }
    SUBCASE("SetIndices") {
        D3DDevice_SetIndices(&buffer, 7);
        check_one_call("D3DDevice_SetIndices " + hex_text(&buffer) + scalar(7));
    }
    SUBCASE("SetVertexShader") {
        D3DDevice_SetVertexShader(0x1234);
        check_one_call("D3DDevice_SetVertexShader" + scalar(0x1234));
    }
    SUBCASE("SetVertexShaderConstant of 96 registers") {
        D3DDevice_SetVertexShaderConstant(-96, constants, 96);
        check_one_call("D3DDevice_SetVertexShaderConstant" + scalar(0xffffffa0) + scalar(96) +
                       bytes_text(constants, sizeof constants));
    }
    SUBCASE("SetShaderConstantMode") {
        D3DDevice_SetShaderConstantMode(1);
        check_one_call("D3DDevice_SetShaderConstantMode" + scalar(1));
    }
    SUBCASE("SetLight, which answers 0") {
        CHECK(D3DDevice_SetLight(2, light) == 0);
        check_one_call("D3DDevice_SetLight" + scalar(2) + bytes_text(light, sizeof light));
    }
    SUBCASE("LightEnable, which answers 0") {
        CHECK(D3DDevice_LightEnable(2, 1) == 0);
        check_one_call("D3DDevice_LightEnable" + scalar(2) + scalar(1));
    }
    SUBCASE("SetMaterial") {
        D3DDevice_SetMaterial(material);
        check_one_call("D3DDevice_SetMaterial" + bytes_text(material, sizeof material));
    }
    SUBCASE("SetViewport") {
        D3DDevice_SetViewport(viewport);
        check_one_call("D3DDevice_SetViewport" + bytes_text(viewport, sizeof viewport));
    }
    SUBCASE("Clear with two rectangles") {
        D3DDevice_Clear(2, rects, 0xf1, 0x11223344, 1.0f, 3);
        check_one_call("D3DDevice_Clear" + scalar(2) + scalar(0xf1) + scalar(0x11223344) + scalar(0x3f800000) +
                       scalar(3) + bytes_text(rects, sizeof rects));
    }
    SUBCASE("Clear with no rectangles") {
        D3DDevice_Clear(0, nullptr, 1, 0, 0.0f, 0);
        check_one_call("D3DDevice_Clear" + scalar(0) + scalar(1) + scalar(0) + scalar(0) + scalar(0));
    }
    SUBCASE("HostBackdrop") {
        HostBackdrop(1);
        check_one_call("HostBackdrop" + scalar(1));
    }
    SUBCASE("HostEndScene") {
        HostEndScene();
        check_one_call("HostEndScene");
    }
    SUBCASE("HostShrinkScene") {
        int from = 0, to = 0;   // named, never read
        HostShrinkScene(&from, &to);
        check_one_call("HostShrinkScene " + hex_text(&from) + " " + hex_text(&to));
    }
    SUBCASE("HostBoostPicture") {
        int bump = 0, ghost = 0, scene = 0;   // named, never read
        const float matrix[4] = {0.8f, 0.1f, -0.2f, 0.7f};
        HostBoostPicture(&bump, &ghost, &scene, 0.25f, 200, matrix, 0.5f, 0x010101);
        check_one_call("HostBoostPicture " + hex_text(&bump) + " " + hex_text(&ghost) + " " + hex_text(&scene) +
                       scalar(0x3e800000) + scalar(200) + scalar(0x3f000000) + scalar(0x010101) +
                       bytes_text(matrix, sizeof matrix));
    }
}

TEST_CASE("inline: the boost's question reads the game's own state arrays, and its draw takes them along") {
    Engine engine;
    CHECK(HostBoostCheck() == -1);   // zeroed state: no source-over blend
    CHECK(HostBoostCheck() == -1);
    D3D__RenderState[62] = 0x302;
    D3D__RenderState[63] = 0x303;
    D3D__RenderState[74] = 0x8006;
    D3D__TextureState[0][0] = D3D__TextureState[0][1] = D3D__TextureState[0][2] = 1;
    D3D__TextureState[1][28] = 1;
    CHECK(HostBoostCheck() == 0x010101);
    CHECK(fake::device_calls().empty());
    // the refusal was said once, with the state it read
    CHECK(engine.platform.lines() == std::vector<std::string>{
                                        "calls: a boost keeps its two draws: blend 0x0 0x0 0x0, alpha test 0 0x0 0, "
                                        "fog 0 mode 0 from 0x00000000 to 0x00000000, depth 0 0x0, stencil 0; "
                                        "stage 0: colour 0 (0 0 0) alpha 0 (0 0 0) 0 0; "
                                        "stage 1: colour 0 (0 0 0) alpha 0 (0 0 0) 0 0; "
                                        "stage 2: colour 0 (0 0 0) alpha 0 (0 0 0) 0 0"});
    CHECK(HostBoostCheck() == 0x010101);
    int bump = 0, ghost = 0, scene = 0;
    const float matrix[4] = {};
    HostBoostPicture(&bump, &ghost, &scene, 0.0f, 128, matrix, 0.5f, 0x010101);
    REQUIRE(fake::device_calls().size() == 1);
    CHECK(fake::device_calls()[0].words[62] == 0x302);
}

TEST_CASE("inline: a boost keeps its two draws when the renderer lacks the programs of the one draw") {
    Engine engine;
    D3D__RenderState[62] = 0x302;   // a state that allows the one draw
    D3D__RenderState[63] = 0x303;
    D3D__RenderState[74] = 0x8006;
    D3D__TextureState[0][0] = D3D__TextureState[0][1] = D3D__TextureState[0][2] = 1;
    D3D__TextureState[1][28] = 1;
    jet2_calls_boost_programs(0);
    CHECK(HostBoostCheck() == -1);
    CHECK(HostBoostCheck() == -1);
    jet2_calls_boost_programs(1);
    CHECK(HostBoostCheck() == 0x010101);
    CHECK(engine.platform.lines() == std::vector<std::string>{
                                        "calls: the shader bank lacks the boost's programs: a boost keeps its two draws"});
}

TEST_CASE("the line of a boost that keeps its two draws stays in its buffer, whatever the state holds") {
    Engine engine;
    for (int word = 0; word < 146; word++) D3D__RenderState[word] = 0xFFFFFFFF;
    for (int stage = 0; stage < 4; stage++)
        for (int word = 0; word < 32; word++) D3D__TextureState[stage][word] = 0xFFFFFFFF;
    char buffer[400 + 1024];
    memset(buffer, 0x5A, sizeof buffer);
    jet2::calls::describe_two_draws(buffer, 400);
    CHECK(strlen(buffer) == 399);   // cut
    CHECK(std::all_of(buffer + 400, buffer + sizeof buffer, [](char c) { return c == 0x5A; }));
}

TEST_CASE("inline: a state word written between two draws reaches the device layer for the second") {
    Engine engine;
    D3DDevice_DrawVertices(4, 0, 3);
    D3D__RenderState[57] = 5;
    D3D__TextureState[2][12] = 9;
    D3DDevice_DrawVertices(4, 0, 3);
    REQUIRE(fake::device_calls().size() == 2);
    CHECK(fake::device_calls()[0].words[57] == 0);
    CHECK(fake::device_calls()[1].words[57] == 5);
    CHECK(fake::device_calls()[0].words[146 + 2 * 32 + 12] == 0);
    CHECK(fake::device_calls()[1].words[146 + 2 * 32 + 12] == 9);
    CHECK(jet2::calls::counters().state_words == 2);
    CHECK(jet2::calls::counters().state_word_runs == 2);
}

TEST_CASE("inline: a call that does not draw leaves the state words for the next draw") {
    Engine engine;
    D3D__RenderState[0] = 1;
    D3DDevice_SetVertexShader(2);
    CHECK(jet2dev_RenderState[0] == 0);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(jet2dev_RenderState[0] == 1);
}

TEST_CASE("inline: SetIndices gives the game its index data before it returns") {
    Engine engine;
    Resource buffer = {1, 0x3000, 0};
    D3DDevice_SetIndices(&buffer, 0);
    CHECK(reinterpret_cast<uintptr_t>(D3D__IndexData) == 0x3000);
    CHECK(reinterpret_cast<uintptr_t>(jet2dev_IndexData) == 0x3000);   // set by the device layer's own SetIndices
    D3DDevice_SetIndices(nullptr, 0);
    CHECK(D3D__IndexData == nullptr);
}

TEST_CASE("inline: SetTransform keeps the game's copy and calls the game's half after the device's") {
    Engine engine;
    const Matrix matrix = numbered_matrix(100.0f);
    D3DDevice_SetTransform(1, &matrix);
    REQUIRE(fake::device_calls().size() == 1);
    REQUIRE(fake::game_calls().size() == 1);
    CHECK(fake::game_calls()[0].text == "SetTransform_game 0x1 " + hex_text(&matrix));
    CHECK(fake::game_calls()[0].sequence > fake::device_calls()[0].sequence);

    Matrix got = {};
    D3DDevice_GetTransform(1, &got);
    CHECK(memcmp(&got, &matrix, sizeof matrix) == 0);
    CHECK(fake::device_calls().size() == 1);   // GetTransform is answered on the game thread

    Matrix untouched = numbered_matrix(5.0f);
    D3DDevice_GetTransform(10, &untouched);
    const Matrix five = numbered_matrix(5.0f);
    CHECK(memcmp(&untouched, &five, sizeof five) == 0);

    // state 10 reaches the device layer, which ignores it there, and leaves the table alone
    Matrix before[10];
    for (uint32_t state = 0; state < 10; state++) D3DDevice_GetTransform(state, &before[state]);
    const Matrix other = numbered_matrix(7.0f);
    D3DDevice_SetTransform(10, &other);
    CHECK(fake::device_calls().size() == 2);
    for (uint32_t state = 0; state < 10; state++) {
        Matrix now = {};
        D3DDevice_GetTransform(state, &now);
        CHECK(memcmp(&now, &before[state], sizeof now) == 0);
    }
}

TEST_CASE("inline: registers outside 0 to 191 are not set, and a count past the end is cut") {
    Engine engine;
    float data[10 * 4];
    for (int i = 0; i < 40; i++) data[i] = static_cast<float>(i);
    D3DDevice_SetVertexShaderConstant(-97, data, 1);
    D3DDevice_SetVertexShaderConstant(96, data, 1);
    CHECK(fake::device_calls().empty());
    D3DDevice_SetVertexShaderConstant(90, data, 10);
    check_one_call("D3DDevice_SetVertexShaderConstant" + scalar(90) + scalar(6) + bytes_text(data, 6 * 16));
}

TEST_CASE("inline: the draw's action travels with a draw, and only when it changes") {
    Engine engine;
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(jet2::calls::counters().contexts == 0);   // nothing is being drawn, as the device layer starts
    fake::set_draw_action(7, &token, nullptr);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(jet2::calls::counters().contexts == 1);
    void* vtable = nullptr;
    CHECK(jet2dev_HostCurrentDrawAction(&vtable) == 7);
    CHECK(vtable == &token);
    CHECK(jet2dev_HostDrawActionObject() == nullptr);
    fake::set_draw_action(7, &token, &token);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(jet2::calls::counters().contexts == 2);
    CHECK(jet2dev_HostDrawActionObject() == &token);
    fake::set_draw_action(-1, nullptr, nullptr);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(jet2::calls::counters().contexts == 3);
    CHECK(jet2dev_HostCurrentDrawAction(&vtable) == -1);
    CHECK(vtable == nullptr);
    // what the device layer saw at each draw
    REQUIRE(fake::device_calls().size() == 5);
    CHECK(fake::device_calls()[1].seen.find(" action=7 ") != std::string::npos);
    CHECK(fake::device_calls()[2].seen.find(" action=7 ") != std::string::npos);
    CHECK(fake::device_calls()[4].seen.find(" action=-1 ") != std::string::npos);
}

TEST_CASE("inline: a waiting entry applies the pending state words and the action before it returns") {
    Engine engine;
    D3D__RenderState[100] = 4;
    fake::set_draw_action(3, &token, &token);
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    CHECK(jet2dev_RenderState[100] == 4);
    void* vtable = nullptr;
    CHECK(jet2dev_HostCurrentDrawAction(&vtable) == 3);
    CHECK(jet2dev_HostDrawActionObject() == &token);
}

TEST_CASE("inline: the device's initial state reaches the device's arrays and the game's matrices become identity") {
    Engine engine;
    D3D__RenderState[57] = 0x203;
    D3D__TextureState[0][12] = 4;
    jet2_calls_state_initialised();
    CHECK(jet2dev_RenderState[57] == 0x203);
    CHECK(jet2dev_TextureState[0][12] == 4);
    Matrix identity = {};
    for (int i = 0; i < 4; i++) identity.m[i * 5] = 1.0f;
    for (uint32_t state = 0; state < 10; state++) {
        CAPTURE(state);
        Matrix got = {};
        D3DDevice_GetTransform(state, &got);
        CHECK(memcmp(&got, &identity, sizeof got) == 0);
    }
}

TEST_CASE("inline: the pixel shader reaches the device layer's copy") {
    Engine engine;
    const uint32_t definition[60] = {};
    jet2_calls_pixel_shader(definition);
    check_one_call("set_pixel_shader " + hex_text(definition));
}

TEST_CASE("inline: a draw's caller is the game's code while the draw is made, else the fallback") {
    Engine engine;
    int fallback = 0;
    CHECK(jet2_calls_draw_caller(&fallback) == &fallback);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_SetTexture(0, nullptr);
    REQUIRE(fake::device_calls().size() == 2);
    CHECK(fake::device_calls()[0].caller != nullptr);
    CHECK(fake::device_calls()[1].caller == nullptr);
    CHECK(jet2_calls_draw_caller(&fallback) == &fallback);
}

TEST_CASE("inline: an entry called on another thread is made at once and logged once") {
    Engine engine;
    D3D__RenderState[3] = 1;
    std::thread other([] {
        D3DDevice_SetTexture(1, pointer(0x10));
        D3DDevice_SetTexture(1, pointer(0x10));
        jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    });
    other.join();
    CHECK(fake::device_calls().size() == 2);
    CHECK(jet2dev_RenderState[3] == 0);   // no sync point off the game thread
    CHECK(engine.platform.lines() == std::vector<std::string>{"calls: D3DDevice_SetTexture called off the game thread",
                                                             "calls: D3DDevice_Swap called off the game thread"});
}

TEST_CASE("inline: an entry called before start is made at once and logged when the engine starts") {
    fake::reset();
    D3DDevice_SetTexture(1, pointer(0x10));
    CHECK(fake::device_calls().size() == 1);
    Engine engine;   // resets the fake's log
    CHECK(engine.platform.lines() ==
          std::vector<std::string>{"calls: D3DDevice_SetTexture called off the game thread"});
}

TEST_CASE("inline: a rewritten buffer's locks and draws are Jet2's functions, and nothing is kept of them") {
    Engine engine;
    test::LowMemory memory;
    Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 8, 0, &data, 0);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(data == memory.bytes() + 8);
    const std::vector<std::string> texts = fake::device_texts();
    REQUIRE(texts.size() == 6);
    CHECK(texts[5] == "D3DDevice_DrawVertices" + scalar(4) + scalar(0) + scalar(3));
    CHECK(jet2::calls::counters().dynamic_locks == 0);
    CHECK(jet2::calls::counters().copied_draws == 0);
    CHECK(jet2::calls::counters().waits[JET2_WAITING_D3DVertexBuffer_Lock] == 0);
}

TEST_CASE("inline: the reference counts, the targets and the bars are Jet2's functions") {
    Engine engine;
    Resource a{1, 0x1000, 0}, b{3, 0x2000, 0}, depth{2, 0x3000, 0};
    test::bound_targets(b, depth);
    fake::set_bars(2.0f, 3.0f);
    CHECK(D3DResource_Release(&b) == 2);
    D3DDevice_SetRenderTarget(&a, &depth);
    CHECK(HostWindowBar() == 2.0f);
    CHECK(HostHudBar() == 2.0f);
    CHECK(fake::device_texts() ==
          std::vector<std::string>{"D3DResource_Release " + hex_text(&b),
                                   "D3DDevice_SetRenderTarget " + hex_text(&a) + " " + hex_text(&depth),
                                   "HostWindowBar", "HostHudBar"});
    CHECK(fake::game_calls().empty());
    CHECK(jet2::calls::game_copies().colour == &a);
    CHECK(jet2::calls::game_copies().depth == &depth);
}
