// The runs of a mesh (gxm/runs.h) against a brute force check: every triangle of a run that is left out draws no pixel.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "doctest.h"
#include "runs.h"

using namespace jet2::gxm;

namespace {

struct Mesh {
    std::vector<float> vertices;   // float4 each
    std::vector<uint32_t> indices;
    bool strip = false;

    uint32_t vertex_count() const { return static_cast<uint32_t>(vertices.size() / 4); }
    uint32_t triangles() const {
        return strip ? static_cast<uint32_t>(indices.size()) - 2 : static_cast<uint32_t>(indices.size() / 3);
    }
    // The corners of triangle t as the GPU takes them: a strip's odd triangle is turned, so that all face alike.
    void corners(uint32_t t, uint32_t (&out)[3]) const {
        const uint32_t at = strip ? t : t * 3;
        out[0] = indices[at];
        out[1] = indices[at + 1];
        out[2] = indices[at + 2];
        if (strip && (t & 1)) std::swap(out[0], out[1]);
    }
    uint32_t add(float x, float y, float z) {
        vertices.insert(vertices.end(), {x, y, z, 1.0f});
        return vertex_count() - 1;
    }
    std::unique_ptr<MeshRuns> runs(uint32_t size, bool keep_indices = false) const {
        RunSettings settings;
        settings.order = strip ? CellOrder::kStrip : CellOrder::kList;
        settings.run_triangles = size;
        settings.keep_indices = keep_indices;
        return build_runs(vertices.data(), 4, vertex_count(), indices.data(), static_cast<uint32_t>(indices.size()),
                          settings);
    }
};

struct Random {
    std::mt19937 bits;
    explicit Random(uint32_t seed) : bits(seed) {}
    float uniform(float low, float high) { return std::uniform_real_distribution<float>(low, high)(bits); }
    uint32_t below(uint32_t n) { return std::uniform_int_distribution<uint32_t>(0, n - 1)(bits); }
    bool chance(float p) { return uniform(0, 1) < p; }
};

// A curved sheet of side x side quads over a random patch, so that neighbouring triangles face alike.
void add_sheet(Mesh& mesh, Random& random, uint32_t side) {
    const float origin[3] = {random.uniform(-60, 60), random.uniform(-60, 60), random.uniform(-60, 60)};
    float u[3], v[3], bend[3];
    for (int k = 0; k < 3; ++k) {
        u[k] = random.uniform(-4, 4);
        v[k] = random.uniform(-4, 4);
        bend[k] = random.chance(0.5f) ? random.uniform(-0.3f, 0.3f) : 0.0f;
    }
    const uint32_t base = mesh.vertex_count();
    for (uint32_t j = 0; j <= side; ++j)
        for (uint32_t i = 0; i <= side; ++i) {
            float p[3];
            for (int k = 0; k < 3; ++k)
                p[k] = origin[k] + u[k] * i + v[k] * j + bend[k] * ((float(i) - side / 2.0f) * (float(j) - side / 2.0f));
            mesh.add(p[0], p[1], p[2]);
        }
    const auto at = [&](uint32_t i, uint32_t j) { return base + j * (side + 1) + i; };
    if (mesh.strip) {
        // one strip a row, rows joined by degenerate triangles
        for (uint32_t j = 0; j < side; ++j) {
            if (!mesh.indices.empty()) {
                mesh.indices.push_back(mesh.indices.back());
                mesh.indices.push_back(at(0, j));
            }
            for (uint32_t i = 0; i <= side; ++i) {
                mesh.indices.push_back(at(i, j));
                mesh.indices.push_back(at(i, j + 1));
            }
        }
    } else {
        for (uint32_t j = 0; j < side; ++j)
            for (uint32_t i = 0; i < side; ++i) {
                const uint32_t q[6] = {at(i, j), at(i + 1, j), at(i, j + 1), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
                mesh.indices.insert(mesh.indices.end(), q, q + 6);
            }
    }
}

Mesh random_mesh(Random& random, bool strip) {
    Mesh mesh;
    mesh.strip = strip;
    const uint32_t sheets = 1 + random.below(12);
    for (uint32_t s = 0; s < sheets; ++s) add_sheet(mesh, random, 2 + random.below(14));
    // loose triangles, some without an area: a corner twice, or three corners in one line
    const uint32_t loose = random.below(40);
    for (uint32_t t = 0; t < loose; ++t) {
        const float x = random.uniform(-50, 50), y = random.uniform(-50, 50), z = random.uniform(-50, 50);
        const uint32_t a = mesh.add(x, y, z);
        const uint32_t b = mesh.add(x + random.uniform(-3, 3), y + random.uniform(-3, 3), z + random.uniform(-3, 3));
        const uint32_t kind = random.below(4);
        const uint32_t c = kind == 0   ? a
                           : kind == 1 ? mesh.add(x, y, z)
                                       : mesh.add(x + random.uniform(-3, 3), y + random.uniform(-3, 3), z);
        if (mesh.strip) {
            mesh.indices.push_back(mesh.indices.back());
            mesh.indices.insert(mesh.indices.end(), {a, a, b, c});
        } else {
            mesh.indices.insert(mesh.indices.end(), {a, b, c});
        }
    }
    return mesh;
}

struct Scene {
    ClipRows clip;
    float viewport[4];
    PixelRect pixels;
};

// A camera looking from `eye` along a random turn, with a perspective or an orthographic projection, mirrored or not.
Scene random_scene(Random& random) {
    double r[3][3];
    {
        const double a = random.uniform(0, 6.3f), b = random.uniform(-1.5f, 1.5f), c = random.uniform(0, 6.3f);
        const double ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b), cc = std::cos(c),
                     sc = std::sin(c);
        const double m[3][3] = {{ca * cc - sa * sb * sc, -sa * cb, ca * sc + sa * sb * cc},
                                {sa * cc + ca * sb * sc, ca * cb, sa * sc - ca * sb * cc},
                                {-cb * sc, sb, cb * cc}};
        std::memcpy(r, m, sizeof r);
    }
    const double eye[3] = {random.uniform(-90, 90), random.uniform(-90, 90), random.uniform(-90, 90)};
    double view[3][4];
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) view[i][k] = r[i][k];
        view[i][3] = -(r[i][0] * eye[0] + r[i][1] * eye[1] + r[i][2] * eye[2]);
    }
    const bool mirrored = random.chance(0.3f);
    const bool orthographic = random.chance(0.15f);
    const double sx = (mirrored ? -1 : 1) * random.uniform(0.7f, 3.0f), sy = random.uniform(0.7f, 3.0f);
    Scene scene;
    for (int k = 0; k < 4; ++k) {
        if (orthographic) {
            scene.clip.x[k] = view[0][k] * sx * 0.02;
            scene.clip.y[k] = view[1][k] * sy * 0.02;
            scene.clip.w[k] = k == 3 ? 1.0 : 0.0;
        } else {
            scene.clip.x[k] = view[0][k] * sx;
            scene.clip.y[k] = view[1][k] * sy;
            scene.clip.w[k] = view[2][k];
        }
    }
    scene.viewport[0] = random.chance(0.8f) ? 0.0f : 100.0f;
    scene.viewport[1] = random.chance(0.8f) ? 0.0f : 40.0f;
    scene.viewport[2] = random.chance(0.8f) ? 960.0f : 320.0f;
    scene.viewport[3] = random.chance(0.8f) ? 544.0f : 240.0f;
    scene.pixels = {0, 0, 960, 544};
    if (random.chance(0.2f)) scene.pixels = {128, 64, 512, 256};
    return scene;
}

struct Projected {
    double x, y, w;   // pixels, and the clip w
};

template <typename Number>
Projected project(const Scene& scene, const float* p) {
    const auto row = [&](const double* g) {
        return static_cast<Number>(static_cast<Number>(g[0]) * p[0] + static_cast<Number>(g[1]) * p[1] +
                                   static_cast<Number>(g[2]) * p[2] + static_cast<Number>(g[3]));
    };
    const Number x = row(scene.clip.x), y = row(scene.clip.y), w = row(scene.clip.w);
    const double half_width = scene.viewport[2] * 0.5, half_height = scene.viewport[3] * 0.5;
    return {scene.viewport[0] + half_width + double(x) / double(w) * half_width,
            scene.viewport[1] + half_height - double(y) / double(w) * half_height, double(w)};
}

// Whether the triangle draws no pixel of the scene's rectangle, by its own three vertices: nothing of the code under
// test is used. Errs to "it may".
template <typename Number>
bool shows_nothing(const Scene& scene, const Mesh& mesh, uint32_t t, uint8_t cull) {
    uint32_t c[3];
    mesh.corners(t, c);
    const float* p[3] = {&mesh.vertices[c[0] * 4], &mesh.vertices[c[1] * 4], &mesh.vertices[c[2] * 4]};
    if (std::memcmp(p[0], p[1], 12) == 0 || std::memcmp(p[1], p[2], 12) == 0 || std::memcmp(p[0], p[2], 12) == 0)
        return true;
    Projected v[3];
    for (int i = 0; i < 3; ++i) v[i] = project<Number>(scene, p[i]);
    if (v[0].w < 0 && v[1].w < 0 && v[2].w < 0) return true;
    if (!(v[0].w > 0 && v[1].w > 0 && v[2].w > 0)) return false;
    const PixelRect& r = scene.pixels;
    if (v[0].x < r.left && v[1].x < r.left && v[2].x < r.left) return true;
    if (v[0].x > r.right && v[1].x > r.right && v[2].x > r.right) return true;
    if (v[0].y < r.top && v[1].y < r.top && v[2].y < r.top) return true;
    if (v[0].y > r.bottom && v[1].y > r.bottom && v[2].y > r.bottom) return true;
    // y runs down: a positive area is clockwise on the screen, the front (CULL_BACK culls the others)
    const double area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);
    if (cull == gpu::CULL_FRONT) return area > 0;
    if (cull == gpu::CULL_BACK) return area < 0;
    return false;
}

std::vector<bool> left_out_triangles(const MeshRuns& runs, const uint32_t* mask) {
    std::vector<bool> out(runs.triangles, false);
    for (uint32_t k = 0; k < runs.count; ++k) {
        if (mask[k / 32] >> (k % 32) & 1) continue;
        uint32_t first, last;
        runs.triangles_of(k, first, last);
        for (uint32_t t = first; t < last; ++t) out[t] = true;
    }
    return out;
}

// test_runs with the whole mesh asked first, as a draw does it.
bool tested(const MeshRuns& runs, const RunView& view, uint32_t* mask, RunCounts& counts) {
    return test_runs(runs.set(), view, test_mesh(run_box_of(&runs), view), mask, counts);
}

struct Tally {
    uint64_t triangles = 0, left = 0, wrong = 0;
};

// `real` is the cull mode the brute force judges by: what is left out draws nothing under it.
void trial(Random& random, Tally& tally, uint8_t real) {
    const Mesh mesh = random_mesh(random, random.chance(0.4f));
    const uint32_t size = 8u << random.below(4);
    const std::unique_ptr<MeshRuns> runs = mesh.runs(size);
    if (!runs) return;
    for (int turn = 0; turn < 6; ++turn) {
        const Scene scene = random_scene(random);
        const RunView view = run_view(scene.clip, scene.viewport, scene.pixels);
        uint32_t mask[kRunWords];
        RunCounts counts;
        const bool any = tested(*runs, view, mask, counts);
        const std::vector<bool> out = left_out_triangles(*runs, mask);
        const uint64_t left = static_cast<uint64_t>(std::count(out.begin(), out.end(), true));
        CHECK(any == (left < runs->triangles));
        CHECK(counts.outside_triangles == left);
        tally.triangles += runs->triangles;
        tally.left += left;
        for (uint32_t t = 0; t < runs->triangles; ++t) {
            if (!out[t]) continue;
            if (!shows_nothing<double>(scene, mesh, t, real) || !shows_nothing<float>(scene, mesh, t, real)) ++tally.wrong;
        }
    }
}

}  // namespace

TEST_CASE("runs: a run's box is six bytes, holds its triangles' corners and is at most a step larger on a side") {
    CHECK(sizeof(RunBytes) == 6);
    Random random(5);
    for (int i = 0; i < 300; ++i) {
        const Mesh mesh = random_mesh(random, random.chance(0.4f));
        const std::unique_ptr<MeshRuns> runs = mesh.runs(8u << random.below(3));
        if (!runs) continue;
        for (uint32_t k = 0; k < runs->count; ++k) {
            double low[3], high[3];
            runs->box_of(k, low, high);
            float least[3] = {1e30f, 1e30f, 1e30f}, most[3] = {-1e30f, -1e30f, -1e30f};
            uint32_t first, last;
            runs->triangles_of(k, first, last);
            for (uint32_t t = first; t < last; ++t) {
                uint32_t c[3];
                mesh.corners(t, c);
                for (const uint32_t at : c)
                    for (int axis = 0; axis < 3; ++axis) {
                        least[axis] = std::min(least[axis], mesh.vertices[at * 4 + axis]);
                        most[axis] = std::max(most[axis], mesh.vertices[at * 4 + axis]);
                    }
            }
            for (int axis = 0; axis < 3; ++axis) {
                REQUIRE(low[axis] <= least[axis]);
                REQUIRE(high[axis] >= most[axis]);
                REQUIRE(low[axis] >= least[axis] - runs->set().step[axis] * 1.001);
                REQUIRE(high[axis] <= most[axis] + runs->set().step[axis] * 1.001);
            }
        }
    }
}

TEST_CASE("runs: every triangle of a run left out draws no pixel, for random meshes, cameras and cull modes") {
    Random random(1234);
    Tally tally;
    for (int i = 0; i < 600; ++i) trial(random, tally, static_cast<uint8_t>(random.below(3)));
    CHECK(tally.wrong == 0);
    MESSAGE("triangles " << tally.triangles << ", left out " << tally.left);
    CHECK(tally.left > tally.triangles / 5);   // not vacuous
}

TEST_CASE("runs: the brute force catches a test that leaves out too much") {
    // the test is told of a narrower view than the brute force judges by
    Random random(99);
    uint64_t wrong = 0;
    for (int i = 0; i < 60; ++i) {
        const Mesh mesh = random_mesh(random, random.chance(0.4f));
        const std::unique_ptr<MeshRuns> runs = mesh.runs(16);
        if (!runs) continue;
        const Scene scene = random_scene(random);
        PixelRect narrow = scene.pixels;
        narrow.right = (narrow.left + narrow.right) / 2;
        uint32_t mask[kRunWords];
        RunCounts counts;
        tested(*runs, run_view(scene.clip, scene.viewport, narrow), mask, counts);
        const std::vector<bool> out = left_out_triangles(*runs, mask);
        for (uint32_t t = 0; t < runs->triangles; ++t)
            if (out[t] && !shows_nothing<double>(scene, mesh, t, gpu::CULL_NONE)) ++wrong;
    }
    CHECK(wrong > 0);
}

namespace {

// A flat square of side x side quads in the z = 10 plane around (cx, cy), its triangles clockwise seen from z = 0 with
// x right and y up: (x, y+1), (x+1, y+1), (x, y) goes right, then down and left, which is clockwise.
Mesh square(uint32_t side, float cx, float cy, bool strip = false) {
    Mesh mesh;
    mesh.strip = strip;
    for (uint32_t j = 0; j <= side; ++j)
        for (uint32_t i = 0; i <= side; ++i)
            mesh.add(cx + float(i) - side / 2.0f, cy + float(j) - side / 2.0f, 10.0f);
    const auto at = [&](uint32_t i, uint32_t j) { return j * (side + 1) + i; };
    if (strip) {
        for (uint32_t i = 0; i <= side; ++i) {
            mesh.indices.push_back(at(i, 0));
            mesh.indices.push_back(at(i, 1));
        }
    } else {
        for (uint32_t j = 0; j < side; ++j)
            for (uint32_t i = 0; i < side; ++i) {
                const uint32_t q[6] = {at(i, j + 1), at(i + 1, j + 1), at(i, j),
                                       at(i + 1, j + 1), at(i + 1, j), at(i, j)};
                mesh.indices.insert(mesh.indices.end(), q, q + 6);
            }
    }
    return mesh;
}

// Looking along +z from the origin: X = x, Y = y, W = z.
Scene ahead() {
    Scene scene;
    scene.clip = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    scene.viewport[0] = 0;
    scene.viewport[1] = 0;
    scene.viewport[2] = 960;
    scene.viewport[3] = 544;
    scene.pixels = {0, 0, 960, 544};
    return scene;
}

bool drawn(const Mesh& mesh, const Scene& scene, RunCounts* counted = nullptr) {
    const std::unique_ptr<MeshRuns> runs = mesh.runs(8);
    REQUIRE(runs != nullptr);
    uint32_t mask[kRunWords];
    RunCounts counts;
    const bool any = tested(*runs, run_view(scene.clip, scene.viewport, scene.pixels), mask, counts);
    if (counted != nullptr) *counted = counts;
    return any;
}

}  // namespace

TEST_CASE("runs: outside one edge of the pixels or behind the eye is left out, across the eye's plane is not") {
    for (const bool strip : {false, true}) {
        CAPTURE(strip);
        RunCounts counts;
        CHECK(drawn(square(8, 0, 0, strip), ahead()));
        // X/W = 1 at the right edge: x = 10 at z = 10
        CHECK_FALSE(drawn(square(8, 20, 0, strip), ahead(), &counts));
        CHECK(counts.outside_triangles == square(8, 20, 0, strip).triangles());
        CHECK_FALSE(drawn(square(8, -20, 0, strip), ahead()));
        CHECK_FALSE(drawn(square(8, 0, 20, strip), ahead()));
        CHECK_FALSE(drawn(square(8, 0, -20, strip), ahead()));
        CHECK(drawn(square(8, 14, 0, strip), ahead()));   // x from 10 on: it touches the edge
        Scene behind = ahead();
        behind.clip.w[2] = -1;
        CHECK_FALSE(drawn(square(8, 0, 0, strip), behind));
        // the eye's plane cuts the square: kept, whatever the sides say
        Scene across = ahead();
        across.clip.w[0] = 1;
        across.clip.w[2] = 0;
        CHECK(drawn(square(8, 0, 0, strip), across));
    }
}

TEST_CASE("runs: a mesh wholly in view is drawn whole, wholly out it is left out, and only a cut one has runs") {
    const Scene scene = ahead();
    const auto side = [](const Mesh& mesh, const Scene& of) {
        return test_mesh(run_box_of(mesh.runs(8).get()), run_view(of.clip, of.viewport, of.pixels)).side;
    };
    CHECK(side(square(8, 0, 0), scene) == MeshSide::kWhole);
    CHECK(side(square(8, 20, 0), scene) == MeshSide::kOut);
    CHECK(side(square(8, 0, -20), scene) == MeshSide::kOut);
    CHECK(side(square(8, 14, 0), scene) == MeshSide::kCut);   // the right edge, x = 10, crosses it
    CHECK(side(square(8, 8, 0), scene) == MeshSide::kCut);
    Scene behind = ahead();
    behind.clip.w[2] = -1;
    CHECK(side(square(8, 0, 0), behind) == MeshSide::kOut);
    Scene across = ahead();
    across.clip.w[0] = 1;
    across.clip.w[2] = 0;
    CHECK(side(square(8, 0, 0), across) == MeshSide::kCross);
    CHECK(run_box_of(nullptr).order == CellOrder::kNone);
    CHECK(run_box_of(nullptr).count == 0);
    const std::unique_ptr<MeshRuns> runs = square(8, 0, 0).runs(8);
    CHECK(run_box_of(runs.get()).count == runs->count);
    CHECK(run_box_of(runs.get()).order == CellOrder::kList);
}

TEST_CASE("runs: what test_mesh says holds for random meshes and views") {
    Random random(31);
    int sides[4] = {};
    for (int i = 0; i < 1500; ++i) {
        Mesh mesh = random_mesh(random, random.chance(0.4f));
        if (random.chance(0.5f))   // a small one, so that many are wholly in or out
            for (size_t at = 0; at < mesh.vertices.size(); ++at)
                if (at % 4 != 3) mesh.vertices[at] *= 0.05f;
        const std::unique_ptr<MeshRuns> runs = mesh.runs(8);
        if (!runs) continue;
        const Scene scene = random_scene(random);
        const RunView view = run_view(scene.clip, scene.viewport, scene.pixels);
        const MeshSide side = test_mesh(run_box_of(runs.get()), view).side;
        ++sides[static_cast<int>(side)];
        if (side == MeshSide::kOut) {
            for (uint32_t t = 0; t < runs->triangles; ++t) {
                REQUIRE(shows_nothing<double>(scene, mesh, t, gpu::CULL_NONE));
                REQUIRE(shows_nothing<float>(scene, mesh, t, gpu::CULL_NONE));
            }
        } else if (side == MeshSide::kWhole) {
            uint32_t mask[kRunWords];
            RunCounts counts;
            tested(*runs, view, mask, counts);
            CHECK(counts.outside_runs == 0);   // nothing is lost by looking at no run
        }
    }
    for (const int n : sides) CHECK(n > 20);
}

// The other side of the brute force: what a run's box clearly shows nothing of is left out, so that a test that keeps
// too much is caught too. "Clearly": by ten times the test's own margins.
TEST_CASE("runs: a run whose box lies clearly behind the eye or clearly outside an edge is left out") {
    Random random(47);
    uint64_t clear = 0, behind_the_eye = 0;
    for (int i = 0; i < 1500; ++i) {
        const Mesh mesh = random_mesh(random, random.chance(0.4f));
        const std::unique_ptr<MeshRuns> runs = mesh.runs(8);
        if (!runs) continue;
        const Scene scene = random_scene(random);
        const RunView view = run_view(scene.clip, scene.viewport, scene.pixels);
        uint32_t mask[kRunWords];
        RunCounts counts;
        tested(*runs, view, mask, counts);
        double planes[5][4];   // w, then the four edges
        for (int k = 0; k < 4; ++k) planes[0][k] = view.w[k];
        for (int e = 0; e < 4; ++e) {
            planes[e + 1][0] = view.x[e];
            planes[e + 1][1] = view.y[e];
            planes[e + 1][2] = view.z[e];
            planes[e + 1][3] = view.one[e];
        }
        double slack[5];
        for (int p = 0; p < 5; ++p) {
            double terms = std::fabs(planes[p][3]);
            for (int a = 0; a < 3; ++a) terms += std::fabs(planes[p][a]) * (std::fabs(runs->centre[a]) + runs->half[a]);
            slack[p] = terms * 1e-4 + (p == 0 ? 2e-3 : 0);
        }
        double nearest = planes[0][3];   // the least w over the mesh's box
        for (int a = 0; a < 3; ++a)
            nearest += planes[0][a] * runs->centre[a] - std::fabs(planes[0][a]) * runs->half[a];
        for (uint32_t k = 0; k < runs->count; ++k) {
            double low[3], high[3];
            runs->box_of(k, low, high);
            const auto most = [&](int p) {
                double sum = planes[p][3];
                for (int a = 0; a < 3; ++a) sum += planes[p][a] * (planes[p][a] > 0 ? high[a] : low[a]);
                return sum;
            };
            const bool behind = most(0) < -slack[0];
            bool outside = false;
            for (int p = 1; p < 5; ++p) outside |= nearest > slack[0] && most(p) < -slack[p];
            if (!behind && !outside) continue;
            ++clear;
            behind_the_eye += behind;
            CHECK_FALSE((mask[k / 32] >> (k % 32) & 1) != 0);
        }
    }
    CHECK(clear > 1000);
    CHECK(behind_the_eye > 100);
}

TEST_CASE("runs: meshes no runs are made for") {
    Mesh mesh = square(8, 0, 0);
    CHECK(mesh.runs(8) != nullptr);
    CHECK(mesh.runs(128) == nullptr);   // one run
    Mesh w = mesh;
    w.vertices[3] = 2.0f;
    CHECK(w.runs(8) == nullptr);
    Mesh nan = mesh;
    nan.vertices[0] = std::nanf("");
    CHECK(nan.runs(8) == nullptr);
    Mesh outside = mesh;
    outside.indices[5] = outside.vertex_count();
    CHECK(outside.runs(8) == nullptr);
    RunSettings none;
    CHECK(build_runs(mesh.vertices.data(), 4, mesh.vertex_count(), mesh.indices.data(),
                     static_cast<uint32_t>(mesh.indices.size()), none) == nullptr);
}

TEST_CASE("runs: a long mesh gets longer runs, never more than kMaxRuns") {
    const Mesh mesh = square(200, 0, 0);
    const std::unique_ptr<MeshRuns> runs = mesh.runs(8);
    REQUIRE(runs != nullptr);
    CHECK(runs->count <= kMaxRuns);
    CHECK(runs->run_triangles == 32);
    CHECK(runs->count == (80000 + 31) / 32);
    CHECK(runs->set().count == runs->count);
    CHECK(runs->words.size() * 4 >= RunSet::bytes_for(runs->count));
}

TEST_CASE("runs: the ranges drawn in order are the mesh less the runs left out") {
    Random random(7);
    for (int trial_number = 0; trial_number < 400; ++trial_number) {
        const Mesh mesh = random_mesh(random, random.chance(0.4f));
        const std::unique_ptr<MeshRuns> runs = mesh.runs(8, true);
        if (!runs) continue;
        uint32_t mask[kRunWords] = {};
        const float density = random.uniform(0, 1);
        for (uint32_t k = 0; k < runs->count; ++k)
            if (random.chance(density)) mask[k / 32] |= 1u << (k % 32);
        std::vector<bool> wanted(mesh.indices.size(), false);
        for (uint32_t k = 0; k < runs->count; ++k) {
            if (!(mask[k / 32] >> (k % 32) & 1)) continue;
            uint32_t first, last;
            runs->triangles_of(k, first, last);
            const DrawRange r = runs->indices_of(first, last);
            std::fill_n(wanted.begin() + r.first, r.count, true);
        }
        const uint32_t gap = random.chance(0.5f) ? 0 : random.below(100);
        DrawRange ranges[kMaxDrawRanges];
        const uint32_t count = run_ranges(runs->set(), mask, gap, ranges);
        REQUIRE(count <= kMaxDrawRanges);
        std::vector<bool> got(mesh.indices.size(), false);
        uint32_t end = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const DrawRange& r = ranges[i];
            if (i != 0) CHECK(r.first > end + gap);   // in order, and apart
            REQUIRE(r.first + r.count <= mesh.indices.size());
            if (mesh.strip) {
                CHECK(r.first % 2 == 0);   // a strip's range begins at an even triangle
                CHECK(r.count >= 3);
            } else {
                CHECK(r.first % 3 == 0);
                CHECK(r.count % 3 == 0);
            }
            std::fill_n(got.begin() + r.first, r.count, true);
            end = r.first + r.count;
        }
        for (size_t i = 0; i < wanted.size(); ++i)
            if (wanted[i]) REQUIRE(got[i]);
        if (gap == 0 && count < kMaxDrawRanges) {
            // nothing but what was wanted
            for (size_t i = 0; i < wanted.size(); ++i) REQUIRE(got[i] == wanted[i]);
        }
        // the vertices only the indices outside the ranges use
        std::vector<uint8_t> in(mesh.vertex_count(), 0), out_of(mesh.vertex_count(), 0);
        for (size_t i = 0; i < got.size(); ++i) (got[i] ? in : out_of)[mesh.indices[i]] = 1;
        uint32_t only_out = 0;
        for (uint32_t v = 0; v < mesh.vertex_count(); ++v) only_out += out_of[v] && !in[v];
        std::vector<uint8_t> scratch;
        CHECK(vertices_left_out(*runs, ranges, count, scratch) == only_out);
    }
}

TEST_CASE("runs: a strip's ranges hold the triangles of their runs with the winding they had") {
    const Mesh mesh = square(64, 0, 0, true);
    const std::unique_ptr<MeshRuns> runs = mesh.runs(16);
    REQUIRE(runs != nullptr);
    uint32_t mask[kRunWords] = {};
    mask[0] = 0b1010;
    DrawRange ranges[kMaxDrawRanges];
    REQUIRE(run_ranges(runs->set(), mask, 0, ranges) == 2);
    CHECK(ranges[0].first == 16);
    CHECK(ranges[0].count == 18);
    CHECK(ranges[1].first == 48);
    CHECK(ranges[1].count == 18);
}
