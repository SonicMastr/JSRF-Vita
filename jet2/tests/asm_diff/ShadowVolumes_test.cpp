// MUSASHI/ShadowVolumes.cpp: the assembly against jet2/vita/engine/ShadowVolumes.cpp.
//
// Every loop of the originals is a do-while (a count of 0 runs 2^32 times), so counts start at 1.
#include "asm_diff.h"

#include <vector>

#include "MUSASHI/CDrawBuffer.hpp"

// Defined in ShadowVolumes.cpp but declared in no header.
int __fastcall WriteSideFaces(WORD * out, const ShadowTriangle * t, UINT count);
int __fastcall WriteCap(WORD * out, const WORD * edges);

namespace engine_under_test {
void __fastcall ExtrudeVertices(float * dest, const float * source, int stride);
void __fastcall MarkFacingTriangles(ShadowTriangle * triangles, UINT count);
int __fastcall WriteSideFaces(WORD * out, const ShadowTriangle * t, UINT count);
int __fastcall WriteCap(WORD * out, const WORD * edges);
void __fastcall SetLightVector(const float * vector, const float * matrix, float length);
}

float * g_lightVector;                                  // MeshLists.cpp's globals, which this unit is tested without
__declspec(align(16)) float g_lightVectorStorage[8];

// Stand-ins for what the unit's C++ functions (not tested, never called) refer to: the loader needs them resolved.
CMGameGL * g_drawGraphics;
float * GetCurrentMatrixPointer() { return 0; }
HRESULT CreateShadowVolumeShader(CMGameGL *) { return 0; }
void ReleaseShadowVolumeShader() {}

using namespace asm_diff;

static const int TRIALS = 20000;

static UINT pick_count(int trial) {
    static const UINT fixed[] = {1, 2, 3, 7, 64};
    if (trial % 8 < 5) return fixed[trial % 8];
    return 1 + next_bits() % 80;
}

// A float that is often a special one: zeros, ones, infinities, a denormal, huge and tiny magnitudes.
static float special_float() {
    static const uint32_t specials[] = {0x00000000, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000,
                                        0x00000001, 0x7F000000, 0xFF000000, 0x00800000};
    if (next_bits() % 4 != 0) return next_float();
    float value;
    const uint32_t bits = specials[next_bits() % 10];
    memcpy(&value, &bits, 4);
    return value;
}

static float nan_float() {
    const uint32_t bits = 0x7FC00000u | (next_bits() & 0x003FFFFF);
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

static void set_light() {
    g_lightVector = g_lightVectorStorage;
    for (int i = 0; i < 4; i++) g_lightVectorStorage[i] = next_bits() % 3 == 0 ? special_float() : next_float();
}

static void test_extrude() {
    const int FLOATS = 4 * 2 * 100 + 32;
    __declspec(align(16)) static float source[FLOATS], a[FLOATS], b[FLOATS];
    for (int trial = 0; trial < TRIALS; trial++) {
        set_light();
        const UINT count = pick_count(trial);
        const int stride = (int)(count * 2 + next_bits() % 2);       // an odd stride drops its last bit
        for (int i = 0; i < FLOATS; i++) source[i] = next_bits() % 8 == 0 ? special_float() : next_float();
        if (trial % 16 == 0) source[next_bits() % (count * 4)] = nan_float();

        for (int i = 0; i < FLOATS; i++) a[i] = b[i] = next_float();  // guard values
        ExtrudeVertices(a + 8, source, stride);
        engine_under_test::ExtrudeVertices(b + 8, source, stride);
        expect_same("ExtrudeVertices", a, b, sizeof(a), trial);

        // in place: dest is the source, or starts a vector before or after it, so later reads see earlier stores
        const int shift = (int)(next_bits() % 3) * 4 - 4;
        memcpy(a, source, sizeof(a));
        memcpy(b, source, sizeof(b));
        ExtrudeVertices(a + 8 + shift, a + 8, stride);
        engine_under_test::ExtrudeVertices(b + 8 + shift, b + 8, stride);
        expect_same("ExtrudeVertices in place", a, b, sizeof(a), trial);
    }
}

// Normals that are random, degenerate, NaN, or exactly in the light's plane.
static void random_normal(D3DVECTOR * normal) {
    const float * l = g_lightVector;
    switch (next_bits() % 8) {
    case 0: normal->x = normal->y = normal->z = 0.0f; break;
    case 1: normal->x = nan_float(); normal->y = next_float(); normal->z = next_float(); break;
    case 2: normal->x = l[1]; normal->y = -l[0]; normal->z = 0.0f; break;          // in the plane: dot is zero
    case 3: normal->x = special_float(); normal->y = special_float(); normal->z = special_float(); break;
    default: normal->x = next_float(); normal->y = next_float(); normal->z = next_float(); break;
    }
}

static void test_mark() {
    const int COUNT = 100;
    static ShadowTriangle a[COUNT + 2], b[COUNT + 2];
    for (int trial = 0; trial < TRIALS; trial++) {
        set_light();
        if (trial % 2 == 0) {
            g_lightVector[0] = 1.0f;
            g_lightVector[1] = -1.0f;
            g_lightVector[2] = trial % 4 == 0 ? 1.0f : next_float();
        }
        const UINT count = pick_count(trial);
        for (size_t i = 0; i < sizeof(a) / 4; i++) ((uint32_t *)a)[i] = next_bits();
        for (int i = 0; i < COUNT + 2; i++) random_normal(&a[i].normal);
        memcpy(b, a, sizeof(a));
        MarkFacingTriangles(a + 1, count);
        engine_under_test::MarkFacingTriangles(b + 1, count);
        expect_same("MarkFacingTriangles", a, b, sizeof(a), trial);
    }
}

// A random mesh of `count` triangles over a few vertices (so degenerate triangles and shared edges happen), with
// random facing marks and neighbours.
static void random_mesh(ShadowTriangle * triangles, UINT count) {
    const UINT vertices = 2 + next_bits() % (count + 3);
    const bool wide = next_bits() % 16 == 0;                         // indices up to 0xFFFF, so the carries happen
    for (UINT i = 0; i < count; i++) {
        ShadowTriangle & t = triangles[i];
        for (int k = 0; k < 3; k++) {
            t.index[k] = (WORD)((next_bits() % vertices) * 2);
            if (wide && next_bits() % 2) t.index[k] = next_bits() % 2 ? 0xFFFF : (WORD)next_bits();
            t.neighbour[k] = (WORD)(next_bits() % count);
        }
        t.index[3] = next_bits() % 8 == 0 ? (WORD)next_bits() : t.index[0];
        t.padding = 0;
        t.normal.x = next_float();
        t.normal.y = next_float();
        t.normal.z = next_float();
        const uint32_t kind = next_bits() % 8;
        t.facing = kind < 4 ? 0u : kind < 7 ? 0xFFFFFFFFu : next_bits();
    }
}

static void test_side_faces() {
    const int COUNT = 100;
    const size_t OUT_WORDS = COUNT * 18 + 32;
    static ShadowTriangle mesh[COUNT];
    static WORD a[OUT_WORDS], b[OUT_WORDS];
    // For the aliased calls: neighbour indices can then be anything, so the area covers all 65536 records.
    const size_t ZONE = 65536 * sizeof(ShadowTriangle) + 64;
    static std::vector<unsigned char> zone_a(ZONE), zone_b(ZONE);
    const size_t USED = COUNT * sizeof(ShadowTriangle) + OUT_WORDS * 2;

    for (int trial = 0; trial < TRIALS; trial++) {
        const UINT count = pick_count(trial);
        random_mesh(mesh, count);
        for (size_t i = 0; i < OUT_WORDS; i++) a[i] = b[i] = (WORD)next_bits();
        const int ra = WriteSideFaces(a + 8, mesh, count);
        const int rb = engine_under_test::WriteSideFaces(b + 8, mesh, count);
        expect_same("WriteSideFaces count", &ra, &rb, 4, trial);
        expect_same("WriteSideFaces", a, b, sizeof(a), trial);

        // the output overlaps the triangle records
        memset(zone_a.data(), 0, USED);
        memset(zone_b.data(), 0, USED);
        memcpy(zone_a.data(), mesh, count * sizeof(ShadowTriangle));
        memcpy(zone_b.data(), mesh, count * sizeof(ShadowTriangle));
        const size_t offset = (next_bits() % (count * sizeof(ShadowTriangle))) & ~(size_t)1;
        const int za = WriteSideFaces((WORD *)(zone_a.data() + offset), (ShadowTriangle *)zone_a.data(), count);
        const int zb = engine_under_test::WriteSideFaces((WORD *)(zone_b.data() + offset),
                                                         (ShadowTriangle *)zone_b.data(), count);
        expect_same("WriteSideFaces aliased count", &za, &zb, 4, trial);
        expect_same("WriteSideFaces aliased", zone_a.data(), zone_b.data(), USED, trial);
    }
}

// True when WriteCap(words + out, words + edges) ends within the buffer and within a step limit. The original has no
// bound, so a test input must be checked first.
static bool cap_terminates(const std::vector<WORD> & words, size_t out, size_t edges) {
    std::vector<WORD> copy(words);
    const WORD first = copy[edges];
    WORD current = copy[edges + 1];
    for (int step = 0; step < 600; step++) {
        size_t record = edges + 6;
        while (record + 1 < copy.size() && copy[record] != current) record += 6;
        if (record + 1 >= copy.size()) return false;
        const WORD next = copy[record + 1];
        if (next == first) return true;
        if (out + 3 > copy.size()) return false;
        copy[out++] = first;
        copy[out++] = next;
        copy[out++] = current;
        current = next;
    }
    return false;
}

static int g_capCalls = 0, g_capTriangles = 0;

// Runs both WriteCap on copies of `words` and compares the whole buffer; `words` is left as the original made it.
static void compare_cap(std::vector<WORD> & words, size_t out, size_t edges, const char * what, int trial) {
    if (!cap_terminates(words, out, edges)) return;
    std::vector<WORD> other(words);
    const int ra = WriteCap(words.data() + out, words.data() + edges);
    const int rb = engine_under_test::WriteCap(other.data() + out, other.data() + edges);
    g_capCalls++;
    g_capTriangles += ra;
    expect_same(what, &ra, &rb, 4, trial);
    expect_same(what, words.data(), other.data(), words.size() * 2, trial);
}

// A loop of edges (a path of `length` distinct vertices back to its start), its first edge in record 0 and the rest
// shuffled among unrelated records.
static void test_cap_loops() {
    for (int trial = 0; trial < TRIALS; trial++) {
        const UINT length = pick_count(trial);
        const UINT extra = next_bits() % 8;
        std::vector<WORD> loop(length);
        const WORD base = next_bits() % 4 == 0 ? (WORD)(0xFFFF - 2 * length) : (WORD)(next_bits() % 1000);
        for (UINT i = 0; i < length; i++) loop[i] = (WORD)(base + 2 * i + 1);
        for (UINT i = length; i > 1; i--) {
            const UINT j = next_bits() % i;
            const WORD swap = loop[i - 1];
            loop[i - 1] = loop[j];
            loop[j] = swap;
        }
        const UINT records = length + extra + 1;
        std::vector<WORD> words(records * 6 + length * 3 + 64);
        for (size_t i = 0; i < words.size(); i++) words[i] = (WORD)next_bits();
        std::vector<UINT> order;                      // where edges 1 .. length - 1 go, among records 1 ..
        for (UINT i = 1; i < records; i++) order.push_back(i);
        for (size_t i = order.size(); i > 1; i--) {
            const size_t j = next_bits() % i;
            const UINT swap = order[i - 1];
            order[i - 1] = order[j];
            order[j] = swap;
        }
        const size_t shift = trial % 2 ? 4 : 0;       // the second cap starts at word 4 of the first record
        words[shift] = loop[0];
        words[shift + 1] = loop[1 % length];
        for (UINT i = 1; i < length; i++) {
            words[shift + order[i - 1] * 6] = loop[i];
            words[shift + order[i - 1] * 6 + 1] = loop[(i + 1) % length];
        }
        if (length == 1) {                            // the self edge must also be found by the search
            words[shift + order[0] * 6] = loop[0];
            words[shift + order[0] * 6 + 1] = loop[0];
        }
        const size_t out = shift + records * 6 + 8;
        std::vector<WORD> copy(words);
        compare_cap(copy, out, shift, "WriteCap", trial);

        // the output overlaps the edge records
        const size_t aliased = shift + next_bits() % (records * 6);
        copy = words;
        compare_cap(copy, aliased, shift, "WriteCap aliased", trial);
    }
}

// The game's sequence on random meshes: mark, side faces, then the two caps of the side faces' buffer.
static void test_volume() {
    for (int trial = 0; trial < TRIALS; trial++) {
        set_light();
        const UINT count = pick_count(trial);
        std::vector<ShadowTriangle> mesh(count);
        random_mesh(mesh.data(), count);
        if (trial % 2 == 0) {
            // a ring of triangles over count edges, so the boundary of the lit set is a simple loop more often
            for (UINT i = 0; i < count; i++) {
                mesh[i].index[0] = mesh[i].index[3] = (WORD)(i * 2);
                mesh[i].index[1] = (WORD)(((i + 1) % count) * 2);
                mesh[i].index[2] = (WORD)(count * 2);
                mesh[i].neighbour[0] = (WORD)(count > 1 ? (i + 1) % count : 0);
            }
        }
        std::vector<ShadowTriangle> marked(mesh);
        MarkFacingTriangles(mesh.data(), count);
        engine_under_test::MarkFacingTriangles(marked.data(), count);
        expect_same("volume mark", mesh.data(), marked.data(), count * sizeof(ShadowTriangle), trial);

        std::vector<WORD> words(count * 36 + 64, 0);
        std::vector<WORD> other(words);
        int triangles = WriteSideFaces(words.data(), mesh.data(), count);
        const int rewritten = engine_under_test::WriteSideFaces(other.data(), mesh.data(), count);
        expect_same("volume sides count", &triangles, &rewritten, 4, trial);
        expect_same("volume sides", words.data(), other.data(), words.size() * 2, trial);
        compare_cap(words, triangles * 3, 0, "volume cap 1", trial);
        compare_cap(words, triangles * 3 + count * 3, 4, "volume cap 2", trial);
    }
}

static void test_set_light() {
    for (int trial = 0; trial < TRIALS; trial++) {
        float vector[4], matrix[16];
        for (int i = 0; i < 4; i++) vector[i] = trial % 3 == 0 ? special_float() : next_float();
        for (int i = 0; i < 16; i++) matrix[i] = trial % 5 == 0 ? special_float() : next_float();
        if (trial % 16 == 1) vector[0] = vector[1] = vector[2] = 0.0f;
        const float length = trial % 7 == 0 ? special_float() : next_float();
        // A NaN with a payload only among finite inputs: where it meets the default NaN that infinities make, which
        // of the two comes out depends on the operand order of an addition, which the compiler is free to swap.
        if (trial % 16 == 2 && trial % 3 != 0 && trial % 5 != 0 && trial % 7 != 0) matrix[next_bits() % 11] = nan_float();

        __declspec(align(16)) float a[8], b[8];
        for (int i = 0; i < 8; i++) a[i] = b[i] = next_float();
        g_lightVector = a;
        SetLightVector(vector, matrix, length);
        g_lightVector = b;
        engine_under_test::SetLightVector(vector, matrix, length);
        expect_same("SetLightVector", a, b, sizeof(a), trial);

        // the vector is the light vector itself
        memcpy(a, vector, 16);
        memcpy(b, vector, 16);
        g_lightVector = a;
        SetLightVector(a, matrix, length);
        g_lightVector = b;
        engine_under_test::SetLightVector(b, matrix, length);
        expect_same("SetLightVector in place", a, b, sizeof(a), trial);

        // the light vector lies inside the matrix
        float ma[16], mb[16];
        memcpy(ma, matrix, sizeof(ma));
        memcpy(mb, matrix, sizeof(mb));
        const int at = (int)(next_bits() % 13);
        g_lightVector = ma + at;
        SetLightVector(vector, ma, length);
        g_lightVector = mb + at;
        engine_under_test::SetLightVector(vector, mb, length);
        expect_same("SetLightVector in matrix", ma, mb, sizeof(ma), trial);
    }
}

int main() {
    test_extrude();
    test_mark();
    test_side_faces();
    test_cap_loops();
    test_volume();
    test_set_light();
    printf("WriteCap: %d calls compared, %d triangles\n", g_capCalls, g_capTriangles);
    if (g_capCalls < 10000) {
        printf("FAIL WriteCap: too few inputs end\n");
        g_failures++;
    }
    return finish("ShadowVolumes");
}
