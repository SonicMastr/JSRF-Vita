// The recorder writing only the constant rows a draw reads (encode.h DrawInfo::vertex_rows): which bytes of the slot's
// block are written, when an earlier block is topped up and when a new one is taken, and the check's two blocks. The
// slot memory starts as 0xCD, so a row nothing wrote shows. Rows are written by whole lines of the GPU's cache, four
// rows each.
#include <cstring>
#include <vector>

#include "doctest.h"
#include "fakes.h"

using namespace ring_test;
using jet2::gxm::DrawInfo;
using jet2::gxm::RowSet;

namespace {

constexpr uint32_t kRows = 40;

gpu::Texture g_targets[3] = {{0}, {1}, {2}};
gpu::Shader g_vertex{0}, g_pixel{1};
gpu::Geometry g_mesh{3};

// A draw of kept geometry with kRows rows of constants, each word of them its own.
struct RowDraw {
    RowDraw() {
        std::memset(&draw, 0, sizeof draw);
        draw.colour = &g_targets[0];
        draw.depth = &g_targets[1];
        draw.vertexShader = &g_vertex;
        draw.pixelShader = &g_pixel;
        draw.geometry = &g_mesh;
        draw.indexCount = 3;
        for (uint32_t i = 0; i < kRows * 4; i++) constants.push_back(i + 1);
        draw.vertexConstants = constants.data();
        draw.vertexConstantBytes = kRows * 16;
        info = DrawInfo(draw);
        info.vertex_generation = 5;
        info.vertex_buffer_bytes = kRows * 16;
    }
    // The draw with these rows of its program.
    void reads(const RowSet& these) {
        rows = these;
        info.vertex_rows = &rows;
    }
    gpu::Draw draw;
    DrawInfo info;
    std::vector<uint32_t> constants;
    RowSet rows;
};

RowSet rows_of(std::initializer_list<uint32_t> list) {
    RowSet rows;
    for (const uint32_t row : list) rows.add(row);
    return rows;
}

// Those rows and the others of their lines.
RowSet lines_of(std::initializer_list<uint32_t> list) {
    RowSet rows;
    for (const uint32_t row : list) rows.add(row & ~3u, 4);
    return rows;
}

// A block whose rows in `written` hold the constants, the others `fill`.
std::vector<uint8_t> block(const std::vector<uint32_t>& constants, const RowSet& written, uint32_t fill = 0xCDCDCDCDu) {
    std::vector<uint32_t> words(kRows * 4, fill);
    for (uint32_t row = 0; row < kRows; row++)
        if (written.has(row))
            for (uint32_t lane = 0; lane < 4; lane++) words[row * 4 + lane] = constants[row * 4 + lane];
    return bytes_of(words.data(), words.size() * 4);
}

}  // namespace

TEST_CASE("rows: whole lines are the rows and the others of their lines") {
    CHECK(RowSet().whole_lines() == RowSet());
    CHECK(rows_of({0}).whole_lines() == lines_of({0}));
    CHECK(rows_of({3, 4}).whole_lines() == lines_of({0, 4}));
    CHECK(rows_of({29, 34, 223}).whole_lines() == lines_of({28, 32, 220}));
    CHECK(RowSet::first(224).whole_lines() == RowSet::first(224));
}

TEST_CASE("rows: a block begins a line, and no row past the program's buffer is written for its line's sake") {
    Path path;
    RowDraw d;
    d.info.vertex_buffer_bytes = 42 * 16;
    d.reads(rows_of({41}));
    for (uint32_t generation = 5; generation < 8; generation++) {
        d.info.vertex_generation = generation;
        path.recorder.submit(d.draw, d.info);
    }
    path.play();
    CHECK(path.recorder.stats().vertex_constant_bytes == 3 * 2 * 16);
    CHECK(path.recorder.stats().slot_bytes == 3 * 44 * 16);
    for (const auto& draw : path.sink.draws) CHECK(reinterpret_cast<uintptr_t>(draw.vertex_constants_at) % 64 == 0);
}

TEST_CASE("rows: a draw writes the lines of the rows it reads into a block of the program's size, and no others") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0, 2, 3, 30}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    REQUIRE(path.sink.draws.size() == 1);
    CHECK(path.sink.draws[0].vertex_constants == block(d.constants, lines_of({0, 30})));
    CHECK(path.recorder.stats().vertex_constant_bytes == 8 * 16);
    CHECK(path.recorder.stats().vertex_constant_blocks == 1);
    CHECK(path.recorder.stats().slot_bytes == kRows * 16);
}

TEST_CASE("rows: in the same scene the block is topped up with the rows it lacks, and only their lines are written") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0, 1}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    const void* at = path.sink.draws.at(0).vertex_constants_at;
    d.reads(rows_of({1, 7, 8}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(1).vertex_constants_at == at);
    CHECK(path.sink.draws[1].vertex_constants == block(d.constants, lines_of({0, 7, 8})));
    CHECK(path.recorder.stats().vertex_constant_bytes == 12 * 16);
    CHECK(path.recorder.stats().vertex_constant_blocks == 1);
    // fewer rows: nothing more to write, and no byte of the caller's is read
    d.draw.vertexConstants = reinterpret_cast<const void*>(uintptr_t{1});
    d.reads(rows_of({8}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(2).vertex_constants_at == at);
    CHECK(path.recorder.stats().vertex_constant_bytes == 12 * 16);
}

TEST_CASE("rows: a block the GPU may be reading is not topped up; the draw takes a new one") {
    // every record that can end the render thread's scene, and a draw that changes it
    const auto breaks = [](Path& path, RowDraw& d, int which) {
        switch (which) {
            case 0: path.recorder.clear_depth(&g_targets[1], true, false, 0, 0); break;
            case 1: {
                const float black[4] = {};
                path.recorder.clear_colour(&g_targets[0], black, nullptr, 0);
                break;
            }
            case 2: path.recorder.copy(&g_targets[2], &g_targets[0]); break;
            case 3: path.recorder.release_texture(&g_targets[2]); break;
            case 4: path.recorder.end_frame(&g_targets[0], 960, 544); break;
            case 5: d.draw.colour = &g_targets[2]; break;
            case 6: d.draw.depth = nullptr; break;
            case 7: d.info.samples_target = true; break;
        }
    };
    for (int which = 0; which < 8; which++) {
        CAPTURE(which);
        Path path;
        RowDraw d;
        d.reads(rows_of({0}));
        path.recorder.submit(d.draw, d.info);
        breaks(path, d, which);
        d.reads(rows_of({0, 9}));
        path.recorder.submit(d.draw, d.info);
        path.play();
        REQUIRE(path.sink.draws.size() == 2);
        CHECK(path.sink.draws[1].vertex_constants_at != path.sink.draws[0].vertex_constants_at);
        CHECK(path.sink.draws[0].vertex_constants == block(d.constants, lines_of({0})));
        CHECK(path.sink.draws[1].vertex_constants == block(d.constants, lines_of({0, 9})));
        // the new block serves the next draw of its scene again
        d.info.samples_target = false;
        d.reads(rows_of({9, 10}));
        path.recorder.submit(d.draw, d.info);
        path.play();
        CHECK(path.sink.draws.at(2).vertex_constants_at == path.sink.draws[1].vertex_constants_at);
    }
}

TEST_CASE("rows: a block that holds the rows serves a draw of another scene as it is") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0, 4}));
    path.recorder.submit(d.draw, d.info);
    path.recorder.clear_depth(&g_targets[1], true, false, 0, 0);
    d.reads(rows_of({4}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(1).vertex_constants_at == path.sink.draws[0].vertex_constants_at);
    // another generation is another block, with its own draw's rows only
    d.info.vertex_generation = 6;
    d.constants[16] ^= 0x100;
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(2).vertex_constants_at != path.sink.draws[1].vertex_constants_at);
    CHECK(path.sink.draws[2].vertex_constants == block(d.constants, lines_of({4})));
}

TEST_CASE("rows: a draw without rows of its own reads every row: the block is filled, then nothing is written") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0, 1}));
    path.recorder.submit(d.draw, d.info);
    d.info.vertex_rows = nullptr;
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(1).vertex_constants_at == path.sink.draws[0].vertex_constants_at);
    CHECK(path.sink.draws[1].vertex_constants == block(d.constants, RowSet::first(kRows)));
    CHECK(path.recorder.stats().vertex_constant_bytes == kRows * 16);
    d.reads(rows_of({39}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(2).vertex_constants_at == path.sink.draws[0].vertex_constants_at);
    CHECK(path.recorder.stats().vertex_constant_bytes == kRows * 16);
    // and a block written whole holds every row
    Path other;
    RowDraw e;
    other.recorder.submit(e.draw, e.info);
    e.reads(rows_of({12}));
    other.recorder.submit(e.draw, e.info);
    other.play();
    CHECK(other.sink.draws.at(1).vertex_constants_at == other.sink.draws[0].vertex_constants_at);
    CHECK(other.recorder.stats().vertex_constant_bytes == kRows * 16);
}

TEST_CASE("rows: past the game's constants a written row is zero") {
    Path path;
    RowDraw d;
    d.draw.vertexConstantBytes = 2 * 16;
    d.reads(rows_of({1, 2}));
    path.recorder.submit(d.draw, d.info);
    path.play();
    std::vector<uint32_t> expected(kRows * 4, 0xCDCDCDCDu);
    for (uint32_t i = 0; i < 8; i++) expected[i] = d.constants[i], expected[8 + i] = 0;
    CHECK(path.sink.draws.at(0).vertex_constants == bytes_of(expected.data(), expected.size() * 4));
}

TEST_CASE("rows: the draws that read every row of the palette are counted") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0}));
    path.recorder.submit(d.draw, d.info);
    d.info.whole_palette = true;
    path.recorder.submit(d.draw, d.info);
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.recorder.stats().whole_palette_draws == 2);
}

TEST_CASE("rows: the check gives a draw a block with its rows and NaN elsewhere, and a whole one, reusing neither") {
    Path path;
    RowDraw d;
    d.reads(rows_of({0, 5}));
    d.info.check_rows = true;
    path.recorder.submit(d.draw, d.info);
    path.recorder.submit(d.draw, d.info);
    path.play();
    REQUIRE(path.sink.draws.size() == 2);
    const auto& first = path.sink.draws[0];
    CHECK(first.vertex_constants == block(d.constants, rows_of({0, 5}), 0x7FC00000u));
    CHECK(first.vertex_constants_whole == block(d.constants, RowSet::first(kRows)));
    CHECK(path.sink.draws[1].vertex_constants_at != first.vertex_constants_at);
    // a draw after it takes a block of its own
    d.info.check_rows = false;
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(2).vertex_constants_at != path.sink.draws[1].vertex_constants_at);
    CHECK(path.sink.draws[2].vertex_constants == block(d.constants, lines_of({0, 5})));
    CHECK(path.sink.draws[2].vertex_constants_whole.empty());
}

TEST_CASE("rows: the check without rows of its own has one block, the whole one") {
    Path path;
    RowDraw d;
    d.info.check_rows = true;
    path.recorder.submit(d.draw, d.info);
    path.play();
    CHECK(path.sink.draws.at(0).vertex_constants == block(d.constants, RowSet::first(kRows)));
    CHECK(path.sink.draws[0].vertex_constants_whole.empty());
}

TEST_CASE("rows: a shot frame compared for the rows is drawn again with the whole blocks") {
    Path path;
    path.sink.record_whole_constants = true;
    path.player.set_shots({0}, jet2::gxm::ShotCompare::kConstantRows);
    RowDraw d;
    d.reads(rows_of({0}));
    d.info.check_rows = true;
    path.recorder.submit(d.draw, d.info);
    path.recorder.end_frame(&g_targets[0], 960, 544);
    path.recorder.present();
    path.play();
    std::vector<std::string> ops;
    for (const Call& call : path.sink.calls)
        ops.push_back(call.op == "write_shot" ? "shot " + std::string(call.data.begin(), call.data.end())
                      : call.op == "use_whole_constants" ? call.op + (call.on ? " on" : " off")
                                                         : call.op);
    CHECK(ops == std::vector<std::string>{"draw", "end_frame", "shot rows", "use_whole_constants on", "draw",
                                          "end_frame", "shot whole", "use_whole_constants off", "present"});
    CHECK(path.sink.draws.at(1).vertex_constants_whole == block(d.constants, RowSet::first(kRows)));
}

// The line-at-a-time copy (copy_lines) writes the same bytes and counts the same rows as the row copy, for any rows,
// the runs across a word of the set and the rows past the game's bytes included.
TEST_CASE("rows: copied by lines, the same bytes as row by row") {
    std::vector<uint8_t> source(jet2::gxm::kMaxRows * 16);
    for (size_t i = 0; i < source.size(); i++) source[i] = static_cast<uint8_t>(i * 13 + 1);
    uint32_t random = 12345;
    const auto next = [&random] { return random = random * 1103515245u + 12345u, random >> 8; };
    for (int round = 0; round < 2000; round++) {
        RowSet rows;
        const uint32_t runs = 1 + next() % 6;
        for (uint32_t r = 0; r < runs; r++) {
            const uint32_t from = next() % (jet2::gxm::kMaxRows - 1);
            rows.add(from, 1 + next() % (jet2::gxm::kMaxRows - from < 60 ? jet2::gxm::kMaxRows - from : 60));
        }
        if (round % 2) rows = rows.whole_lines();
        const uint32_t bytes = round % 3 ? static_cast<uint32_t>(source.size()) : next() % source.size();
        alignas(64) static uint8_t by_row[jet2::gxm::kMaxRows * 16], by_line[jet2::gxm::kMaxRows * 16];
        std::memset(by_row, 0xCD, sizeof by_row);
        std::memset(by_line, 0xCD, sizeof by_line);
        const uint32_t written = jet2::gxm::write_rows(by_row, source.data(), bytes, rows);
        CHECK(jet2::gxm::write_rows(by_line, source.data(), bytes, rows, true) == written);
        REQUIRE(std::memcmp(by_row, by_line, sizeof by_row) == 0);
    }
}
