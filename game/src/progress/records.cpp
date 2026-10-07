// The progress object's record tables (0x0003A690, 0x0003B7E0) and the default records (0x00077400).
//
// records[stage][kind][rank] (+0x2A9C) holds five entries per stage number and kind. Kinds 0, 2 and 3 rank lower
// values first (times in 1/60 s: a reset fills 198,000 + 3,600 * rank, 55:00 to 59:00), kind 1 higher values first
// (scores: 5 - rank). Both methods address an entry as (kind + stage * 4) * 5 + rank in 32 bits, from a stage number
// and a kind that only 0x0003B7E0 checks.
#include "game/global.h"
#include "progress/detail.h"
#include "progress/progress.h"

namespace game::progress {
namespace {

using detail::at;

constexpr uint32_t kRecords = 0x2A9C;
constexpr uint32_t kNewRecord = 0x6A58;

// (kind + stage * 4) * 5: LEA EAX,[kind+EDX*4]; then LEA EDX,[rank+EAX*4]; ADD EDX,EAX adds the rank.
uint32_t table_index(uint32_t stage_id, uint32_t kind) {
    return (kind + stage_number(stage_id) * 4) * kRecordRanks;
}

RecordEntry& entry(Progress* self, uint32_t index) {
    return at<RecordEntry>(self, kRecords + index * sizeof(RecordEntry));
}

// The rank a new value takes in the table at `first`: the first entry the value beats (kinds 0, 2, 3: an entry above
// it, CMP [EDX+ESI*8],ECX; JA; kind 1: an entry below it, JB), compared unsigned; kRecordRanks if it beats none. A tie
// does not beat the older entry.
uint32_t rank_of(Progress* self, uint32_t first, uint32_t kind, uint32_t value) {
    for (uint32_t rank = 0; rank < kRecordRanks; ++rank) {
        const uint32_t old = entry(self, first + rank).value;
        if (kind == 1 ? old < value : old > value) return rank;
    }
    return kRecordRanks;
}

// One default submission of 0x00077400: the details (a, b, c) are a = 0, 1, 2, 3, 6 for k = 0-4 (the dwords it stores
// at [ESP+0x14] to [ESP+0x24]) and 4 - k in b for kind 1, in c for the others; the value is the table's dword for
// k = 0-3 and the kind's default for k = 4. The original also fills four more dwords of its local record (2002, the
// group + 2, k + 1 and 0), which 0x0003B7E0 does not read.
struct DefaultGroup {
    uint32_t kind;
    uint32_t count;            // groups (CMP EAX,0xD / 6 / 7)
    xmem::GuestAddr indices;   // a dword per group: the index of its stage id in 0x0021C098
    xmem::GuestAddr values;    // group i's value for k is the dword at values + 4 * i - stride * k
    uint32_t stride;           // SUB EBX,0x34 / 0x18 / 0x1C per k
    uint32_t last_value;       // the value for k = 4 (MOV [ESP+0x28],imm)
};
constexpr DefaultGroup kDefaultGroups[] = {
    {0, 13, 0x0021C0F8, 0x0021C6D4, 0x34, 0x2BF20},   // 180,000: 50:00
    {1, 13, 0x0021C12C, 0x0021C840, 0x34, 0x64},      // 100
    {2, 6, 0x0021C160, 0x0021C8F0, 0x18, 0xD2F0},     // 54,000: 15:00
    {3, 7, 0x0021C194, 0x0021C98C, 0x1C, 0x1A5E0},    // 108,000: 30:00
};
constexpr xmem::GuestAddr kDefaultStageIds = 0x0021C098;
constexpr uint32_t kDefaultFirstDetail[kRecordRanks] = {0, 1, 2, 3, 6};

}  // namespace

// REP STOSD zeroes the ten dwords of *out first. Kinds 0-3 copy the value (the jump table 0x0003A734 has two cases,
// which do the same); every kind then copies the three detail bytes (MOVZX) and returns the entry's mark.
uint32_t get_record(Progress* self, uint32_t stage_id, uint32_t kind, uint32_t rank, RecordView* out) {
    const uint32_t index = table_index(stage_id, kind) + rank;
    *out = RecordView{};
    const RecordEntry& e = entry(self, index);
    if (kind <= 3) out->value = e.value;
    out->detail[0] = e.detail[0];
    out->detail[1] = e.detail[1];
    out->detail[2] = e.detail[2];
    return at<uint32_t>(self, kNewRecord + index * 4);
}

// REP STOSD of 0x140 zero dwords clears every mark before the kind is checked (CMP ECX,3; JA). An inserted record
// moves the entries from its rank down by one (the last is dropped), is stored as two zero dwords, its value and the
// low bytes of its three details, and is marked.
void submit_record(Progress* self, uint32_t stage_id, uint32_t kind, const RecordSubmission* record) {
    for (auto& stage : self->new_record)
        for (auto& marks : stage)
            for (uint32_t& mark : marks) mark = 0;
    if (kind > 3) return;
    const uint32_t first = table_index(stage_id, kind);
    const uint32_t rank = rank_of(self, first, kind, record->value);
    if (rank == kRecordRanks) return;
    for (uint32_t r = kRecordRanks - 1; r > rank; --r) entry(self, first + r) = entry(self, first + r - 1);
    RecordEntry& e = entry(self, first + rank);
    e = RecordEntry{};
    e.value = record->value;
    e.detail[0] = uint8_t(record->detail[0]);
    e.detail[1] = uint8_t(record->detail[1]);
    e.detail[2] = uint8_t(record->detail[2]);
    at<uint32_t>(self, kNewRecord + (first + rank) * 4) = 1;
}

// Four groups of default records, each a stage (through two tables) and five submissions to the object at
// 0x001EFFB0 (MOV ECX,0x1EFFB0 before each CALL 0x0003B7E0): 0x0003AED0 calls it after it fills the tables with
// placeholders, so these defaults take their ranks among them.
void insert_default_records() {
    Progress* progress = &global<Progress>(kProgress);
    for (const DefaultGroup& g : kDefaultGroups) {
        for (uint32_t i = 0; i < g.count; ++i) {
            const uint32_t stage_id = global<uint32_t>(kDefaultStageIds + global<uint32_t>(g.indices + i * 4) * 4);
            for (uint32_t k = 0; k < kRecordRanks; ++k) {
                RecordSubmission record{};
                record.value = k < 4 ? global<uint32_t>(g.values + i * 4 - g.stride * k) : g.last_value;
                record.detail[0] = kDefaultFirstDetail[k];
                record.detail[1] = g.kind == 1 ? 4 - k : 0;
                record.detail[2] = g.kind == 1 ? 0 : 4 - k;
                submit_record(progress, stage_id, g.kind, &record);
            }
        }
    }
}

}  // namespace game::progress
