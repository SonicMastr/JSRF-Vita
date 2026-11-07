#pragma once
// Spec M19-D17: early visibility. Under --draw-thread overlap the update methods of the reverse classes (reverse_classes.h) read five
// words that the first walk of their pass stores (the visibility call: VisibilityCall), so they waited (M19-D10) until the draw had begun
// the next pass, about 11 ms into a heavy job for G (pass 0x10) and 25 ms for H, W and the 0x290 class (pass 0x100). Here the draw thread
// makes those calls at the start of each viewport pass (0x00012C80), before the pass's draws, and the gate opens there.
//
// The viewport pass walks the table at 0x001EB880 one row a pass, each with the same run list (the game object's +0x7FA4, through
// 0x000125E0 or a direct call of 0x000110A0 at 0x000130B3), the flags every drawn task has (the pass's first argument, [esp+4]), the view's
// mask (the view at the game object's +0x87EC, its +0xC) and, when its second argument ([esp+8]) is set, a second walk under push and
// translate_by(view + 0x18) that skips the tasks with flag 0x00200000. The pre-walk follows the same run list with the same tests and
// matrix steps and, for each task of a visibility class drawn in that class's pass, pushes the matrix, makes the draw's visibility call and
// pops: what the pass's first walk will do for that task, in the same order, from the same state. Only when the game object's four walk
// modes (+0x40..+0x4C) are 0 (0x000110A0 is the walk; the others are translations of other walks) and the run list is not empty.
//
// The call reads the object (a copy: object_snapshot.h), the region bits at 0x0020C6C8, the matrix stack and the frustum globals
// (0x0022E6AC, 0x0022E6B0, 0x00264E78..0x00264E94), which the view's camera sets before the viewport pass. When the pass's own call
// comes, the wrapper of the draw's slot makes that call on a scratch copy of the object with the five words (and the matrix it stores,
// VisibilityCall::matrix) as they were before the pre-walk's call, and compares what it stores with what the pre-walk stored: the check
// that nothing in between changed the state. A difference is counted (and the object's copy takes the pass's values); the pass's call
// itself is not made again on the object.
#include <game/recomp/cpu.h>

#include "reverse_classes.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// 0x000B9B50 on the viewed object at a guest address.
uint32_t game_classify_view_depth(uint32_t viewed, float* depth);

// The game object's fields the viewport pass reads (0x00012C80; the facts above).
struct EarlyVisibilityLayout {
    uint32_t run_list = 0x7FA4;                          // the walks' run list (0x0001304D, 0x00012609)
    uint32_t walk_modes[4] = {0x40, 0x44, 0x48, 0x4C};   // any non-zero: 0x00011500, 0x000112D0, 0x00011730 or 0x00011960 walks instead
    uint32_t view = 0x87EC;                              // the view being drawn
    uint32_t view_mask = 0xC;                            // its mask, the walks' fifth argument
    uint32_t mirror = 0x18;                              // the second walk's translation
    // The E class's record computation (reverse_classes.h, VisibilityCall::records): the region bits 0x0006AC10 tests (thiscall on
    // 0x0020C6C0, the bit array at its +8, which the camera's draw sets through 0x0006A970) and 0x000B9B50 on a viewed object's guest
    // address (game::objects::classify_view_depth, which asks the device's +0x9C). The tests name their own.
    uint32_t region_bits = 0x0020C6C8;
    uint32_t (*classify_view_depth)(uint32_t viewed, float* depth) = &game_classify_view_depth;
};
constexpr uint32_t kMirrorSkip = 0x00200000;   // the second walk's skip flags (0x000130F6)

// Wraps the draw slot of every class with a VisibilityCall (keeping what it held: the object snapshot's wrapper, installed first).
// False, with `error`, when a draw has no slot or no guest scratch can be had.
// `audit` (JSRF_EARLY_VISIBILITY_AUDIT, the PC's check of the E records' native computation): the pre-walk runs and the checks are made, but
// the overlap does not open the gates early (early_visibility_audit), and a records class's pass call stores from the pre-walk's starting
// words, so the draw's own stores answer the native computation.
bool install_early_visibility(const ReverseClass* classes, size_t count, std::string& error,
                              const EarlyVisibilityLayout& layout = EarlyVisibilityLayout{}, bool audit = false);
// On the draw thread at the viewport pass's entry (`at_entry`, the thread's own registers, as 0x00012C80 receives them: ECX the game
// object, [esp+4] and [esp+8] its arguments): the pre-walk, which leaves the registers as it found them. Returns the classes (bit i:
// classes[i]) whose visibility call it made for at least one object, every one of them a copy.
uint32_t early_visibility_prewalk(game::recomp::Cpu& at_entry);
// On the draw thread at a job's end: the pre-walk's calls that the pass never made are counted, and the records forgotten.
void early_visibility_job_end();

struct EarlyVisibilityCounts {
    uint64_t prewalks = 0;       // viewport passes pre-walked
    uint64_t calls = 0;          // visibility calls the pre-walks made
    uint64_t checked = 0;        // the pass's own calls checked against them
    uint64_t differed = 0;       // of those, the ones whose stores differed (the state changed between the two)
    uint64_t out_of_order = 0;   // pass calls on another object than the next one the pre-walk called (made as they came)
    uint64_t unmatched = 0;      // pass calls of a class the pre-walk had called, with no call of its left (made as they came)
    uint64_t not_reached = 0;    // pre-walk calls the pass never made
    uint64_t unwalked[kReverseClassCount] = {};   // the class's visibility-argument calls in a job no pre-walk called it in (by class)
    uint64_t skipped = 0;        // viewport passes not pre-walked (a walk mode set, or the run list empty)
    uint64_t uncopied = 0;       // pre-walk calls on an object (or records) not copied: its class's gate stays shut for the view
    // A job's later viewport pass that calls a class the gate already opened on: its calls whose stores differ from the object's last
    // ones in the job, or that call an object no earlier pass did (the update read the earlier words).
    uint64_t later_views = 0;
    uint64_t arguments[kReverseClassCount] = {};   // bit n: the draw was called with argument n (31: one above 30)
};
EarlyVisibilityCounts early_visibility_counts();
bool early_visibility_installed();
bool early_visibility_audit();
// Forgets everything (tests, after clear_overrides).
void clear_early_visibility();

}  // namespace native
