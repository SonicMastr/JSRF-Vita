#pragma once
// The object classes of 0x000AD000-0x000C4000 (spec M20): the game's object code between the stage and the render
// library, one source-file run after another. What the classes are is read from their code, not known; each is named for
// what its code does with it, and each field for the same (AGENTS rule 2, M12-D8). The classes found so far:
//
// - The member host and its members (vtables 0x001CDD60 and 0x001CDC60/0x001CDCB0/0x001CDCF8, 0x000C2xxx-0x000C3xxx):
//   a task that owns a singly linked list of members (first member +0x44, next +0xC8). The host runs the members'
//   update (slot +0x28), late update (+0x2C) and draw (+0x30, +0x38, +0x3C) methods for the members whose depth (+0x48)
//   is under a limit. Each member keeps a state in +0x34 and runs the method of that vtable slot (the state table at
//   0x00215E50 is nine tail-jump thunks to slots +0x00..+0x20) every update.
// - The anchor table (*0x00257CEC): up to four anchors (a position, a range, three angles and a direction) gathered
//   from the game's tasks 0x2C..., which every member measures itself against.
// - Task-table loops (0x000B1290, 0x000B12D0, 0x000B5E70): an array of records, each with a type that picks a handler
//   from a table of guest functions.
// - Animation tracks (0x000B45A0) and peer slots (0x000B3F40).
//
// Methods are free functions whose first parameter is the object (spec M12-D8). The conventions are the originals':
// each declaration says which, and game/hybrid binds them.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "task/task.h"
#include "vector3.h"

namespace game::objects {

using xmem::GuestAddr;
using xmem::GuestPtr;

constexpr GuestAddr kAnchorTablePointer = 0x00257CEC;   // the address of the anchor table object
constexpr GuestAddr kRenderDeviceWrapper = 0x00251D6C;  // the pointer to the render library's device wrapper
constexpr GuestAddr kMemberStateTable = 0x00215E50;     // nine thunks: state s calls vtable slot s * 4 of the member

// --- The anchor table ---

constexpr uint32_t kMaxAnchors = 4;   // 0x000C3CC7: CMP EAX, 4; JAE

// A direction in a 16-byte slot: 0x000C3BE0 writes the three floats and leaves the fourth dword.
struct AnchorDirection {
    Vector3 direction;
    uint32_t unused;
};
static_assert(sizeof(AnchorDirection) == 16, "a 16-byte slot, indexed by SHL 4");

struct AnchorTable {
    uint32_t unknown_0x00;
    uint32_t count;                              // +0x04: anchors gathered (0x000C3BE0 counts every id it tries)
    Vector3 position[kMaxAnchors];               // +0x08: copied from the source task's +0xCA4
    uint32_t range_bits[kMaxAnchors];            // +0x38: a float, copied as a dword from the source task's +0xCD4
    int32_t angles[kMaxAnchors][3];              // +0x48: the source task's +0xCBC (x, y, z angles)
    AnchorDirection direction[kMaxAnchors];      // +0x78: (0, 0, 1) rotated by the angles
    int32_t facing_angle;                        // +0xB8: rotate_y's angle in the member's draw (0x000C2560)
    uint32_t unknown_0xBC;
    GuestAddr scene_object;                      // +0xC0: the object the member's draw calls (0x000C2560)
    uint32_t unknown_0xC4;
    GuestAddr next_frames_holder;                // +0xC8: a record whose +8 is the frames record 0x000C3350 switches to
};
static_assert(offsetof(AnchorTable, count) == 0x04 && offsetof(AnchorTable, position) == 0x08 &&
                  offsetof(AnchorTable, range_bits) == 0x38 && offsetof(AnchorTable, angles) == 0x48 &&
                  offsetof(AnchorTable, direction) == 0x78 && offsetof(AnchorTable, facing_angle) == 0xB8 &&
                  offsetof(AnchorTable, scene_object) == 0xC0 && offsetof(AnchorTable, next_frames_holder) == 0xC8,
              "the anchor table's arrays (0x000C3BE0, 0x000C2480, 0x000C2AA0, 0x000C2560)");

// The fields of a game task that 0x000C3BE0 copies an anchor from.
struct AnchorSource {
    uint8_t unknown_0x00[0xCA4];
    Vector3 position;             // +0xCA4
    uint8_t unknown_0xCB0[0x0C];
    int32_t angles[3];            // +0xCBC
    uint8_t unknown_0xCC8[0x0C];
    uint32_t range_bits;          // +0xCD4
};
static_assert(offsetof(AnchorSource, angles) == 0xCBC && offsetof(AnchorSource, range_bits) == 0xCD4,
              "0x000C3C20..0x000C3CA4");

// The first task id 0x000C3BE0 looks for; it tries up to four ids from here (the count) and stops at 0x4B at the latest.
constexpr int32_t kFirstAnchorTask = 0x2C;
constexpr int32_t kLastAnchorTask = 0x4B;

// --- Members ---

constexpr uint32_t kMemberFlagVisible = 0x01;     // 0x000C3A20 runs the late update of a member with this bit
constexpr uint32_t kMemberFlagHidden = 0x02;      // and not this one; 0x000C3A60 draws only members without it
constexpr uint32_t kMemberFlagCleared = 0x10;     // cleared at the end of every update (0x000C2480)

struct HostedMember {
    GuestAddr vtable;                  // +0x00
    Vector3 position;                  // +0x04
    uint8_t unknown_0x10[0x10];
    uint32_t value_0x20;               // +0x20: copied to +0x40 by the update unless the state is 5 or 6
    uint8_t unknown_0x24[0x0C];
    uint32_t flags;                    // +0x30
    uint32_t state;                    // +0x34: picks the vtable slot the update runs (kMemberStateTable)
    uint8_t unknown_0x38[8];
    uint32_t copied_value_0x40;        // +0x40
    float nearest_anchor_distance;     // +0x44: the least distance to an anchor, 1000 when there is none
    float depth;                       // +0x48: the host runs the member only while it is under a limit
    uint32_t pass_kind;                // +0x4C: 2 is drawn in the host's second pass and third pass
    uint8_t unknown_0x50[0x0C];
    uint32_t facing_bits;              // +0x5C: a float, written by 0x000C2AA0
    uint32_t distance_class;           // +0x60: under 0x28 picks the draw's first object (0x000C2560)
    uint8_t unknown_0x64[4];
    uint32_t nearest_anchor;           // +0x68: the index of the nearest anchor
    uint8_t unknown_0x6C[0x0C];
    GuestAddr appearance;              // +0x78: a record whose byte +1 is the appearance kind
    GuestAddr frames;                  // +0x7C: a record whose int16 at +2 is the frame count
    float frame;                       // +0x80: the current frame
    uint8_t unknown_0x84[0x44];
    GuestPtr<HostedMember> next;       // +0xC8
};
static_assert(offsetof(HostedMember, position) == 0x04 && offsetof(HostedMember, value_0x20) == 0x20 &&
                  offsetof(HostedMember, flags) == 0x30 && offsetof(HostedMember, state) == 0x34 &&
                  offsetof(HostedMember, copied_value_0x40) == 0x40 &&
                  offsetof(HostedMember, nearest_anchor_distance) == 0x44 && offsetof(HostedMember, depth) == 0x48 &&
                  offsetof(HostedMember, pass_kind) == 0x4C && offsetof(HostedMember, facing_bits) == 0x5C &&
                  offsetof(HostedMember, distance_class) == 0x60 && offsetof(HostedMember, nearest_anchor) == 0x68 &&
                  offsetof(HostedMember, appearance) == 0x78 && offsetof(HostedMember, frames) == 0x7C &&
                  offsetof(HostedMember, frame) == 0x80 && offsetof(HostedMember, next) == 0xC8,
              "the member's fields (0x000C2480, 0x000C2AA0, 0x000C3350, 0x000C39E0)");

struct MemberHost {
    uint8_t unknown_0x00[0x10];
    uint32_t value_0x10;               // +0x10: 20.0f when drawn for pass 7 (0x000C3A60)
    uint8_t unknown_0x14[0x30];
    GuestPtr<HostedMember> first_member;   // +0x44
};
static_assert(offsetof(MemberHost, value_0x10) == 0x10 && offsetof(MemberHost, first_member) == 0x44,
              "0x000C3A60, 0x000C39E0");

// 0x000C39E0, thiscall with no stack arguments (fastcall of the host): runs the update (slot +0x28) of each member whose
// depth is below the limit at 0x001CA43C (400.0). The next member is read after the call.
void update_members(MemberHost* self);
// 0x000C3A20, the same for the late update (slot +0x2C): depth at most 400.0, flag 1 set, flag 2 clear.
void late_update_members(MemberHost* self);
// 0x000C3A60, thiscall (RET 4): the draw. For pass 7 only stores 20.0 in +0x10. Otherwise draws the members in three
// passes: slot +0x30 of each; slot +0x38 of each member without flag 2 whose pass_kind is 2, after device state 0x306 = 0;
// slot +0x3C of those with depth at most 50.0, after device states 0x302 = 0x303. Each draw is inside a matrix push and pop.
void draw_members(MemberHost* self, int32_t pass);

// 0x000C3BE0, thiscall with no stack arguments: fills the anchor table from the game's tasks 0x2C-0x2F.
void gather_anchors(AnchorTable* self);
// 0x000C2480, thiscall with no stack arguments: finds the member's nearest anchor, then runs its state's method.
void update_member(HostedMember* self);
// 0x000C2AA0, thiscall with no stack arguments: whether the member's nearest anchor is in front of it (EAX 1 or 0).
uint32_t member_faces_anchor(HostedMember* self);
// 0x000C2560, thiscall with no stack arguments: draws the anchor's scene object at the member.
void draw_member(HostedMember* self);
// 0x000C30C0, 0x000C3350 and 0x000C33C0: the member states that step the frame.
void advance_frame_wrapping(HostedMember* self);    // 0x000C30C0: frame += 0.5, back to 0 at the count
void advance_frame_to_end(HostedMember* self);      // 0x000C3350: frame += 0.5 until the last, then restart on the next
void advance_frame_when_flagged(HostedMember* self);   // 0x000C33C0: as 0x000C30C0 if flag 1, else state 0

// --- Records with typed handlers ---

// A task with an array of records (+0x44, +0x48 of them); each record's type picks a handler from a table of guest
// functions, which the task calls with the record's index.
struct RecordTask {
    uint8_t unknown_0x00[0x44];
    GuestAddr records;      // +0x44
    uint32_t count;         // +0x48
};
static_assert(offsetof(RecordTask, records) == 0x44 && offsetof(RecordTask, count) == 0x48,
              "0x000B1290, 0x000B12D0, 0x000B5E70");

constexpr GuestAddr kUpdateHandlers = 0x00215D48;       // 0x000B1290: handler by the type at record + 4
constexpr GuestAddr kLateUpdateHandlers = 0x00215D54;   // 0x000B12D0
constexpr GuestAddr kWideUpdateHandlers = 0x00215D60;   // 0x000B5E70: handler by the type at record + 0x10
constexpr uint32_t kRecordSize = 0x1E0;                 // 0x000B1290 and 0x000B12D0
constexpr uint32_t kWideRecordSize = 0x248;             // 0x000B5E70

// 0x000B1290, thiscall with no stack arguments: for each record whose first dword is not 0, calls the handler of its
// type (a thiscall of the task, one stack argument: the index).
void update_records(RecordTask* self);
// 0x000B12D0: the same with the table at 0x00215D54, and afterwards clears the record's dwords at +0x74, +0x78, +0x7C.
void late_update_records(RecordTask* self);
// 0x000B5E70: 0x248-byte records whose type is at +0x10, the table at 0x00215D60.
void update_wide_records(RecordTask* self);

// --- Animation tracks and peers ---

// One track's header (0x000B45A0): the number of keys and the length in frames.
struct KeyTrack {
    uint32_t key_count;     // +0x00: the last key is key_count - 1
    uint32_t length;        // +0x04: an unsigned count of frames
};
static_assert(sizeof(KeyTrack) == 8, "two dwords");

// The owner of the tracks: per index, a key table at +0xB4 (16-byte entries whose first dword is a frame), a scene
// object at +0xC0 and a KeyTrack at +0x13C (each an array of guest addresses).
constexpr uint32_t kKeyTablesOffset = 0xB4;
constexpr uint32_t kTrackObjectsOffset = 0xC0;
constexpr uint32_t kTracksOffset = 0x13C;

struct TrackOwner {
    uint8_t unknown_0x00[0xB4];
};

// 0x000B45A0, thiscall (RET 0xC): the vector at frame `time` of track `index`. The time is clamped to the last frame
// (length - 1); the key interval is found by 0x000B3E10 and the position within it is the fraction u, clamped to 0..1.
// The track's scene object (slot +0x14: the interval, slot +0x1C: fills a vector for u) makes the vector, which is
// copied to `out`.
void interpolate_track(TrackOwner* self, int32_t index, float time, Vector3* out);

// A task of the game's peer set: the lap-like progress (+0x1BC) and range (+0x1C4) that 0x000B3F40 compares.
struct PeerTask {
    task::Task task;
    uint8_t unknown_0x40[0x17C];
    float progress;         // +0x1BC
    uint8_t unknown_0x1C0[4];
    float reach;            // +0x1C4
};
static_assert(offsetof(PeerTask, progress) == 0x1BC && offsetof(PeerTask, reach) == 0x1C4, "0x000B3F40");

struct PeerSet {
    uint8_t unknown_0x00[0x8C];
    uint32_t peer_ids[10];  // +0x8C: task ids, 0 for none
};
static_assert(offsetof(PeerSet, peer_ids) == 0x8C, "0x000B3F40");

// 0x000B3F40, thiscall (RET 4): 1 when a peer in the set outranks `subject`, else 0. A peer is the task of an id in the
// set that exists and is not the subject. It outranks the subject when its progress is above the subject's and the
// subject's reach times 3.5 is not below the difference, or when the progress is equal and the subject's own slot in the
// set (the first id of the set that is the subject's, else the subject's address) comes after the peer's.
uint32_t peer_outranks(PeerSet* self, PeerTask* subject);

// --- Single functions ---

// 0x000AD340, thiscall with no stack arguments: adds the distance from +0x50 to +0x1E0 times 10 times -182.044 (a
// binary angle per degree, negated), truncated, to the dword at +0x204.
struct TravelTask {
    uint8_t unknown_0x00[0x50];
    Vector3 from;               // +0x50
    uint8_t unknown_0x5C[0x184];
    Vector3 to;                 // +0x1E0
    uint8_t unknown_0x1EC[0x18];
    uint32_t travelled;         // +0x204
};
static_assert(offsetof(TravelTask, from) == 0x50 && offsetof(TravelTask, to) == 0x1E0 &&
                  offsetof(TravelTask, travelled) == 0x204,
              "0x000AD340");
void accumulate_travel(TravelTask* self);

// A tree of nodes whose children are at +0x64 and +0x68 (0x000B9C20).
struct TreeNode {
    uint8_t unknown_0x00[0x64];
    GuestPtr<TreeNode> first;     // +0x64
    GuestPtr<TreeNode> second;    // +0x68
};
static_assert(offsetof(TreeNode, first) == 0x64 && offsetof(TreeNode, second) == 0x68, "0x000B9C20");
// 0x000B9C20, cdecl: walks the tree depth first, first child before second; each visited node takes one from the
// counter and the node reached when the counter is already 0 is the result (its guest address), or 0 when the tree ends.
GuestAddr find_node_by_countdown(TreeNode* node, uint32_t* counter);

// What 0x000B9B50 reads of an object: a scene node at +0xC (else +8) whose 16 bytes at +0x54 are a point.
struct SceneNode {
    uint8_t unknown_0x00[0x54];
    uint32_t point[4];          // +0x54
};
static_assert(offsetof(SceneNode, point) == 0x54, "0x000B9B50");
struct ViewedObject {
    uint8_t unknown_0x00[8];
    GuestPtr<SceneNode> fallback_node;   // +0x08
    GuestPtr<SceneNode> node;            // +0x0C
};
static_assert(offsetof(ViewedObject, fallback_node) == 0x08 && offsetof(ViewedObject, node) == 0x0C, "0x000B9B50");
// 0x000B9B50, cdecl: transforms the object's point by the current matrix, stores its z in *depth, asks the render
// device's slot +0x9C about the point (the device may move it), and returns a class of the depth: 3 when the device says
// no (or the depth is 500), 0 for a depth up to 400, 1 up to 500, 2 beyond 500.
uint32_t classify_view_depth(const ViewedObject* object, float* depth);

// 0x000C1F20, stdcall (RET 0xC): turns the three angles toward the direction `direction`, each by at most `limit`. The
// angles are int32s; the pitch (angles[0]) moves toward the angle of the direction rotated back by its yaw, the yaw
// (angles[1]) toward the direction's own; angles[2] is cleared. A direction with x and z both under 0.001 does nothing.
void turn_toward(int32_t* angles, const Vector3* direction, int32_t limit);
// 0x000C1300, stdcall (RET 8): *out = the vector (0, 0, 1) at 0x00215DDC turned by the three angles (y, then -x, then z).
void rotate_unit_vector(const int32_t* angles, Vector3* out);

}  // namespace game::objects
