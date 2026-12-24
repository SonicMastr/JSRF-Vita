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
using jet2::gxm::RowSpans;
using jet2::gxm::row_spans;
using jet2::gxm::write_rows;
using jet2::gxm::write_spans;
using jet2::gxm::write_lines;
using jet2::gxm::first_lines;
using jet2::gxm::rows_of_lines;
using jet2::gxm::kMaxRows;
using jet2::gxm::kMaxLines;
using jet2::gxm::kMaxSpans;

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

// ---- the rows as spans of lines (M49, JET2_M49_ROW_SPANS) -----------------------------------------------------------

namespace {

struct Random {
    uint32_t state = 2463534242u;
    uint32_t below(uint32_t n) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % n;
    }
};

// Some rows below `count`: a few runs of a few rows.
RowSet some_rows(Random& random, uint32_t count) {
    RowSet rows;
    const uint32_t runs = 1 + random.below(5);
    for (uint32_t i = 0; i < runs; i++) {
        const uint32_t from = random.below(count), length = 1 + random.below(12);
        rows.add(from, length < count - from ? length : count - from);
    }
    return rows;
}

std::vector<std::pair<uint32_t, uint32_t>> spans_of(const RowSpans& spans) {
    std::vector<std::pair<uint32_t, uint32_t>> found;
    for (uint32_t i = 0; i < spans.count; i++) found.emplace_back(spans.span[i].first, spans.span[i].lines);
    return found;
}

}  // namespace

TEST_CASE("spans: the lines of a set and their runs, each found once") {
    CHECK(row_spans(RowSet()).lines == 0);
    CHECK(row_spans(RowSet()).count == 0);
    const RowSpans two = row_spans(rows_of({0, 30}));
    CHECK(two.lines == (1ull | 1ull << 7));
    CHECK(spans_of(two) == std::vector<std::pair<uint32_t, uint32_t>>{{0, 1}, {7, 1}});
    CHECK(spans_of(row_spans(rows_of({0, 1, 4, 5, 8}))) == std::vector<std::pair<uint32_t, uint32_t>>{{0, 3}});
    CHECK(spans_of(row_spans(RowSet::first(kMaxRows))) == std::vector<std::pair<uint32_t, uint32_t>>{{0, 56}});
    // the last line of all, and a run across the sets' words
    CHECK(spans_of(row_spans(rows_of({31, 32, 223}))) ==
          std::vector<std::pair<uint32_t, uint32_t>>{{7, 2}, {55, 1}});
    // every other line: the most spans there can be
    RowSet odd;
    for (uint32_t line = 1; line < kMaxLines; line += 2) odd.add(line * 4);
    CHECK(row_spans(odd).count == kMaxSpans);
    // lines and rows both ways
    CHECK(first_lines(0) == 0);
    CHECK(first_lines(1) == 1);
    CHECK(first_lines(42) == 0x7FF);
    CHECK(first_lines(kMaxRows) == (1ull << 56) - 1);
    CHECK(rows_of_lines(two.lines) == lines_of({0, 28}));
}

TEST_CASE("spans: writing the spans writes the bytes of the walk over the whole lines of the rows") {
    Random random;
    std::vector<uint32_t> source(kMaxRows * 4);
    for (size_t i = 0; i < source.size(); i++) source[i] = static_cast<uint32_t>(i + 1);
    for (int turn = 0; turn < 3000; turn++) {
        CAPTURE(turn);
        const uint32_t block_rows = 1 + random.below(kMaxRows);
        // the game's bytes: none, a part of a row, or more than the block
        const uint32_t from_bytes = random.below(4) == 0 ? random.below(block_rows * 16 + 1) : block_rows * 16;
        const RowSet rows = some_rows(random, block_rows);
        const RowSpans spans = row_spans(rows);
        alignas(64) static uint8_t walked[kMaxRows * 16], spanned[kMaxRows * 16], masked[kMaxRows * 16];
        std::memset(walked, 0xCD, sizeof walked);
        std::memset(spanned, 0xCD, sizeof spanned);
        std::memset(masked, 0xCD, sizeof masked);
        const uint32_t written =
            write_rows(walked, source.data(), from_bytes, rows.whole_lines() & RowSet::first(block_rows));
        CHECK(write_spans(spanned, source.data(), from_bytes, spans, block_rows) == written);
        CHECK(write_lines(masked, source.data(), from_bytes, spans.lines, block_rows) == written);
        CHECK(std::memcmp(walked, spanned, sizeof walked) == 0);
        CHECK(std::memcmp(walked, masked, sizeof walked) == 0);
    }
}

namespace {

// One path's answers to the same draws, the rows as spans (`spans` 1), walked (0), or changing from draw to draw (2),
// which is the switch turning inside a frame.
struct SpanRun {
    Path path;
    RowDraw d;
    RowSpans spans_now;
};

}  // namespace

TEST_CASE("spans: draws recorded from the spans of their rows hold the same bytes and counts as those walked") {
    Random random;
    SpanRun walked, spanned, turning;
    RowSet pool[6];
    for (RowSet& rows : pool) rows = some_rows(random, kRows);
    uint32_t generation = 1, game_rows = kRows;
    std::vector<uint32_t> constants = walked.d.constants;
    uint32_t drawn = 0;
    for (int turn = 0; turn < 3000; turn++) {
        CAPTURE(turn);
        const uint32_t what = random.below(20);
        if (what == 0) {
            for (SpanRun* run : {&walked, &spanned, &turning}) run->path.recorder.clear_depth(&g_targets[1], true, false, 0, 0);
            continue;
        }
        if (what == 1) {
            for (SpanRun* run : {&walked, &spanned, &turning}) {
                run->path.recorder.end_frame(&g_targets[0], 960, 544);
                run->path.recorder.present();
                run->path.play();
            }
            continue;
        }
        if (random.below(3) == 0) {
            generation++;
            constants[random.below(kRows * 4)] ^= 0x01000000u;
            game_rows = random.below(5) == 0 ? 1 + random.below(kRows) : kRows;
        }
        const int which = random.below(8) == 0 ? -1 : static_cast<int>(random.below(6));
        const uint32_t buffer_rows = random.below(4) == 0 ? kRows + 2 : kRows;
        const bool turn_spans = random.below(2) == 0;
        for (SpanRun* run : {&walked, &spanned, &turning}) {
            run->d.constants = constants;
            run->d.draw.vertexConstants = run->d.constants.data();
            run->d.draw.vertexConstantBytes = game_rows * 16;
            run->d.info.vertex_generation = generation;
            run->d.info.vertex_buffer_bytes = buffer_rows * 16;
            run->d.info.vertex_rows = nullptr;
            run->d.info.vertex_spans = nullptr;
            if (which >= 0) {
                run->d.reads(pool[which]);
                run->spans_now = row_spans(run->d.rows);
                if (run == &spanned || (run == &turning && turn_spans)) run->d.info.vertex_spans = &run->spans_now;
            }
            run->path.recorder.submit(run->d.draw, run->d.info);
            run->path.play();
        }
        const std::vector<uint8_t>& expected = walked.path.sink.draws.at(drawn).vertex_constants;
        CHECK(spanned.path.sink.draws.at(drawn).vertex_constants == expected);
        // the turning one may take a block of its own where the others topped one up, but holds the rows it reads
        const std::vector<uint8_t>& block_of_turning = turning.path.sink.draws.at(drawn).vertex_constants;
        const uint32_t size_rows = static_cast<uint32_t>(block_of_turning.size() / 16);
        const RowSet need = which >= 0 ? pool[which] : RowSet::first(size_rows);
        for (uint32_t row = 0; row < size_rows; row++) {
            if (!need.has(row)) continue;
            uint32_t want[4] = {};
            if (row < game_rows) std::memcpy(want, constants.data() + row * 4, 16);
            CHECK(std::memcmp(block_of_turning.data() + row * 16, want, 16) == 0);
        }
        drawn++;
    }
    const auto counts = [](SpanRun& run) {
        const jet2::gxm::RecorderStats s = run.path.recorder.stats();
        return std::vector<uint64_t>{s.draws, s.slot_bytes, s.vertex_constant_bytes, s.vertex_constant_blocks};
    };
    CHECK(counts(spanned) == counts(walked));
}

TEST_CASE("spans: with JET2_M49_COUNT the recorder counts the runs, the top-ups and the draws like the one before") {
    setenv("JET2_M49_COUNT", "1", 1);
    Path path;
    unsetenv("JET2_M49_COUNT");
    RowDraw d;
    const auto reads = [&d](const RowSet& rows, RowSpans& spans) {
        d.reads(rows);
        spans = row_spans(rows);
        d.info.vertex_spans = &spans;
    };
    RowSpans spans;
    reads(rows_of({0, 30}), spans);
    path.recorder.submit(d.draw, d.info);   // a block of two runs
    path.recorder.submit(d.draw, d.info);   // the rows of the draw before: nothing to write
    reads(rows_of({0, 9}), spans);
    path.recorder.submit(d.draw, d.info);   // topped up
    d.info.vertex_generation = 6;
    path.recorder.submit(d.draw, d.info);   // a block of its two runs
    const jet2::gxm::RecorderStats s = path.recorder.stats();
    CHECK(s.vertex_constant_blocks == 2);
    CHECK(s.vertex_block_spans == 4);
    CHECK(s.vertex_top_ups == 1);
    CHECK(s.same_rows_draws == 2);
    CHECK(s.same_program_draws == 3);
    CHECK(jet2::gxm::rows_line(s, jet2::gxm::RecorderStats(), 1) ==
          "gxm: constant rows a frame: 2 blocks in 4 runs, 1 topped up; of 4 draws 2 read the rows of the draw before, 3 had its program");
    Path quiet;
    quiet.recorder.submit(d.draw, d.info);
    CHECK(quiet.recorder.stats().vertex_block_spans == 0);
}

// ---- the check of the two copies at start-up (encode.h check_row_copies) ----------------------------------------------

namespace {

// A copy that also changes the byte before the block, and one that changes a byte of the block.
uint32_t spans_past_the_block(uint8_t* to, const void* from, uint32_t bytes, const RowSpans& spans, uint32_t rows) {
    const uint32_t written = write_spans(to, from, bytes, spans, rows);
    to[-1] ^= 1;
    return written;
}
uint32_t lines_with_a_wrong_byte(uint8_t* to, const void* from, uint32_t bytes, uint64_t lines, uint32_t rows) {
    const uint32_t written = write_lines(to, from, bytes, lines, rows);
    to[3] ^= 0x80;
    return written;
}

}  // namespace

TEST_CASE("spans: the start-up check compares both copies with the walk, guards included") {
    const jet2::gxm::RowCheck good = jet2::gxm::check_row_copies();
    CHECK(good.cases == 72);   // nine sets of lines, four source offsets, two copies
    CHECK(good.failures == 0);
    CHECK(jet2::gxm::row_spans_usable());

    jet2::gxm::RowCopies bad;
    bad.spans = spans_past_the_block;
    CHECK(jet2::gxm::check_row_copies(bad).failures == 36);
    CHECK_FALSE(jet2::gxm::row_spans_usable());   // the Recorder walks the rows from here on

    bad = jet2::gxm::RowCopies();
    bad.lines = lines_with_a_wrong_byte;
    CHECK(jet2::gxm::check_row_copies(bad).failures == 36);
    CHECK_FALSE(jet2::gxm::row_spans_usable());

    CHECK(jet2::gxm::check_row_copies().failures == 0);
    CHECK(jet2::gxm::row_spans_usable());
}
