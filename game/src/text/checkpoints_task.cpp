// The checkpoints' task methods (game/src/text/text.h): the destructor and deleting destructor (vtable 0x001CA3E8's
// slot 0), the update (slot 1), the animation step (slot 2), and the cdecl function that kills the game's checkpoints.
// They need the task system (game/src/task/), the collision world (game/src/collision/) and the frame step
// (game/src/motion/).
#include <cstring>

#include "collision/collision.h"
#include "crt/malloc.h"
#include "game/global.h"
#include "motion/motion.h"
#include "task/task.h"
#include "text/text.h"

namespace game::text {
namespace {

// .rdata constants of the countdown (0x0003BC19-0x0003BC3F).
constexpr xmem::GuestAddr kCountdownStep = 0x001CA430;   // 1/30 (0x3D088889): the timer starts at 30
constexpr xmem::GuestAddr kFadeFactor = 0x001CA42C;      // 0.98f
constexpr xmem::GuestAddr kScaleFactor = 0x001CA428;     // 5.0f
constexpr uint32_t kFrameStep = 0x3F000000;              // 0.5f: PUSH 0x3F000000 (0x0003BCA3)

// The entry `index`, found as the original finds it: the entries' address read again (MOV EAX,[ESI+0x50]) plus
// index * 0x5C (EDI, stepped by ADD EDI,0x5C), in 32 bits.
xmem::GuestAddr entry_address(const Checkpoints* self, uint32_t index) {
    return self->entries + index * uint32_t(sizeof(Checkpoint));
}
Checkpoint& entry_at(const Checkpoints* self, uint32_t index) {
    return *xmem::host<Checkpoint>(entry_address(self, index));
}

// A taken entry's countdown (0x0003BBF6-0x0003BC52), with its timer already decremented. The timer is read back with
// FILD (signed), and a negative dword gets 2^32 (the float at 0x001C4558) added: the timer as unsigned, exactly. Then,
// on the x87 at 53 bits (spec M9-D6): a = 1 - timer / 30 (FMUL by the float 1/30; FSUBR 1.0), a2 = a * a; the fades
// are 1 - 0.98 * a2 (FST to +0x30, later FSTP of the same value to +0x2C) and the scale a2 * 5 + 1 (+0x28).
void count_down(Checkpoint& entry) {
    const double a = double(global<float>(kOne)) - double(entry.timer) * double(global<float>(kCountdownStep));
    const double a2 = a * a;
    const float fade = float(double(global<float>(kOne)) - double(global<float>(kFadeFactor)) * a2);
    entry.fade[1] = fade;
    entry.scale = float(a2 * double(global<float>(kScaleFactor)) + double(global<float>(kOne)));
    entry.fade[0] = fade;
}

}  // namespace

// 0x0003BB10. The MSVC exception frame is not decompiled (spec M12-D7): nothing in it throws. The loop runs while the
// index is below the count, read again after each entry (MOV EAX,[ESI+0x48]; CMP EBX,EAX; JC), and frees a non-zero
// handle through the world (MOV ECX,0x0022FCE8; CALL 0x00019760); then the entries go to the free thunk 0x0004A900.
xmem::GuestAddr destroy_checkpoints(Checkpoints* self) {
    self->task.vtable = kCheckpointsVtable;
    if (self->entries != 0) {
        for (uint32_t i = 0; i < self->count; ++i) {
            const xmem::GuestAddr handle = entry_at(self, i).handle;
            if (handle != 0) collision::free_block(handle);
        }
        crt::free(self->entries);
    }
    return task::destroy(&self->task);
}

// 0x0003C040: CALL 0x0003BB10, then TEST byte ptr [ESP+8],1 and the free thunk 0x0004A900. MOV EAX,ESI.
Checkpoints* delete_checkpoints(Checkpoints* self, uint32_t flags) {
    destroy_checkpoints(self);
    if ((flags & 1) != 0) crt::free(xmem::guest(self));
    return self;
}

// 0x0003BBA0. At the cursor (CMP EBX,[ESI+0x44]) the state is switched on: waiting becomes current (INC EDX; MOV
// [ECX],EDX) and falls through to current, which puts the entry's collision entry (+0x38) on the world's list
// (MOV ECX,0x0022FCE8; CALL 0x000162A0); any other state does nothing. Elsewhere only a taken entry changes: its timer
// counts down while it is above 0 (TEST ECX,ECX; JBE), and at 0 it is gone. The count is read again after each entry
// and returned (EAX).
uint32_t update_checkpoints(Checkpoints* self) {
    for (uint32_t i = 0; i < self->count; ++i) {
        Checkpoint& entry = entry_at(self, i);
        if (i == self->cursor) {
            if (entry.state == kCheckpointWaiting) entry.state = kCheckpointCurrent;
            else if (entry.state != kCheckpointCurrent) continue;
            collision::add_entry(&global<collision::World>(collision::kWorld),
                                 xmem::host<collision::Entry>(entry_address(self, i) + kCheckpointCollisionEntry));
        } else if (entry.state == kCheckpointTaken) {
            if (entry.timer == 0) {
                entry.state = kCheckpointGone;
                continue;
            }
            entry.timer -= 1;
            count_down(entry);
        }
    }
    return self->count;
}

// 0x0003BC80: for each entry, +0x20 = 0, then advance_frame(animation, &frame, 0.5, loop) (cdecl 0x0005E030; its EAX
// is not used). The count is read again after each entry and returned.
uint32_t animate_checkpoints(Checkpoints* self) {
    float step;
    std::memcpy(&step, &kFrameStep, 4);
    for (uint32_t i = 0; i < self->count; ++i) {
        entry_at(self, i).dword_0x20 = 0;
        motion::advance_frame(xmem::host<motion::AnimationHeader>(self->animation), &entry_at(self, i).frame, step, 0);
    }
    return self->count;
}

// 0x0003BE60: PUSH 0x19B5; CALL 0x000128C0, then kill (0x00011BE0) and kill_list (0x00011C20) of the task's first child
// (read after the kill).
void kill_checkpoints_in_game() {
    const xmem::GuestAddr address = task::find_in_game(kCheckpointsTask);
    if (address == 0) return;
    task::Task* checkpoints = xmem::host<task::Task>(address);
    task::kill(checkpoints);
    task::kill_list(checkpoints->first_child.get());
}

}  // namespace game::text
