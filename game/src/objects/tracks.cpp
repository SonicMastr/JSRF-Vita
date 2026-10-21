// Animation tracks and peer slots (objects.h): 0x000B45A0 and 0x000B3F40.
#include <cstdint>
#include <cstring>

#include "common/key_search.h"
#include "game/global.h"
#include "game/guest.h"
#include "objects/float_copy.h"
#include "objects/objects.h"
#include "task/task.h"

namespace game::objects {
namespace {

constexpr GuestAddr kOne = 0x001C4578;              // 1.0f
constexpr GuestAddr kPeerReachScale = 0x001CD8C0;   // 3.5 (a double): the subject's reach is multiplied by it

// The dword array element [owner + base + index * 4], with the original's 32-bit wrapping address arithmetic.
GuestAddr element(GuestAddr owner, uint32_t base, int32_t index) {
    return global<GuestAddr>(owner + uint32_t(index) * 4 + base);
}

// FILD dword; TEST EAX,EAX; JGE; FADD 4294967296.0: the dword as an unsigned number.
double unsigned_value(uint32_t value) {
    return double(value);
}

}  // namespace

// 0x000B45A0, thiscall (RET 0xC): EDI = the index, ESI = this, [EBP+0xC] = the time (a float, rewritten when clamped),
// [EBP+0x10] = the output.
void interpolate_track(TrackOwner* self, int32_t index, float time, Vector3* out) {
    const GuestAddr owner = xmem::guest(self);
    // 0x000B45B1..0x000B45C0: the track header, its length, and the key table (EBX), read before anything is called.
    const KeyTrack* track = xmem::host<KeyTrack>(element(owner, kTracksOffset, index));
    const uint32_t length = track->length;
    const GuestAddr keys = element(owner, kKeyTablesOffset, index);

    // FILD [ECX+4] (+2^32 when negative); FSUB 1.0; FLD time; FCOMP ST(1); TEST AH,0x41; JNE keep: the time becomes the
    // last frame, as a float, when it is above it (an unordered time stays).
    const double last = unsigned_value(length) - double(global<float>(kOne));
    if (double(time) > last) time = float(last);

    // 0x000B45E8..0x000B45F5: PUSH [ECX]-1; PUSH 0; PUSH time; PUSH keys; CALL 0x000B3E10 (find_key_interval).
    const uint32_t interval = find_key_interval(xmem::host<uint8_t>(keys), time, 0, track->key_count - 1);

    // 0x000B45FA..0x000B462D: the interval's frame and the next one's (16-byte entries, first dword), FSUBR time, and the
    // difference of the two as an unsigned number; the quotient is rounded to a float where it is stored.
    const uint32_t entry = interval << 4;
    const uint32_t frame = global<uint32_t>(keys + entry);
    const uint32_t next_frame = global<uint32_t>(keys + entry + 0x10);
    const double quotient = (double(time) - unsigned_value(frame)) / unsigned_value(next_frame - frame);
    float fraction = float(quotient);   // FST dword [ESP+0xC]
    // FCOMP 1.0 on the unrounded quotient; JNE keep: above 1 stores 1.0. Otherwise FLD the stored float; FCOMP 0.0;
    // TEST AH,5; JP keep: below 0 stores 0.
    if (quotient > double(global<float>(kOne))) fraction = 1.0f;
    else if (fraction < 0.0f) fraction = 0.0f;

    // 0x000B4661..0x000B466C: the scene object (read again for the second call), stdcall(object, interval).
    GuestAddr object = element(owner, kTrackObjectsOffset, index);
    guest::call_stdcall(guest::virtual_target(object, 0x14), {object, interval});
    // 0x000B466F..0x000B4683: stdcall(object, &vector, fraction); the vector is a local of the original's.
    uint32_t fraction_bits;
    std::memcpy(&fraction_bits, &fraction, 4);
    object = element(owner, kTrackObjectsOffset, index);
    uint32_t vector[3] = {0, 0, 0};
    guest::call_stdcall(guest::virtual_target(object, 0x1C), {object, 0, fraction_bits},
                        {guest::Scratch{1, vector, sizeof(vector)}});

    // 0x000B4686..0x000B469C: the first component goes through the x87 (FLD; FSTP), the others through MOV.
    const uint32_t x = after_x87_copy(vector[0]);
    std::memcpy(&out->x, &x, 4);
    std::memcpy(&out->y, &vector[1], 4);
    std::memcpy(&out->z, &vector[2], 4);
}

// 0x000B3F40. ESI starts as the subject's address (the value at [ESP+0x14] when no slot matches).
uint32_t peer_outranks(PeerSet* self, PeerTask* subject) {
    uint32_t own_slot = xmem::guest(subject);
    for (uint32_t slot = 0; slot < 10; ++slot) {
        const uint32_t id = self->peer_ids[slot];
        if (id == 0) continue;
        const GuestAddr found = task::find_in_game(int32_t(id));
        if (found == 0) continue;
        if (xmem::host<task::Task>(found)->id == subject->task.id) {
            own_slot = slot;
            break;
        }
    }

    for (uint32_t slot = 0; slot < 10; ++slot) {
        const uint32_t id = self->peer_ids[slot];
        if (id == 0) continue;
        const GuestAddr found = task::find_in_game(int32_t(id));
        if (found == 0) continue;
        const PeerTask* peer = xmem::host<PeerTask>(found);
        if (peer->task.id == subject->task.id) continue;
        // FLD [peer+0x1BC]; FSUB [subject+0x1BC]: the difference at the x87's 53 bits.
        const double ahead = double(peer->progress) - double(subject->progress);
        if (ahead > 0.0) {
            // FLD [subject+0x1C4]; FMUL 3.5; FCOMPP: returns 1 when the reach is not below the difference (an unordered
            // reach goes on).
            const double reach = double(subject->reach) * global<double>(kPeerReachScale);
            if (reach >= ahead) return 1;
        } else if (ahead == 0.0 && own_slot > slot) {
            // FCOMP 0.0; TEST AH,0x44; JP skip: only an equal difference goes on; CMP ESI,EDI; JA.
            return 1;
        }
    }
    return 0;
}

}  // namespace game::objects
