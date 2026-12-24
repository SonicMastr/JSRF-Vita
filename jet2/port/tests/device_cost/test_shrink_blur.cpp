// The small picture's blur (device/shrink_shader.h) reads the places it always read, now with coordinates the vertex
// program makes. The reference below is the blur written out per pixel, as the pixel shader computed it before: the
// middle of the pixel, mirrored from inside outside the rows drawn, plus seventeen offsets. The port side is the
// vertex constants interpolated down the three bands of rows the draw has.
#include <algorithm>
#include <cmath>

#include "doctest.h"
#include "shrink_shader.h"

namespace {

using jet2::device::ShrinkConstants;

constexpr int kWidth = 192, kHeight = 145;             // the small picture
constexpr int kSceneWidth = 768, kSceneHeight = 580;   // the picture it is made from

struct Read {
    double u, v, weight;
};

void reference_reads(double u, double v, Read reads[17]) {
    const double ex = 1.0 / kWidth, ey = 1.0 / kHeight;
    const double y = v - 0.5, fold = 0.375 - 3 * ey;
    v = 0.5 + (y < 0 ? -1.0 : 1.0) * (fold - std::fabs(fold - std::fabs(y)));
    static const double at[8][2] = {{1.5, 0},           {0, 1.5},           {1.0607, 1.0607}, {1.0607, -1.0607},
                                    {2.7716, 1.1481},   {-1.1481, 2.7716},  {1.1481, 2.7716}, {-2.7716, 1.1481}};
    int n = 0;
    reads[n++] = {u, v, 4 / 28.0};
    for (int i = 0; i < 8; i++)
        for (double sign : {1.0, -1.0})
            reads[n++] = {u + sign * at[i][0] * ex, v + sign * at[i][1] * ey, (i < 4 ? 2 : 1) / 28.0};
}

// The same pixel's reads as the draw makes them: the pixel shader weighs read 0 by 4, 1 to 8 by 2 and 9 to 16 by 1,
// and takes read k from TEXCOORDk's xy, or read 10 + k from TEXCOORDk's zw.
void port_reads(const ShrinkConstants& c, double u, double v, Read reads[17]) {
    int band = 0;
    while (band < 2 && v > (1.0 - c.edges[band + 1][0]) / 2) ++band;
    const double top = (1.0 - c.edges[band][0]) / 2, bottom = (1.0 - c.edges[band + 1][0]) / 2;
    const double share = (v - top) / (bottom - top);
    const double row = c.edges[band][1] + share * (double(c.edges[band + 1][1]) - c.edges[band][1]);
    for (int k = 0; k < 17; k++) {
        const float* tap = k < 10 ? &c.tap[k][0] : &c.tap[k - 10][2];
        reads[k] = {u + tap[0], row + tap[1], (k == 0 ? 4 : k <= 8 ? 2 : 1) / 28.0};
    }
}

// A bilinear read of the scene's picture holding a hard step edge: 1 where a texel's middle is past the edge.
double step_read(double u, double v, double nx, double ny, double edge) {
    const double x = u * kSceneWidth - 0.5, y = v * kSceneHeight - 0.5;
    const double x0 = std::floor(x), y0 = std::floor(y);
    double sum = 0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            const double weight = (i ? x - x0 : 1 - (x - x0)) * (j ? y - y0 : 1 - (y - y0));
            if (nx * (x0 + i + 0.5) + ny * (y0 + j + 0.5) > edge) sum += weight;
        }
    return sum;
}

double blur(const Read reads[17], double nx, double ny, double edge) {
    double sum = 0;
    for (int k = 0; k < 17; k++) sum += reads[k].weight * step_read(reads[k].u, reads[k].v, nx, ny, edge);
    return sum;
}

}  // namespace

TEST_CASE("shrink blur: the vertex program's coordinates are the places the pixel program read") {
    const ShrinkConstants c = jet2::device::shrink_constants(kWidth, kHeight);
    CHECK(c.edges[0][0] == 1.0f);   // the bands cover the picture from top to bottom
    CHECK(c.edges[3][0] == -1.0f);
    double worst = 0, weights = 0, top = 1, bottom = 0;
    for (int j = 0; j < kHeight; j++)
        for (int i = 0; i < kWidth; i++) {
            const double u = (i + 0.5) / kWidth, v = (j + 0.5) / kHeight;
            Read before[17], after[17];
            reference_reads(u, v, before);
            port_reads(c, u, v, after);
            for (int k = 0; k < 17; k++) {
                worst = std::max(worst, std::fabs(before[k].u - after[k].u) * kSceneWidth);
                worst = std::max(worst, std::fabs(before[k].v - after[k].v) * kSceneHeight);
                weights = std::max(weights, std::fabs(before[k].weight - after[k].weight));
                top = std::min(top, after[k].v);
                bottom = std::max(bottom, after[k].v);
            }
        }
    CHECK(worst < 0.001);   // texels of the scene's picture
    CHECK(weights == 0);
    // the scene is drawn in the rows from an eighth to seven eighths (game_patches.py): no read leaves them
    CHECK(top > 0.125);
    CHECK(bottom < 0.875);
}

TEST_CASE("shrink blur: a full-contrast step edge comes out as before") {
    const ShrinkConstants c = jet2::device::shrink_constants(kWidth, kHeight);
    double worst = 0;
    for (int angle = 0; angle < 180; angle += 15) {
        const double nx = std::cos(angle * 3.14159265358979 / 180), ny = std::sin(angle * 3.14159265358979 / 180);
        for (int j : {0, 1, 15, 72, 130, 144})
            for (int i : {24, 96, 97, 170}) {
                const double u = (i + 0.5) / kWidth, v = (j + 0.5) / kHeight;
                Read before[17], after[17];
                reference_reads(u, v, before);
                port_reads(c, u, v, after);
                const double middle = nx * u * kSceneWidth + ny * before[0].v * kSceneHeight;
                for (double offset = -14; offset <= 14; offset += 0.37)
                    worst = std::max(worst, std::fabs(blur(before, nx, ny, middle + offset) -
                                                      blur(after, nx, ny, middle + offset)) *
                                                255);
            }
    }
    CHECK(worst < 1.0);   // in 1/255
}

TEST_CASE("shrink blur: six triangles cover the picture once, all wound alike") {
    const ShrinkConstants c = jet2::device::shrink_constants(kWidth, kHeight);
    double covered = 0;
    for (int t = 0; t < 6; t++) {
        double x[3], y[3];
        for (int n = 0; n < 3; n++) {
            const uint32_t id = jet2::device::kShrinkIndices[3 * t + n];
            CHECK(id / 2 >= uint32_t(t / 2));   // a corner of its own band
            CHECK(id / 2 <= uint32_t(t / 2 + 1));
            x[n] = (id & 1) * 2.0 - 1;
            y[n] = c.edges[id >> 1][0];
        }
        const double area = ((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) / 2;
        CHECK(area < 0);   // clockwise, as the one triangle it replaces
        covered -= area;
    }
    CHECK(covered == doctest::Approx(4.0));
}
