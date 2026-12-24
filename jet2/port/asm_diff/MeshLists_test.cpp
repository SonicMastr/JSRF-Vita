// MUSASHI/MeshLists.cpp: the assembly against jet2/vita/engine/MeshLists.cpp. CopyRows is static in MeshLists.cpp, so
// its original is reached through its one caller, CVertexDrawBuffer::WriteVertices, with a vertex buffer whose lock
// gives out the output.
//
// Every trial lays all the data of one call (inputs, tables, outputs) in one "world" buffer with 64 guard bytes at
// each end, runs each version on its own copy and compares the whole copies. Counts of 0 are not tried: every loop
// of the assembly is "dec ecx; jne", which runs until it faults.
#include "asm_diff.h"

#include "MUSASHI/CDrawBuffer.hpp"

// The functions of other units that MeshLists.cpp calls outside its assembly. None is called here, but the loader
// refuses a call that is left unresolved, so each gets a body that traps.
#define TRAP_STAND_IN(name) __asm__(".text\n.globl " name "\n.type " name ", @function\n" name ":\n ud2\n")
TRAP_STAND_IN("VirtualAlloc");
TRAP_STAND_IN("VirtualFree");
TRAP_STAND_IN("VirtualProtect");
TRAP_STAND_IN("_Z13AddToRegistryPvS_");
TRAP_STAND_IN("_Z16ChangeProtectionPvmm");
TRAP_STAND_IN("_Z17AllocZeroedMemoryj");
TRAP_STAND_IN("_Z18RemoveFromRegistryPvS_");
TRAP_STAND_IN("_Z18WriteSmoothNormalsPvP13CVertexBuffermPK15MeshDescription");
TRAP_STAND_IN("_ZN11CDrawBuffer13ReleaseBufferEv");
TRAP_STAND_IN("_ZN11CDrawBuffer18CreateVertexBufferEjm");
TRAP_STAND_IN("_ZN13CVectorBuffer13CreateVectorsEjm");

namespace engine_under_test {
void CopyRows(void * dest, const void * source, UINT rows, int stride);
void WriteOutlineSegment(float * dest, const float * source, UINT selector, const float * table, float scale);
void WriteOutlineSegmentSwapped(float * dest, const float * source, UINT selector, const float * table, float scale);
void WriteOutlineSegmentAdvance(float * dest, const float * source, UINT selector, const float * table, float scale);
void WriteOutlineSegmentAdvanceSwapped(float * dest, const float * source, UINT selector, const float * table,
    float scale);
void WriteOutlineSegments(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale);
void WriteOutlineSegmentsSwapped(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale);
void WriteOutlineSegmentsAdvance(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale);
void WriteOutlineSegmentsAdvanceSwapped(float * dest, const float * source, UINT count, int stride,
    const float * table, float scale);
void WriteOutlineEdges(float * dest, const float * source, UINT count, int stride, const float * table, float scale);
void WriteOutlineEdgesAdvance(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale);
void __fastcall BuildQuadVertices(DWORD * dest, const QuadDesc * desc, const BYTE * memory);
void SkinVertices(float * dest, const float * source, const float * matrices, UINT count, int stride);
void SkinPositions(float * dest, const float * source, const float * matrices, UINT count, int stride);
void TransformVerticesByBone(float * dest, const float * source, const float * matrices, UINT count, int stride);
void TransformPositionsByBone(float * dest, const float * source, const float * matrices, UINT count, int stride);
void InterpolatePositions(float * dest, const float * from, const float * to, UINT count, int stride, float t);
void InterpolateVertices(float * dest, const float * from, const float * to, UINT count, int stride, float t,
    int directionOffset);
}

using namespace asm_diff;

namespace {

const int kTrials = 10000;
const size_t kGuard = 64;
const size_t kWorld = 1 << 17;

alignas(64) uint8_t g_input[kWorld];
alignas(64) uint8_t g_original[kWorld];
alignas(64) uint8_t g_rewritten[kWorld];
alignas(16) float g_palette[256 * 16];
alignas(16) float g_sinCos[4096 * 2];
const float * g_matrixPointer;

uint32_t pick(uint32_t count) { return next_bits() % count; }

size_t align16(size_t offset) { return (offset + 15) & ~(size_t)15; }

// A finite float, with zeros of both signs, denormals, infinities and huge values now and then.
float edge_float() {
    switch (pick(32)) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return 1.0e-41f;
    case 3: return -1.0e-41f;
    case 4: return INFINITY;
    case 5: return -INFINITY;
    case 6: return 3.0e38f;
    case 7: return 1.0f;
    default: return next_float();
    }
}

void fill_world(size_t size) {
    float * values = (float *)g_input;
    for (size_t i = 0; i < size / 4; i++) values[i] = edge_float();
}

float * floats(uint8_t * world, size_t offset) { return (float *)(world + offset); }

// Runs both versions on copies of the input world and compares every byte of them.
template <typename Original, typename Rewritten>
void compare(const char * what, size_t size, int trial, Original original, Rewritten rewritten) {
    if (size > kWorld) {
        printf("test bug: world of %zu bytes\n", size);
        g_failures++;
        return;
    }
    memcpy(g_original, g_input, size);
    memcpy(g_rewritten, g_input, size);
    original(g_original);
    rewritten(g_rewritten);
    if (memcmp(g_original, g_rewritten, size) != 0) {
        size_t at = 0;
        while (g_original[at] == g_rewritten[at]) at++;
        at &= ~(size_t)3;
        if (g_failures < 10) printf("first difference of %s at offset %zu of %zu\n", what, at, size);
        expect_same(what, g_original + at, g_rewritten + at, 4, trial);
    }
}

// The counts the loops branch on, then random ones.
UINT pick_count(UINT minimum) {
    static const UINT fixed[] = {1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 33};
    const UINT count = pick(2) ? fixed[pick(11)] : 1 + pick(200);
    return count < minimum ? minimum : count;
}

float pick_weight() {
    switch (pick(8)) {
    case 0: return 0.0f;
    case 1: return 1.0f;
    case 2: return 0.5f;
    case 3: return -0.75f;
    case 4: return 1.5f;
    default: return next_float(1.0f);
    }
}

// ---- CopyRows ----

// A vertex buffer as far as WriteVertices uses one: slot 4 locks (gives out g_lockData), slot 5 unlocks.
BYTE * g_lockData;
HRESULT __stdcall fake_lock(void *, BYTE ** data, DWORD) {
    *data = g_lockData;
    return 0;
}
HRESULT __stdcall fake_unlock(void *) { return 0; }
void * g_bufferSlots[6] = {nullptr, nullptr, nullptr, nullptr, (void *)fake_lock, (void *)fake_unlock};
void ** g_fakeBuffer = g_bufferSlots;

void original_copy_rows(void * dest, const void * source, UINT rows, int stride) {
    alignas(16) static uint8_t storage[sizeof(CVertexDrawBuffer)];
    CVertexDrawBuffer * drawBuffer = (CVertexDrawBuffer *)storage;
    drawBuffer->buffer = (CVertexBuffer *)&g_fakeBuffer;
    g_lockData = (BYTE *)dest;
    drawBuffer->CVertexDrawBuffer::WriteVertices(source, rows, stride);
}

void test_copy_rows(int trial) {
    const UINT rows = pick_count(2);   // 0 and 1 never leave the pair loop
    static const int strides[] = {0, 16, 32, 64, -16};
    const int stride = strides[pick(5)];
    const size_t span = (size_t)(stride < 0 ? -stride : stride) * rows + 16;
    const size_t from = kGuard + (stride < 0 ? span : 0);
    size_t to = align16(kGuard + 2 * span);
    const int alias = pick(6);
    if (alias == 0) to = from;
    if (alias == 1) to = from + 16;
    if (alias == 2) to = from - 16;
    const size_t size = align16(kGuard + 2 * span) + rows * 16 + kGuard;
    fill_world(size);
    compare("CopyRows", size, trial,
        [&](uint8_t * w) { original_copy_rows(w + to, w + from, rows, stride); },
        [&](uint8_t * w) { engine_under_test::CopyRows(w + to, w + from, rows, stride); });
}

// ---- single outline segments ----

typedef void (*SegmentFunction)(float *, const float *, UINT, const float *, float);

void test_segment(const char * what, SegmentFunction original, SegmentFunction rewritten, int trial) {
    const size_t table = kGuard, source = kGuard + 64;
    size_t dest = kGuard + 128;
    switch (pick(8)) {
    case 0: dest = source; break;
    case 1: dest = table; break;            // the advancing kinds read table[4..7] after these stores
    case 2: dest = source - 8; break;
    case 3: dest = table + 16; break;
    }
    const size_t size = kGuard + 256 + kGuard;
    fill_world(size);
    if (pick(16) == 0) floats(g_input, source)[pick(4)] = NAN;
    const UINT selector = next_bits();
    const float scale = edge_float();
    compare(what, size, trial,
        [&](uint8_t * w) { original(floats(w, dest), floats(w, source), selector, floats(w, table), scale); },
        [&](uint8_t * w) { rewritten(floats(w, dest), floats(w, source), selector, floats(w, table), scale); });
}

// ---- runs of outline segments and edges ----

typedef void (*RunFunction)(float *, const float *, UINT, int, const float *, float);

void test_run(const char * what, RunFunction original, RunFunction rewritten, bool edges, int trial) {
    const UINT count = pick_count(edges ? 2 : 1);   // edges with 1 point never leave their loop
    static const int strides[] = {0, 16, 32, 48, -16, -32};
    const int stride = strides[pick(6)];
    const size_t step = (size_t)(stride < 0 ? -stride : stride);
    const size_t table = kGuard;
    const size_t sourceStart = kGuard + 32;
    const size_t source = sourceStart + (stride < 0 ? step * (count - 1) : 0);
    size_t dest = align16(sourceStart + step * count + 16);
    const size_t destSize = edges ? (size_t)(count - 1) * 96 : (size_t)count * 48;
    const size_t size = dest + destSize + kGuard;
    switch (pick(10)) {
    case 0: dest = source; break;          // the output overwrites later inputs
    case 1: dest = table; break;
    case 2: dest = sourceStart + 8; break;
    }
    fill_world(size);
    if (edges) {
        // small whole coordinates give ties between |dx| and |dy|, and NaN takes the unordered branch
        const bool coarse = pick(2) == 0;
        for (size_t at = sourceStart; at + 16 <= sourceStart + step * (count - 1) + 16; at += 16) {
            float * point = floats(g_input, at);
            if (coarse) {
                point[0] = (float)((int)pick(5) - 2);
                point[1] = (float)((int)pick(5) - 2);
                if (pick(8) == 0) point[pick(2)] = -0.0f;
            }
            if (pick(32) == 0) point[pick(2)] = NAN;
        }
    }
    const float scale = edge_float();
    compare(what, size, trial,
        [&](uint8_t * w) { original(floats(w, dest), floats(w, source), count, stride, floats(w, table), scale); },
        [&](uint8_t * w) { rewritten(floats(w, dest), floats(w, source), count, stride, floats(w, table), scale); });
}

// ---- BuildQuadVertices ----

// A float whose bits can never be a NaN: it may be read back as a scale when the output lies over the input.
uint32_t word_without_nan() { return next_bits() & 0xBFFFFFFFu; }

void test_build_quad(int trial) {
    const size_t desc = kGuard, matrix = kGuard + 64, memory = kGuard + 128;
    size_t dest = memory + 8 * 0x60 + 64;
    const size_t size = dest + 0x60 + kGuard;
    const UINT block = pick(8);
    fill_world(size);
    // the matrix and the vectors stay finite: two NaN operands would test the compiler's operand order, not ours
    for (int i = 0; i < 16; i++) floats(g_input, matrix)[i] = next_float(10.0f);
    for (size_t at = memory; at < memory + 8 * 0x60; at += 0x18) {
        float * vertex = floats(g_input, at);
        for (int i = 0; i < 3; i++) vertex[i] = pick(16) == 0 ? -0.0f : next_float();
        ((uint32_t *)vertex)[3] = word_without_nan();
        ((uint32_t *)vertex)[4] = word_without_nan();
    }
    QuadDesc * quad = (QuadDesc *)(g_input + desc);
    quad->x = next_float();
    quad->y = next_float();
    quad->z = next_float();
    switch (pick(5)) {
    case 0: quad->angle = 0; break;
    case 1: quad->angle = 1; break;                 // not zero, but masked to table entry 0
    case 2: quad->angle = next_bits() | 0x80000000u; break;
    default: quad->angle = next_bits(); break;
    }
    quad->color = word_without_nan();
    quad->block = block;
    quad->scaleX = next_float(4.0f);
    quad->scaleY = next_float(4.0f);
    switch (pick(8)) {
    case 0: dest = memory + block * 0x60; break;    // in place over the block
    case 1: dest = memory + block * 0x60 + 12; break;
    case 2: dest = desc; break;                     // the rotated path reads the scales again per vertex
    case 3: dest = desc + 8; break;
    }
    compare("BuildQuadVertices", size, trial,
        [&](uint8_t * w) {
            g_matrixPointer = floats(w, matrix);
            BuildQuadVertices((DWORD *)(w + dest), (const QuadDesc *)(w + desc), w + memory);
        },
        [&](uint8_t * w) {
            g_matrixPointer = floats(w, matrix);
            engine_under_test::BuildQuadVertices((DWORD *)(w + dest), (const QuadDesc *)(w + desc), w + memory);
        });
}

// ---- skinning and bone transforms ----

typedef void (*BoneFunction)(float *, const float *, const float *, UINT, int);

void fill_palette() {
    for (int i = 0; i < 256 * 16; i++) g_palette[i] = edge_float();
}

// `destShrink`: how much shorter a destination vertex is than a source one; `bones`: where the bone index word is.
void test_bones(const char * what, BoneFunction original, BoneFunction rewritten, const int * strides,
    int strideCount, int destShrink, int bones, int trial) {
    const UINT count = pick_count(1);
    const int stride = strides[pick(strideCount)];
    const size_t source = kGuard;
    size_t dest = align16(source + (size_t)stride * count + 16);
    const size_t size = dest + (size_t)stride * count + kGuard;
    if (pick(6) == 0) dest = source;       // skinned in place
    fill_world(size);
    for (UINT i = 0; i < count; i++) {
        uint8_t * vertex = g_input + source + (size_t)stride * i;
        const uint32_t word = next_bits();
        memcpy(vertex + bones, &word, 4);
        if (bones == 16) {
            const float weight = pick_weight();
            memcpy(vertex + 12, &weight, 4);
        }
    }
    compare(what, size, trial,
        [&](uint8_t * w) { original(floats(w, dest), floats(w, source), g_palette, count, stride); },
        [&](uint8_t * w) { rewritten(floats(w, dest), floats(w, source), g_palette, count, stride); });
}

// ---- interpolation ----

// The layout of the three arrays of an interpolation, with the aliasing cases.
struct Arrays {
    size_t from, to, dest, size;
};

Arrays pick_arrays(size_t bytes) {
    Arrays a;
    a.from = kGuard;
    a.to = align16(a.from + bytes + 32);
    a.dest = align16(a.to + bytes + 32);
    a.size = a.dest + bytes + 32 + kGuard;
    switch (pick(10)) {
    case 0: a.dest = a.from; break;
    case 1: a.dest = a.to; break;
    case 2: a.to = a.from; break;
    case 3: a.dest = a.from + 4; break;
    }
    return a;
}

void test_interpolate_positions(int trial) {
    const UINT count = pick_count(1);
    static const int strides[] = {12, 16, 20, 24, 32, 48};
    const int stride = strides[pick(6)];
    const Arrays a = pick_arrays((size_t)stride * count);
    fill_world(a.size);
    const float t = pick_weight();
    compare("InterpolatePositions", a.size, trial,
        [&](uint8_t * w) {
            InterpolatePositions(floats(w, a.dest), floats(w, a.from), floats(w, a.to), count, stride, t);
        },
        [&](uint8_t * w) {
            engine_under_test::InterpolatePositions(floats(w, a.dest), floats(w, a.from), floats(w, a.to), count,
                stride, t);
        });
}

void test_interpolate_vertices(int trial) {
    const UINT count = pick_count(1);
    static const int offsets[] = {12, 16, 20};
    static const int extras[] = {12, 16, 24, 36};
    const int offset = offsets[pick(3)];
    const int stride = offset + extras[pick(4)];
    const Arrays a = pick_arrays((size_t)stride * count);
    fill_world(a.size);
    // whole zero directions, which normalise to NaN
    for (UINT i = 0; i < count; i++) {
        if (pick(8) == 0) {
            memset(g_input + a.from + (size_t)stride * i + offset, 0, 12);
            memset(g_input + a.to + (size_t)stride * i + offset, 0, 12);
        }
    }
    const float t = pick_weight();
    compare("InterpolateVertices", a.size, trial,
        [&](uint8_t * w) {
            InterpolateVertices(floats(w, a.dest), floats(w, a.from), floats(w, a.to), count, stride, t, offset);
        },
        [&](uint8_t * w) {
            engine_under_test::InterpolateVertices(floats(w, a.dest), floats(w, a.from), floats(w, a.to), count,
                stride, t, offset);
        });
}

}  // namespace

int main() {
    for (int i = 0; i < 4096; i++) {
        g_sinCos[i * 2] = (float)sin(i * (6.283185307179586 / 4096.0));
        g_sinCos[i * 2 + 1] = (float)cos(i * (6.283185307179586 / 4096.0));
    }
    g_sinCosTable = g_sinCos;
    g_currentMatrixSlot = &g_matrixPointer;

    static const int skinVertexStrides[] = {32, 36, 40, 48, 64};
    static const int skinPositionStrides[] = {20, 24, 28, 32, 48};
    static const int boneVertexStrides[] = {28, 32, 36, 48};
    static const int bonePositionStrides[] = {16, 20, 24, 32};

    for (int trial = 0; trial < kTrials; trial++) {
        if (trial % 50 == 0) fill_palette();

        test_copy_rows(trial);

        test_segment("WriteOutlineSegment", WriteOutlineSegment, engine_under_test::WriteOutlineSegment, trial);
        test_segment("WriteOutlineSegmentSwapped", WriteOutlineSegmentSwapped,
            engine_under_test::WriteOutlineSegmentSwapped, trial);
        test_segment("WriteOutlineSegmentAdvance", WriteOutlineSegmentAdvance,
            engine_under_test::WriteOutlineSegmentAdvance, trial);
        test_segment("WriteOutlineSegmentAdvanceSwapped", WriteOutlineSegmentAdvanceSwapped,
            engine_under_test::WriteOutlineSegmentAdvanceSwapped, trial);

        test_run("WriteOutlineSegments", WriteOutlineSegments, engine_under_test::WriteOutlineSegments, false, trial);
        test_run("WriteOutlineSegmentsSwapped", WriteOutlineSegmentsSwapped,
            engine_under_test::WriteOutlineSegmentsSwapped, false, trial);
        test_run("WriteOutlineSegmentsAdvance", WriteOutlineSegmentsAdvance,
            engine_under_test::WriteOutlineSegmentsAdvance, false, trial);
        test_run("WriteOutlineSegmentsAdvanceSwapped", WriteOutlineSegmentsAdvanceSwapped,
            engine_under_test::WriteOutlineSegmentsAdvanceSwapped, false, trial);
        test_run("WriteOutlineEdges", WriteOutlineEdges, engine_under_test::WriteOutlineEdges, true, trial);
        test_run("WriteOutlineEdgesAdvance", WriteOutlineEdgesAdvance, engine_under_test::WriteOutlineEdgesAdvance,
            true, trial);

        test_build_quad(trial);

        test_bones("SkinVertices", SkinVertices, engine_under_test::SkinVertices, skinVertexStrides, 5, 8, 16, trial);
        test_bones("SkinPositions", SkinPositions, engine_under_test::SkinPositions, skinPositionStrides, 5, 8, 16,
            trial);
        test_bones("TransformVerticesByBone", TransformVerticesByBone, engine_under_test::TransformVerticesByBone,
            boneVertexStrides, 4, 4, 12, trial);
        test_bones("TransformPositionsByBone", TransformPositionsByBone, engine_under_test::TransformPositionsByBone,
            bonePositionStrides, 4, 4, 12, trial);

        test_interpolate_positions(trial);
        test_interpolate_vertices(trial);
    }
    return finish("MeshLists");
}
