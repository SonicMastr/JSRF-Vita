// The game thread's side of an object played again (repeat.h): what is kept, when it can be repeated, and the one
// record that repeats it.
#include "repeat.h"

#include <string.h>

#include "kept_records.h"
#include "recording.h"
#include "replay.h"
#include "sizes.h"

namespace jet2::calls {
namespace {

static_assert(JET2_REPEAT_MATRICES <= 32, "a bit of the pattern for every matrix");

// What the world matrix dedup does for an object's matrices, given the matrix kept before its first: the bits of the
// matrices that are recorded, and their count. `matrices` receives them.
struct Pattern {
    uint32_t bits = 0, count = 0;
};

Pattern pattern_of(const float* world, uint32_t count, const void* before, bool known, uint8_t (*matrices)[kMatrixBytes]) {
    Pattern pattern;
    for (uint32_t i = 0; i < count; i++) {
        const float* matrix = world + 16 * i;
        if (!(known && same_matrix_words(matrix, before))) {
            memcpy(matrices[pattern.count], matrix, kMatrixBytes);
            pattern.bits |= 1u << i;
            pattern.count++;
        }
        before = matrix;
        known = true;
    }
    return pattern;
}

// The object kept, and the keep in progress. Game thread only.
struct KeptObject {
    bool valid = false;
    uint32_t meshes = 0;
    Pattern pattern;
    uint32_t generation = 0;   // buffers_generation() at the keep: a wait or a buffer change bumps it
    uint32_t too_large = 0;
    uint64_t records = 0;      // the records written when it was kept or last repeated: nothing came between
};

struct Keeping {
    uint32_t generation, too_large;
    uint64_t bytes;
    std::array<uint32_t, kRecordTypeCount> types;
    alignas(16) uint8_t before[kMatrixBytes];   // the kept world matrix at the keep's start
    bool known;
    uint32_t noted = 0;
    uint8_t world[JET2_REPEAT_MATRICES][kMatrixBytes];   // the world matrices recorded
};

KeptObject s_kept;
Keeping s_keeping;

// The kinds of record a kept object may consist of: nothing that reads memory the game writes, no constants and no
// state the replay cannot make twice.
bool can_be_played_again(uint32_t type) {
    switch (static_cast<RecordType>(type)) {
    case RecordType::kStateRuns:
    case RecordType::kDrawMesh:
    case RecordType::kDrawVertices:
    case RecordType::kDrawIndexedVertices:
    case RecordType::kSetTransform:
    case RecordType::kSetTexture:
    case RecordType::kSetStreamSource:
    case RecordType::kSetIndices:
    case RecordType::kSetVertexShader:
    case RecordType::kSetMaterial:
    case RecordType::kKeepEnd:
        return true;
    default:
        return false;
    }
}

bool ready() { return is_game_thread() && records_for_device_thread(); }

// The kept object against `count` new matrices: what jet2_calls_repeat() would answer, with the record's matrices.
int status_of(const float* world, uint32_t count, Pattern& pattern, uint8_t (*matrices)[kMatrixBytes]) {
    if (!ready() || !s_kept.valid) return JET2_REPEAT_CALLS;
    if (s_kept.generation != buffers_generation() || s_kept.too_large != too_large_records() ||
        s_kept.records != detail::engine.counters.records)
        return JET2_REPEAT_CALLS;
    if (count != s_kept.meshes) return JET2_REPEAT_PATTERN;
    pattern = pattern_of(world, count, kept_transform(kWorldState), recorded_state.transform_known(kWorldState),
                         matrices);
    if (pattern.bits != s_kept.pattern.bits) return JET2_REPEAT_PATTERN;
    if (record_size(sizeof(Repeat), uint64_t(pattern.count) * kMatrixBytes) > detail::engine.ring->max_record_bytes())
        return JET2_REPEAT_CALLS;
    return JET2_REPEAT_OK;
}

}  // namespace

void reset_repeat() {
    s_kept = KeptObject{};
    detail::keeping = false;
}

void note_kept_matrix(const void* matrix) {
    if (s_keeping.noted < JET2_REPEAT_MATRICES) memcpy(s_keeping.world[s_keeping.noted], matrix, kMatrixBytes);
    s_keeping.noted++;
}

}  // namespace jet2::calls

using namespace jet2::calls;

extern "C" {

int jet2_calls_repeat_ready(void) { return ready(); }

void jet2_calls_keep_begin(int compare) {
    if (!ready()) return;
    if (!compare) s_kept.valid = false;
    if (!recorded(KeepBegin{{}, static_cast<uint32_t>(compare)})) return;
    s_keeping.generation = buffers_generation();
    s_keeping.too_large = too_large_records();
    s_keeping.bytes = detail::engine.counters.record_bytes;
    s_keeping.types = detail::engine.counters.records_by_type;
    s_keeping.known = recorded_state.transform_known(kWorldState);
    memcpy(s_keeping.before, kept_transform(kWorldState), kMatrixBytes);
    s_keeping.noted = 0;
    detail::keeping = true;
}

int jet2_calls_keep_end(const float* world, uint32_t count, int compare) {
    if (!detail::keeping || !ready()) return JET2_REPEAT_CALLS;
    detail::keeping = false;
    const Counters& counters = detail::engine.counters;
    const uint64_t bytes = counters.record_bytes - s_keeping.bytes;
    if (!recorded(KeepEnd{{}})) return JET2_REPEAT_CALLS;
    if (s_keeping.generation != buffers_generation() || s_keeping.too_large != too_large_records())
        return JET2_REPEAT_CALLS;
    if (bytes > KeptRecords::kBytes) return JET2_REPEAT_CALLS;
    for (uint32_t type = 0; type < kRecordTypeCount; type++) {
        if (counters.records_by_type[type] != s_keeping.types[type] && !can_be_played_again(type))
            return JET2_REPEAT_RECORDS;
    }
    if (count == 0 || count > JET2_REPEAT_MATRICES) return JET2_REPEAT_RECORDS;
    uint8_t expected[JET2_REPEAT_MATRICES][kMatrixBytes];
    const Pattern pattern = pattern_of(world, count, s_keeping.before, s_keeping.known, expected);
    if (pattern.count != s_keeping.noted || memcmp(expected, s_keeping.world, size_t(pattern.count) * kMatrixBytes) != 0)
        return JET2_REPEAT_RECORDS;
    if (compare) {
        s_kept.records = counters.records;   // the compared object took the repeat's place
        return JET2_REPEAT_OK;
    }
    s_kept.valid = true;
    s_kept.meshes = count;
    s_kept.pattern = pattern;
    s_kept.generation = s_keeping.generation;
    s_kept.too_large = s_keeping.too_large;
    s_kept.records = counters.records;
    return JET2_REPEAT_OK;
}

int jet2_calls_repeat_would(const float* world, uint32_t count) {
    Pattern pattern;
    uint8_t matrices[JET2_REPEAT_MATRICES][kMatrixBytes];
    return status_of(world, count, pattern, matrices);
}

int jet2_calls_repeat(const float* world, uint32_t count) {
    Pattern pattern;
    uint8_t matrices[JET2_REPEAT_MATRICES][kMatrixBytes];
    const int status = status_of(world, count, pattern, matrices);
    if (status != JET2_REPEAT_OK) return status;
    // what the object's first draw would send before its records
    send_context_and_ticks();
    if (!recorded(Repeat{{}, pattern.count}, matrices, uint64_t(pattern.count) * kMatrixBytes))
        return JET2_REPEAT_CALLS;
    keep_transform(kWorldState, world + 16 * size_t(count - 1));
    s_kept.records = detail::engine.counters.records;
    return JET2_REPEAT_OK;
}

uint32_t jet2_calls_repeat_differing(void) { return differing_objects(); }

}  // extern "C"
