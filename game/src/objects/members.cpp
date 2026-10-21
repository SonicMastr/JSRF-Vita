// The member host and its members (objects.h): 0x000C2480-0x000C3BE0, the classes with vtables 0x001CDD60 (the host)
// and 0x001CDC60, 0x001CDCB0, 0x001CDCF8 (the members).
#include <cstdint>
#include <cstring>

#include "game/global.h"
#include "game/guest.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "objects/objects.h"
#include "task/task.h"

namespace game::objects {
namespace {

// Slots of a member's vtable, as the host calls them.
constexpr uint32_t kSlotUpdate = 0x28;       // 0x000C2480 for the members with vtable 0x001CDC60
constexpr uint32_t kSlotLateUpdate = 0x2C;
constexpr uint32_t kSlotDraw = 0x30;
constexpr uint32_t kSlotDrawSecondPass = 0x38;   // 0x000C2560
constexpr uint32_t kSlotDrawThirdPass = 0x3C;

// Constants in the XBE's data.
constexpr GuestAddr kUpdateDepthLimit = 0x001CA43C;   // 400.0f: 0x000C39E0 and 0x000C3A20 compare the depth with it
constexpr GuestAddr kDrawDepthLimit = 0x001CCA24;     // 50.0f: 0x000C3A60's third pass
constexpr GuestAddr kFrameStep = 0x001C4550;          // 0.5f
constexpr GuestAddr kOne = 0x001C4578;                // 1.0f
constexpr uint32_t kFarDistanceBits = 0x447A0000;     // 1000.0f, the nearest distance of a member with no anchor
constexpr GuestAddr kNearDistance = 0x001CCEB0;       // 12.0f: 0x000C2AA0 takes a member this close as facing
constexpr GuestAddr kRangeScale = 0x001CDCA8;         // 30.0 (a double): the anchor's range is scaled by it
constexpr GuestAddr kFacingLimit = 0x001CD03C;        // 0.866f: the least dot product of a facing member

// A method of the object at `object` with no stack argument: `MOV ECX, object; MOV EAX, [ECX]; CALL [EAX + slot]`. It
// is a thiscall with nothing on the stack, which the registry calls as a fastcall of ECX (a row for such a method is a
// fastcall row), and EDX is not read.
void call_method(GuestAddr object, uint32_t slot) {
    guest::call_fastcall(guest::virtual_target(object, slot), object, 0);
}

AnchorTable& anchor_table() {
    return *xmem::host<AnchorTable>(global<GuestAddr>(kAnchorTablePointer));
}

}  // namespace

// 0x000C39E0: ESI = [ECX+0x44]; while ESI: FLD [ESI+0x48]; FCOMP [0x001CA43C]; TEST AH,5; JP skip. The call is made
// when exactly one of C0 and C2 is set, which is "depth below the limit, both ordered" (unordered sets both). Then
// MOV ESI,[ESI+0xC8], after the call.
void update_members(MemberHost* self) {
    const float limit = global<float>(kUpdateDepthLimit);
    for (HostedMember* member = self->first_member.get(); member != nullptr; member = member->next.get()) {
        if (member->depth < limit) call_method(xmem::guest(member), kSlotUpdate);
    }
}

// 0x000C3A20: FCOMP; TEST AH,0x41; JP skip: the call is made when exactly one of C3 and C0 is set, which is "depth at
// most the limit" (unordered sets both). Then MOV EAX,[ESI+0x30]; TEST AL,2; JNE skip; TEST AL,1; JE skip.
void late_update_members(MemberHost* self) {
    const float limit = global<float>(kUpdateDepthLimit);
    for (HostedMember* member = self->first_member.get(); member != nullptr; member = member->next.get()) {
        if (!(member->depth <= limit)) continue;
        const uint32_t flags = member->flags;
        if ((flags & kMemberFlagHidden) != 0) continue;
        if ((flags & kMemberFlagVisible) == 0) continue;
        call_method(xmem::guest(member), kSlotLateUpdate);
    }
}

// 0x000C3A60. The render library's device wrapper is [0x00251D6C]; its slot +0x128 takes (device, state, value).
void draw_members(MemberHost* self, int32_t pass) {
    constexpr uint32_t kSlotSetState = 0x128;
    // CMP [EBP+8],7; JNE; MOV [EDI+0x10],0x41A00000 (20.0f); RET 4.
    if (pass == 7) {
        self->value_0x10 = 0x41A00000u;
        return;
    }
    // 0x000C3A7A..0x000C3A9A: each member, between a matrix push and pop; the next is read after the pop.
    for (HostedMember* member = self->first_member.get(); member != nullptr; member = member->next.get()) {
        matrix::push();
        call_method(xmem::guest(member), kSlotDraw);
        matrix::pop();
    }

    // 0x000C3A9C..0x000C3AAE: MOV EAX,[0x251D6C]; MOV ECX,[EAX]; MOV ESI,[EDI+0x44] (before the call); PUSH 0; PUSH
    // 0x306; PUSH EAX; CALL [ECX+0x128].
    GuestAddr device = global<GuestAddr>(kRenderDeviceWrapper);
    const GuestAddr set_state = guest::virtual_target(device, kSlotSetState);
    HostedMember* member = self->first_member.get();
    guest::call_stdcall(set_state, {device, 0x306, 0});
    // 0x000C3AB4..0x000C3AE3: EBX = 2; TEST BYTE [ESI+0x30],BL; JNE; CMP [ESI+0x4C],EBX; JNE.
    for (; member != nullptr; member = member->next.get()) {
        if ((member->flags & kMemberFlagHidden) != 0 || member->pass_kind != 2) continue;
        matrix::push();
        call_method(xmem::guest(member), kSlotDrawSecondPass);
        matrix::pop();
    }

    // 0x000C3AE5..0x000C3AFD: the device again, states 0x302 = 0x303; then the first member is read again.
    device = global<GuestAddr>(kRenderDeviceWrapper);
    guest::call_stdcall(guest::virtual_target(device, kSlotSetState), {device, 0x302, 0x303});
    // 0x000C3B04..0x000C3B37: the same two tests, then FCOMP [0x001CCA24]; TEST AH,0x41; JP skip: depth at most 50.0.
    for (member = self->first_member.get(); member != nullptr; member = member->next.get()) {
        if ((member->flags & kMemberFlagHidden) != 0 || member->pass_kind != 2) continue;
        if (!(member->depth <= global<float>(kDrawDepthLimit))) continue;
        matrix::push();
        call_method(xmem::guest(member), kSlotDrawThirdPass);
        matrix::pop();
    }
}

// 0x000C3BE0. EBP is the task id, 0x2C up; ESI is the table. The count is stored after every id, whether the task was
// found or not, so a missing task leaves its slot as it was. The loop ends at four ids or id 0x4B (CMP EAX,4; JAE;
// INC EBP; CMP EBP,0x4B; JLE).
void gather_anchors(AnchorTable* self) {
    self->count = 0;
    for (int32_t id = kFirstAnchorTask;; ++id) {
        const GuestAddr found = task::find_in_game(id);   // MOV ECX,[0x22FCE0]; PUSH EBP; CALL 0x000128C0
        if (found != 0) {
            const AnchorSource* source = xmem::host<AnchorSource>(found);
            // Dwords are copied with integer moves, not as floats.
            std::memcpy(&self->position[self->count], &source->position, sizeof(Vector3));   // [EDI+0xCA4]
            self->range_bits[self->count] = source->range_bits;                               // [EDI+0xCD4]
            std::memcpy(self->angles[self->count], source->angles, sizeof(source->angles));   // [EDI+0xCBC]
            matrix::push_identity();
            // x, then z, then y: the order of 0x000C3C8E, 0x000C3C99, 0x000C3CA4.
            matrix::rotate_x(source->angles[0]);
            matrix::rotate_z(source->angles[2]);
            matrix::rotate_y(source->angles[1]);
            // The local at ESP+0x10 is (0, 0, 1, 0); its first three dwords are the direction rotated.
            const Vector3 forward = {0.0f, 0.0f, 1.0f};
            matrix::transform_vector(&self->direction[self->count].direction, &forward);
            matrix::pop();
        }
        self->count += 1;
        if (self->count >= kMaxAnchors) break;
        if (id + 1 > kLastAnchorTask) break;
    }
}

// 0x000C2480: ESI is the member. The nearest anchor is found by 0x0014C530 (distance) from the member's position
// (+4) to each anchor's. The table's pointer and count are read again for every anchor (MOV EAX,[0x257CEC]; MOV ECX,
// [EAX+4]). FCOM [ESI+0x44]; TEST AH,5; JP: stored when the distance is below the least so far (unordered skips).
void update_member(HostedMember* self) {
    std::memcpy(&self->nearest_anchor_distance, &kFarDistanceBits, 4);
    self->nearest_anchor = 0;
    const AnchorTable* table = &anchor_table();
    uint32_t count = table->count;
    if (count != 0) {
        uint32_t index = 0;
        do {
            const float distance = math::distance(&self->position, &table->position[index]);
            if (distance < self->nearest_anchor_distance) {
                self->nearest_anchor_distance = distance;
                self->nearest_anchor = index;
            }
            table = &anchor_table();
            count = table->count;
            ++index;
        } while (index < count);
    }

    // 0x000C24D3..0x000C24E8: EAX = [ESI+0x34], read once; states 5 and 6 keep +0x40; the call is CALL
    // [EAX*4 + 0x215E50], a thunk MOV EAX,[ECX]; JMP [EAX + state * 4] for states 0-8 (the table is nothing else).
    const uint32_t state = self->state;
    if (state != 6 && state != 5) self->copied_value_0x40 = self->value_0x20;
    const GuestAddr member = xmem::guest(self);
    const GuestAddr target =
        state <= 8 ? guest::virtual_target(member, state * 4) : global<GuestAddr>(kMemberStateTable + state * 4);
    guest::call_fastcall(target, member, 0);
    // MOV EAX,[ESI+0x30]; AND EAX,0xFFFFFFEF: read after the call.
    self->flags = self->flags & ~kMemberFlagCleared;
}

// 0x000C2AA0.
uint32_t member_faces_anchor(HostedMember* self) {
    const AnchorTable* table = &anchor_table();
    const uint32_t anchor = self->nearest_anchor;
    // FLD [EDX+ECX*4+0x38]; FST [ESP+4]; FCOMP 0.0; TEST AH,0x44; JNP return 0: equal to zero (unordered goes on).
    float range;
    std::memcpy(&range, &table->range_bits[anchor], 4);
    if (range == 0.0f) return 0;
    // FLD [ESI+0x44]; FCOMP 12.0; TEST AH,0x41; JNE return 1: at most 12.0, or unordered.
    if (!(self->nearest_anchor_distance > global<float>(kNearDistance))) return 1;
    // 0x0014C4C0 (the member's position minus the anchor's), then 0x0014C460 in place.
    Vector3 offset;
    math::subtract(&offset, &self->position, &table->position[anchor]);
    const float length = math::normalize_and_length(&offset, &offset);
    // FLD [ESP+4]; FMUL qword [0x1CDCA8]; FCOMP ST1; TEST AH,5; JNP return 0: range * 30.0 below the length.
    if (double(range) * global<double>(kRangeScale) < double(length)) return 0;
    // 0x0014C800 against the anchor's direction (table + 0x78 + anchor * 16); FCOMP 0.866; JP go on: below it returns 0.
    const double dot = math::dot(&offset, &table->direction[anchor].direction);
    if (dot < double(global<float>(kFacingLimit))) return 0;
    // 0x0014C3B0 in place, then MOV ECX,[ESP+0xC] (the vector's y, the stack local after the call) into +0x5C.
    math::cross(&offset, &offset, &table->direction[anchor].direction);
    std::memcpy(&self->facing_bits, &offset.y, 4);
    return 1;
}

// 0x000C2560. AL = byte [[ESI+0x78]+1]; 0x10..0x15 draws nothing.
void draw_member(HostedMember* self) {
    const uint8_t kind = *xmem::host<uint8_t>(self->appearance + 1);
    if (kind >= 0x10 && kind <= 0x15) return;
    matrix::translate_by(&self->position);
    matrix::rotate_y(int32_t(anchor_table().facing_angle));
    // PUSH 0; PUSH 0; then, by +0x60 below 0x28 (unsigned): [[table+0xC0]+0x9C]'s slot +0x14, else [[table+0xC0]+0xC0]'s.
    GuestAddr object;
    if (self->distance_class < 0x28) object = *xmem::host<GuestAddr>(anchor_table().scene_object + 0x9C);
    else object = *xmem::host<GuestAddr>(anchor_table().scene_object + 0xC0);
    guest::thiscall(guest::virtual_target(object, 0x14), object, {0, 0});
}

namespace {

// The frame count: the int16 at +2 of the record at +0x7C (MOVSX).
double frame_count(const HostedMember* member) {
    return double(*xmem::host<int16_t>(member->frames + 2));
}

// FLD [ECX+0x80]; FADD 0.5; FST [ECX+0x80] (a float, the sum kept as a double); FILD count; FXCH; FCOMP; TEST AH,1; JNE:
// the frame is set to 0 when the sum is not below the count (unordered skips).
void step_and_wrap(HostedMember* self) {
    const double sum = double(self->frame) + double(global<float>(kFrameStep));
    self->frame = float(sum);
    if (sum >= frame_count(self)) self->frame = 0.0f;
}

}  // namespace

// 0x000C30C0.
void advance_frame_wrapping(HostedMember* self) {
    step_and_wrap(self);
}

// 0x000C33C0: TEST BYTE [ECX+0x30],1; JNE go on; else MOV [ECX+0x34],0.
void advance_frame_when_flagged(HostedMember* self) {
    if ((self->flags & kMemberFlagVisible) == 0) {
        self->state = 0;
        return;
    }
    step_and_wrap(self);
}

// 0x000C3350. FILD count; FSUB 1.0; FCOMP [ECX+0x80]; TEST AH,0x41; JNE: when the last frame (count - 1) is not above the
// frame (or unordered) the member takes the frames record at [[0x257CEC]+0xC8]+8, restarts at frame 0 and goes to state 8.
void advance_frame_to_end(HostedMember* self) {
    if ((self->flags & kMemberFlagVisible) == 0) {
        self->state = 0;
        return;
    }
    if (frame_count(self) - double(global<float>(kOne)) > double(self->frame)) {
        self->frame = float(double(self->frame) + double(global<float>(kFrameStep)));
        return;
    }
    self->frames = *xmem::host<GuestAddr>(anchor_table().next_frames_holder + 8);
    self->frame = 0.0f;
    self->state = 8;
}

}  // namespace game::objects
