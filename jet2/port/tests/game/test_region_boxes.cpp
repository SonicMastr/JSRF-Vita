// The boxes kept for a stage's regions (game/region_boxes.h): the game's questions which region has a place, without
// and with the edits of game/region_patches.py, on random regions (boxes, turned boxes, volumes open to a side, volumes
// of any six planes) and on those of the stage files named as arguments. test_region_boxes.py writes the game's
// functions (the .inc files).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <random>
#include <string>
#include <utility>
#include <vector>

#include "region_boxes.h"
#include "volume_inside.h"

static bool g_on = true;
extern "C" int jet2_region_boxes_on(void) { return g_on; }

typedef unsigned int UINT;
typedef int BOOL;
typedef uint32_t DWORD;
struct D3DVECTOR {
    float x, y, z;
};
struct Pointer {
    void * p;
};
struct StageSubRegion {
    D3DVECTOR bounds[12];
};
struct StageVisual {
    D3DVECTOR bounds[12];
    Pointer subs;
    UINT subCount;
    Pointer visible;
    UINT visibleCount;
};
struct StageVisuals {
    Pointer regions;
    UINT count;
};
#define REGIONS(visuals) ((StageVisual *)(visuals)->regions.p)

static DWORD g_regionsInSight[8];
static long g_tests;   // volumes asked
static BOOL someVecsDirectionCheck(D3DVECTOR * place, D3DVECTOR * volume) {
    g_tests++;
    return jet2_inside_volume(&place->x, &volume[0].x);
}
static int HostFreeCam() { return 0; }

// The two forms of the game's class; the marks of a region are its number and the one after it.
#define REGIONS_CLASS                                                                       \
    struct CStageRegions {                                                                  \
        StageVisuals * visuals;                                                             \
        DWORD visible[8];                                                                   \
        void setFirstMember(StageVisuals * visuals);                                        \
        void UpdateVisibleRegions(D3DVECTOR * position);                                    \
        int FindRegion(D3DVECTOR * position, int hint);                                     \
    };                                                                                      \
    static void MarkSeen(CStageRegions * regions, UINT r) { regions->visible[7] ^= r + 1; } \
    static void MarkAll(CStageRegions *) {}
namespace original {
REGIONS_CLASS
#include "original.inc"
}
namespace patched {
REGIONS_CLASS
#include "patched.inc"
}

static int g_failures;
#define CHECK(condition)                                                                  \
    do {                                                                                  \
        if (!(condition) && ++g_failures < 20) printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
    } while (0)

static std::mt19937 g_random(79);
static int pick(int from, int to) { return std::uniform_int_distribution<int>(from, to)(g_random); }
static float real(float from, float to) { return std::uniform_real_distribution<float>(from, to)(g_random); }

struct Stage {
    std::vector<StageVisual> regions;
    std::vector<std::vector<StageSubRegion>> parts;
    std::vector<std::vector<UINT>> lists;
    StageVisuals visuals;
    std::vector<D3DVECTOR> corners;   // places to ask about, and around
    void done() {
        for (size_t r = 0; r < regions.size(); r++) {
            regions[r].subs.p = parts[r].data();
            regions[r].subCount = (UINT)parts[r].size();
            regions[r].visible.p = lists[r].data();
            regions[r].visibleCount = (UINT)lists[r].size();
            for (int plane = 0; plane < 6; plane++) corners.push_back(regions[r].bounds[plane]);
            for (const StageSubRegion & part : parts[r])
                for (int plane = 0; plane < 6; plane++) corners.push_back(part.bounds[plane]);
        }
        visuals = {{regions.data()}, (UINT)regions.size()};
    }
};

// A volume around a place: six planes facing out of it. `turned`: a box turned by any angles; `any`: six planes of any
// direction, which may leave it open; `open`: one side is none (its normal is 0, which every place passes).
static void random_volume(D3DVECTOR * bounds, const D3DVECTOR & middle, float size, bool turned, bool any, bool open) {
    float axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    if (turned) {
        const float a = real(0, 6.3f), b = real(0, 6.3f), ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
        const float turn[3][3] = {{ca, 0, -sa}, {sa * sb, cb, ca * sb}, {sa * cb, -sb, ca * cb}};
        memcpy(axes, turn, sizeof axes);
    }
    for (int plane = 0; plane < 6; plane++) {
        float * p = &bounds[plane].x, * n = &bounds[6 + plane].x;
        const float sign = plane % 2 ? -1.0f : 1.0f, off = real(0.1f, size);
        for (int i = 0; i < 3; i++) n[i] = any ? real(-1, 1) : sign * axes[plane / 2][i];
        for (int i = 0; i < 3; i++) p[i] = (&middle.x)[i] + n[i] * off;
        if (open && plane == 3) n[0] = n[1] = n[2] = 0.0f;
    }
}

static Stage random_stage() {
    Stage stage;
    const float wide = pick(0, 3) == 0 ? 30000.0f : 800.0f;
    const int count = pick(1, 60), kind = pick(0, 3);
    for (int r = 0; r < count; r++) {
        const D3DVECTOR middle = {real(-wide, wide), real(-100, 100), real(-wide, wide)};
        StageVisual region = {};
        random_volume(region.bounds, middle, 200, kind >= 1, kind >= 2, pick(0, 9) == 0);
        if (pick(0, 40) == 0) region.bounds[pick(0, 11)].y = pick(0, 1) ? NAN : INFINITY;
        std::vector<StageSubRegion> parts(pick(0, 3));
        for (StageSubRegion & part : parts)
            random_volume(part.bounds, middle, 200, kind >= 1, kind == 3, pick(0, 9) == 0);
        std::vector<UINT> list(pick(0, 5));
        for (UINT & seen : list) seen = (UINT)pick(0, count - 1);
        stage.regions.push_back(region);
        stage.parts.push_back(parts);
        stage.lists.push_back(list);
    }
    return stage;
}

// The regions of a stage's file (StageBinFile: the offset of the visuals at 0x10; the rest is counted from there).
static bool stage_of_file(const char * name, Stage & stage) {
    FILE * file = fopen(name, "rb");
    if (!file) return false;
    std::vector<unsigned char> bytes;
    unsigned char some[4096];
    for (size_t got; (got = fread(some, 1, sizeof some, file)) != 0;) bytes.insert(bytes.end(), some, some + got);
    fclose(file);
    const auto word = [&](size_t at) { uint32_t w; memcpy(&w, &bytes.at(at + 3) - 3, 4); return w; };
    const uint32_t base = word(0x10), regions = word(base + 4), count = word(base + 8);
    for (uint32_t r = 0; r < count; r++) {
        const size_t at = base + regions + 0x154 * r;
        StageVisual region = {};
        memcpy(region.bounds, &bytes.at(at + 0x8F) - 0x8F, 0x90);
        std::vector<StageSubRegion> parts(word(at + 0x94));
        for (size_t k = 0; k < parts.size(); k++) memcpy(&parts[k], &bytes.at(base + word(at + 0x90) + 0x90 * k), 0x90);
        std::vector<UINT> list(word(at + 0x9C));
        for (size_t k = 0; k < list.size(); k++) list[k] = word(base + word(at + 0x98) + 4 * k);
        stage.regions.push_back(region);
        stage.parts.push_back(parts);
        stage.lists.push_back(list);
    }
    return true;
}

static D3DVECTOR place_near(const Stage & stage) {
    const D3DVECTOR a = stage.corners[pick(0, (int)stage.corners.size() - 1)];
    const D3DVECTOR b = stage.corners[pick(0, (int)stage.corners.size() - 1)];
    const int kind = pick(0, 99);
    if (kind == 0) return {real(-1e6f, 1e6f), real(-1e6f, 1e6f), real(-1e6f, 1e6f)};
    if (kind == 1) return {pick(0, 1) ? NAN : INFINITY, a.y, a.z};
    if (kind < 30) return a;   // on a plane
    if (kind < 50) return {a.x, b.y, a.z};
    if (kind < 80) return {a.x + real(-1, 1), a.y + real(-1, 1), a.z + real(-1, 1)};
    return {a.x + real(-200, 200), a.y + real(-50, 50), a.z + real(-200, 200)};
}

struct Sum {
    long asked, found, before, after, again;   // again: volumes asked when a question comes again at once
};

static void compare(Stage & stage, int places, Sum & sum) {
    original::CStageRegions game = {};
    patched::CStageRegions port = {};
    game.setFirstMember(&stage.visuals);
    port.setFirstMember(&stage.visuals);
    CHECK(port.visuals == &stage.visuals && jet2_regions::kept.of == &stage.visuals);
    UINT listed = 0;
    for (const StageVisual & region : stage.regions) listed += region.visibleCount;
    CHECK(jet2_regions::listed<StageVisual>(&stage.visuals) == listed);
    std::vector<std::pair<D3DVECTOR, int>> questions;   // some come again later, with the same hint or another
    for (int k = 0; k < places; k++) {
        D3DVECTOR place = place_near(stage);
        int hint = pick(0, 2) ? -1 : pick(-2, (int)stage.regions.size() + 1);
        if (!questions.empty() && pick(0, 1)) {
            const auto & before = questions[pick(0, (int)questions.size() - 1)];
            place = before.first;
            if (pick(0, 3)) hint = before.second;
        }
        if (questions.size() < 100) questions.push_back({place, hint});
        g_tests = 0;
        const int want = game.FindRegion(&place, hint);
        sum.before += g_tests, g_tests = 0;
        const int got = port.FindRegion(&place, hint);
        sum.after += g_tests;
        CHECK(got == want);
        sum.asked++, sum.found += want >= 0, g_tests = 0;
        CHECK(port.FindRegion(&place, hint) == want);
        CHECK(g_tests == 0 || hint < -1);
        sum.again += g_tests;
        game.UpdateVisibleRegions(&place);
        DWORD in_sight[8];
        memcpy(in_sight, g_regionsInSight, sizeof in_sight);
        port.UpdateVisibleRegions(&place);
        CHECK(memcmp(game.visible, port.visible, sizeof port.visible) == 0);
        CHECK(memcmp(in_sight, g_regionsInSight, sizeof in_sight) == 0);
    }
}

static void print(const char * what, const Sum & sum) {
    printf("region boxes, %s: %ld places, %ld in a region; volumes asked %.1f a place, by the boxes %.1f\n", what,
           sum.asked, sum.found, (double)sum.before / sum.asked, (double)sum.after / sum.asked);
}

static void random_regions() {
    Sum sum = {};
    for (int i = 0; i < 1500; i++) {
        Stage stage = random_stage();
        stage.done();
        compare(stage, 400, sum);
    }
    CHECK(sum.found > sum.asked / 10 && sum.after < sum.before / 2);
    print("random", sum);
}

// Without boxes, every region is asked: the switch, regions that are not those of the boxes, more than there are bits
// for, and no stage.
static void without_boxes() {
    Stage stage = random_stage(), other = random_stage();
    while (stage.regions.size() < 20) stage = random_stage();
    stage.done(), other.done();
    patched::CStageRegions port = {};
    port.setFirstMember(&stage.visuals);
    D3DVECTOR middle = stage.corners[0];
    port.FindRegion(&middle, -1);
    for (bool on : {false, true}) {   // an answer remembered is used only with the switch
        g_on = on, g_tests = 0;
        port.FindRegion(&middle, -1);
        CHECK((g_tests == 0) == on);
    }
    original::CStageRegions game = {};
    game.visuals = port.visuals = &other.visuals;   // another stage's regions, without its boxes: no answer of this one
    CHECK(port.FindRegion(&middle, -1) == game.FindRegion(&middle, -1));
    const float place[3] = {1000, 50000, 1000};
    CHECK(jet2_regions::Near(&stage.visuals, place).from(0) > 0);
    CHECK(jet2_regions::Near(&other.visuals, place).from(0) == 0);
    g_on = false;
    CHECK(jet2_regions::Near(&stage.visuals, place).from(0) == 0);
    g_on = true;
    UINT listed = 0;
    for (const StageVisual & region : other.regions) listed += region.visibleCount;
    CHECK(jet2_regions::listed<StageVisual>(&other.visuals) == listed);
    port.setFirstMember(NULL);
    CHECK(jet2_regions::kept.of == NULL);
    D3DVECTOR at = {0, 0, 0};
    CHECK(port.FindRegion(&at, -1) == -1);
    Stage many;
    many.regions.assign(257, stage.regions[0]);
    many.parts.resize(257), many.lists.resize(257);
    many.done();
    port.setFirstMember(&many.visuals);
    CHECK(jet2_regions::kept.of == NULL);
    many.visuals.count = 256;
    port.setFirstMember(&many.visuals);
    CHECK(jet2_regions::kept.of == &many.visuals);
    CHECK(jet2_regions::Near(&many.visuals, &at.x).from(0) >= 256);   // no region has a part: none can have a place
}

int main(int count, char ** names) {
    random_regions();
    without_boxes();
    Sum sum = {};
    for (int k = 1; k < count; k++) {
        Stage stage;
        CHECK(stage_of_file(names[k], stage));
        stage.done();
        if (!stage.regions.empty()) compare(stage, 20000, sum);
    }
    if (count > 1) print("the disc's stages", sum);
    else printf("region boxes: SKIPPED the disc's stages: set JSRF_DISC to the extracted disc\n");
    if (g_failures) printf("%d checks failed\n", g_failures);
    return g_failures != 0;
}
