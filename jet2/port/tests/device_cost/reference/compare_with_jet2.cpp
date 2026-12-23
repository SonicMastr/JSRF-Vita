// Runs host/shaders.cpp's RunVertexProgram, from the user's Jet2 clone, beside jet2/port/device/position_program.cpp
// on programs and registers made by chance: the position must be the same in every bit (or not a number in both).
// run.sh builds this when the clone is there; extract_run_vertex_program.py takes the function out of the clone
// into a folder outside the repository.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <vector>

#include "../program_words.h"
#include "position_program.h"

void RunVertexProgram(const uint32_t * program, unsigned int length, const float v[16][4], const float c[192][4],
                      float pos[4]);

using jet2::device::PositionProgram;
using namespace program_words;

namespace {

bool same(float a, float b) { return (isnan(a) && isnan(b)) || memcmp(&a, &b, sizeof a) == 0; }

double now_ns() {
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return double(time.tv_sec) * 1e9 + double(time.tv_nsec);
}

// How many lanes of `ours` are not Jet2's; the first few are printed.
unsigned differing(const char * which, int program, const float jet2[4], const float ours[4]) {
    static unsigned printed = 0;
    unsigned count = 0;
    for (int lane = 0; lane < 4; lane++) {
        if (same(jet2[lane], ours[lane])) continue;
        count++;
        if (printed++ < 10)
            printf("program %d, %s, lane %d: Jet2 %.9g, ours %.9g\n", program, which, lane, double(jet2[lane]),
                   double(ours[lane]));
    }
    return count;
}

}  // namespace

int main() {
    const int kPrograms = 100000, kVertices = 4;
    Random random(837);
    unsigned long long differences = 0, kept = 0, whole = 0;
    double jet2_ns = 0, cut_ns = 0;
    for (int n = 0; n < kPrograms; n++) {
        const std::vector<uint32_t> words = random_program(random);
        const unsigned length = unsigned(words.size() / 4);
        PositionProgram cut, everything;
        cut.build(words.data(), length);
        everything.build(words.data(), length, PositionProgram::Keep::kEverything);
        kept += cut.steps();
        whole += length;
        Registers registers[kVertices];
        float jet2[kVertices][4], ours[kVertices][4], all[4];
        for (Registers & one : registers) fill(random, one);

        const double start = now_ns();
        for (int vertex = 0; vertex < kVertices; vertex++)
            RunVertexProgram(words.data(), length, registers[vertex].v, registers[vertex].c, jet2[vertex]);
        const double between = now_ns();
        for (int vertex = 0; vertex < kVertices; vertex++) cut.run(registers[vertex].v, registers[vertex].c, ours[vertex]);
        const double end = now_ns();
        jet2_ns += between - start;
        cut_ns += end - between;

        for (int vertex = 0; vertex < kVertices; vertex++) {
            everything.run(registers[vertex].v, registers[vertex].c, all);
            differences += differing("cut to the position", n, jet2[vertex], ours[vertex]);
            differences += differing("everything", n, jet2[vertex], all);
        }
    }
    const double runs = double(kPrograms) * kVertices;
    printf("position program against Jet2's RunVertexProgram: %d programs, %d vertices each, %llu lanes differ; "
           "kept %llu of %llu instructions; on this PC %.0f ns a vertex against %.0f\n",
           kPrograms, kVertices, differences, kept, whole, cut_ns / runs, jet2_ns / runs);
    return differences ? 1 : 0;
}
