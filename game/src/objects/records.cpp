// The task-table loops (objects.h): 0x000B1290, 0x000B12D0 and 0x000B5E70. Each walks a task's array of records and
// calls the handler its type names; the handlers are guest functions (the tables at 0x00215D48.. are shared by several
// classes), so the calls go through the guest-call registry (spec M20-D2).
#include "game/global.h"
#include "game/guest.h"
#include "objects/objects.h"

namespace game::objects {
namespace {

// The handler of `type` in the table at `table`: [type * 4 + table], wrapping in 32 bits as the original's address
// arithmetic does.
GuestAddr handler(GuestAddr table, uint32_t type) {
    return global<GuestAddr>(table + type * 4);
}

}  // namespace

// 0x000B1290: ESI = this, EDI = the index, EBX = the record's byte offset. The array's address and count are read again
// at every step (MOV EAX,[ESI+0x44]; MOV EAX,[ESI+0x48]); the handler is CALL [EDX*4 + 0x215D48] with PUSH EDI, ECX = this.
void update_records(RecordTask* self) {
    const GuestAddr task = xmem::guest(self);
    uint32_t count = self->count;
    if (count == 0) return;
    uint32_t index = 0;
    uint32_t offset = 0;
    do {
        const GuestAddr record = self->records + offset;
        if (global<uint32_t>(record) != 0) {
            guest::thiscall(handler(kUpdateHandlers, global<uint32_t>(record + 4)), task, {index});
        }
        count = self->count;
        ++index;
        offset += kRecordSize;
    } while (index < count);
}

// 0x000B12D0: as above (EBX is the index, EDI the offset), and after the handler returns the record's +0x74, +0x78 and
// +0x7C are cleared, each through a fresh read of the array's address.
void late_update_records(RecordTask* self) {
    const GuestAddr task = xmem::guest(self);
    uint32_t count = self->count;
    if (count == 0) return;
    uint32_t index = 0;
    uint32_t offset = 0;
    do {
        const GuestAddr record = self->records + offset;
        if (global<uint32_t>(record) != 0) {
            guest::thiscall(handler(kLateUpdateHandlers, global<uint32_t>(record + 4)), task, {index});
            global<uint32_t>(self->records + offset + 0x74) = 0;
            global<uint32_t>(self->records + offset + 0x78) = 0;
            global<uint32_t>(self->records + offset + 0x7C) = 0;
        }
        count = self->count;
        ++index;
        offset += kRecordSize;
    } while (index < count);
}

// 0x000B5E70: the type is at +0x10 and the records are 0x248 bytes.
void update_wide_records(RecordTask* self) {
    const GuestAddr task = xmem::guest(self);
    uint32_t count = self->count;
    if (count == 0) return;
    uint32_t index = 0;
    uint32_t offset = 0;
    do {
        const GuestAddr record = self->records + offset;
        if (global<uint32_t>(record) != 0) {
            guest::thiscall(handler(kWideUpdateHandlers, global<uint32_t>(record + 0x10)), task, {index});
        }
        count = self->count;
        ++index;
        offset += kWideRecordSize;
    } while (index < count);
}

}  // namespace game::objects
