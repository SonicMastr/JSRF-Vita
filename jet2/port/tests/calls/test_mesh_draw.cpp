// jet2_draw_mesh (calls/entry_points.h): a mesh's SetStreamSource, SetIndices and DrawIndexedVertices in one call, played
// as the three are, from a record of what they look up (calls/mesh_records.h). Everything after which a record would be
// wrong is tried here: the buffers released and made again at the same address, a header given another Data by a waiting
// call, on the game thread or another, a lock that turns the vertex buffer dynamic, another index buffer, a new start.
#include <string.h>

#include <thread>
#include <vector>

#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;
using test::LowMemory;
using test::Resource;
using test::Switched;

namespace {

constexpr uint32_t kStride = 16;
constexpr uint32_t kList = 5;   // D3DPT_TRIANGLELIST
constexpr uint32_t kRefOne = 1;
constexpr uint32_t kCreated = 0x01000001;   // one reference, and the memory is this buffer's alone

// Two meshes' buffers in low memory: the vertices and the indices of each, and spare memory a header may move to.
struct Meshes {
    LowMemory memory;
    Resource vertices_a{kCreated, 0, 0}, indices_a{kRefOne, 0, 0};
    Resource vertices_b{kCreated, 0, 0}, indices_b{kRefOne, 0, 0};
    Meshes() {
        memory.number();
        // from 1024 on, indices: small ones, so that a draw's vertices stay in the vertex memory before them
        for (uint32_t i = 512; i < LowMemory::kBytes / 2; i++) {
            reinterpret_cast<uint16_t*>(memory.bytes())[i] = static_cast<uint16_t>(i * 7 % 20);
        }
        vertices_a.data = memory.address();
        indices_a.data = memory.address() + 1024;
        vertices_b.data = memory.address() + 512;
        indices_b.data = memory.address() + 2048;
    }
    const void* at(uint32_t address, uint32_t first) const {
        return reinterpret_cast<const uint16_t*>(uintptr_t(address)) + first;
    }
};

bool mesh(Resource& vertices, Resource& indices, uint32_t count, uint32_t first) {
    return jet2_draw_mesh(&vertices, &indices, kStride, kList, count, first);
}

// What the game's CBufferBase::SetStreamSource and DrawIndexedTriangleList make where jet2_draw_mesh is not used.
void three_calls(Resource& vertices, Resource& indices, uint32_t count, uint32_t first) {
    D3DDevice_SetStreamSource(0, &vertices, kStride);
    D3DDevice_SetIndices(&indices, 0);
    D3DDevice_DrawIndexedVertices(kList, count, reinterpret_cast<const uint16_t*>(D3D__IndexData) + first);
}

// A stretch of a frame: the same mesh twice, another, the first again, and a draw of stream 0 the mesh call left.
template <class Draw>
void frame(Meshes& meshes, Draw draw) {
    draw(meshes.vertices_a, meshes.indices_a, 6u, 0u);
    draw(meshes.vertices_a, meshes.indices_a, 3u, 6u);
    draw(meshes.vertices_b, meshes.indices_b, 9u, 0u);
    draw(meshes.vertices_a, meshes.indices_b, 3u, 3u);
    draw(meshes.vertices_a, meshes.indices_a, 6u, 0u);
    D3DDevice_DrawVertices(4, 0, 3);
}

std::vector<std::string> played(Mode mode, Meshes& meshes, bool one_call) {
    Engine engine(mode);
    fake::keep_drawn_vertices(true);
    if (one_call) {
        frame(meshes, [](Resource& v, Resource& i, uint32_t count, uint32_t first) { CHECK(mesh(v, i, count, first)); });
    } else {
        frame(meshes, three_calls);
    }
    jet2::calls::stop();
    std::vector<std::string> lines;
    for (const fake::Call& call : fake::device_calls()) {
        lines.push_back(call.text + fake::bytes_text(call.vertices.data(), call.vertices.size()));
    }
    return lines;
}

// The data SetIndices would give the game, as the mesh call left it.
uint32_t index_data() { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(D3D__IndexData)); }

std::string last_text() { return fake::device_calls().back().text; }

// Whether the last call the device layer played is this draw.
void check_last_draw(const Meshes& meshes, uint32_t address, uint32_t first) {
    CHECK(last_text().find("D3DDevice_DrawIndexedVertices ") == 0);
    CHECK(last_text().find(fake::hex_text(meshes.at(address, first))) != std::string::npos);
}

}  // namespace

TEST_CASE("mesh draw: thread and check mode play what the three calls play, and set D3D__IndexData as they do") {
    for (const char* one_record : {"1", "0"})
    for (Mode mode : {Mode::Thread, Mode::Check}) {
        CAPTURE(static_cast<int>(mode));
        CAPTURE(one_record);
        const Switched record("JET2_M48_ONE_RECORD", one_record);
        Meshes meshes;
        const std::vector<std::string> three = played(mode, meshes, false);
        const uint32_t index_data_after = index_data();
        const std::vector<std::string> one = played(mode, meshes, true);
        CHECK(one == three);
        CHECK(index_data() == index_data_after);
        CHECK(index_data() == meshes.indices_a.data);
        CHECK(jet2::calls::counters().check_differences == 0);
        CHECK(jet2::calls::counters().answers_differing == 0);
    }
}

TEST_CASE("mesh draw: not inline, off the game thread, with nothing to draw, or with its switch off") {
    Meshes meshes;
    {
        Engine inline_mode(Mode::Inline);
        CHECK_FALSE(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
        CHECK(fake::device_calls().empty());
    }
    Engine engine(Mode::Thread);
    CHECK_FALSE(mesh(meshes.vertices_a, meshes.indices_a, 0, 0));
    CHECK_FALSE(jet2_draw_mesh(nullptr, &meshes.indices_a, kStride, kList, 6, 0));
    CHECK_FALSE(jet2_draw_mesh(&meshes.vertices_a, nullptr, kStride, kList, 6, 0));
    bool elsewhere = true;
    std::thread([&] { elsewhere = mesh(meshes.vertices_a, meshes.indices_a, 6, 0); }).join();
    CHECK_FALSE(elsewhere);
    {
        const Switched off("JET2_M48_MESH_CALL", "0");
        CHECK_FALSE(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    }
    jet2::calls::stop();
    CHECK(fake::device_calls().empty());
}

TEST_CASE("mesh draw: a record is used until something could have changed the headers") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    const uint32_t first_data = meshes.indices_a.data;
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    meshes.indices_a.data = meshes.memory.address() + 3072;   // nothing told the port: the header is not read again
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(index_data() == first_data);
}

TEST_CASE("mesh draw: a header given another Data by a waiting call is read again, on the game thread or another") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    SUBCASE("D3DResource_Register or XGSetIndexBufferHeader on the game thread") {
        jet2_calls_enter_waiting(0);   // a waiting entry's wait (index 0 stands for Register's)
    }
    SUBCASE("the same on a loading thread") {
        std::thread([] { jet2_calls_enter_waiting(0); }).join();
    }
    SUBCASE("the engine started anew") {
        jet2::calls::stop();
        jet2::calls::start(jet2::calls::Options{Mode::Thread, 4096}, &engine.platform);
    }
    meshes.indices_a.data = meshes.memory.address() + 3072;
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 2));
    CHECK(index_data() == meshes.indices_a.data);
    jet2::calls::stop();
    check_last_draw(meshes, meshes.indices_a.data, 2);
}

TEST_CASE("mesh draw: a buffer released and made again at the same address is looked up again") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(D3DResource_Release(&meshes.indices_a) == 0);
    meshes.indices_a = {kRefOne, meshes.memory.address() + 3072, 0};
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(index_data() == meshes.indices_a.data);

    std::thread([&] { D3DResource_Release(&meshes.indices_a); }).join();   // off the game thread
    meshes.indices_a = {kRefOne, meshes.memory.address() + 2560, 0};
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(index_data() == meshes.indices_a.data);

    // the vertex buffer the same: its new one has no facts, and is marked drawn again
    CHECK(D3DResource_Release(&meshes.vertices_a) == 0);
    meshes.vertices_a = {kCreated, meshes.memory.address() + 512, 0};
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&meshes.vertices_a, 0, 0, &data, 0);
    CHECK(jet2::calls::counters().waits[JET2_WAITING_D3DVertexBuffer_Lock] == 1);
}

TEST_CASE("mesh draw: another index buffer with the same vertex buffer") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(mesh(meshes.vertices_a, meshes.indices_b, 6, 1));
    CHECK(index_data() == meshes.indices_b.data);
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 2));
    CHECK(index_data() == meshes.indices_a.data);
    jet2::calls::stop();
    check_last_draw(meshes, meshes.indices_a.data, 2);
}

TEST_CASE("mesh draw: its draws mark the vertex buffer drawn, so the game's next lock of it waits") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    CHECK(test::returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 0);   // the device thread is held here
        CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    }));
    fake::hold_draws(false);
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&meshes.vertices_a, 0, 0, &data, 0);
    CHECK(jet2::calls::counters().waits[JET2_WAITING_D3DVertexBuffer_Lock] == 1);
}

TEST_CASE("mesh draw: a vertex buffer a lock turned dynamic is left to the game's own calls") {
    Meshes meshes;   // outlives the engine, whose stop plays the draws still in the ring
    Engine engine(Mode::Thread);
    CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&meshes.vertices_a, 0, 0, &data, 0);   // drawn: it waits, and is dynamic from here on
    D3DDevice_DrawVertices(4, 0, 3);                            // of the stream the mesh call left: copied
    CHECK(jet2::calls::counters().copied_draws == 1);
    const uint64_t before = jet2::calls::counters().records;
    CHECK_FALSE(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK_FALSE(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
    CHECK(jet2::calls::counters().records == before);   // nothing was recorded for them
}

TEST_CASE("mesh draw: in thread mode a mesh is one record, or with JET2_M48_ONE_RECORD off the calls' own") {
    using jet2::calls::RecordType;
    const auto written = [](RecordType type) {
        return jet2::calls::counters().records_by_type[static_cast<uint32_t>(type)];
    };
    Meshes meshes;
    for (const char* one_record : {"1", "0"}) {
        CAPTURE(one_record);
        const Switched record("JET2_M48_ONE_RECORD", one_record);
        Engine engine(Mode::Thread);
        const bool single = one_record[0] == '1';
        CHECK(mesh(meshes.vertices_a, meshes.indices_a, 6, 0));
        CHECK(mesh(meshes.vertices_a, meshes.indices_a, 3, 6));
        CHECK(mesh(meshes.vertices_b, meshes.indices_b, 9, 0));
        CHECK(written(RecordType::kDrawMesh) == (single ? 3u : 0u));
        CHECK(written(RecordType::kDrawIndexedVertices) == (single ? 0u : 3u));
        CHECK(written(RecordType::kSetStreamSource) == (single ? 0u : 2u));
        CHECK(written(RecordType::kSetIndices) == (single ? 0u : 2u));
    }
}
