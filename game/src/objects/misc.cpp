// Single functions of the object classes (objects.h): 0x000AD340, 0x000B9B50, 0x000B9C20, 0x000C1300 and 0x000C1F20.
#include <cstdint>
#include <cstring>

#include "game/convert.h"
#include "game/global.h"
#include "game/guest.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "objects/float_copy.h"
#include "objects/objects.h"

namespace game::objects {
namespace {

constexpr GuestAddr kTravelScaleA = 0x001CA81C;      // 10.0f
constexpr GuestAddr kTravelScaleB = 0x001CD728;      // -182.0444...f: binary angle units per degree, negated
constexpr GuestAddr kClose = 0x001CA43C;             // 400.0f
constexpr GuestAddr kFar = 0x001CA6C0;               // 500.0f
constexpr GuestAddr kTurnDeadZone = 0x001CB088;      // 0.001f
constexpr GuestAddr kForwardVector = 0x00215DDC;     // (0, 0, 1)

constexpr uint32_t kDeviceSlotProject = 0x9C;        // the render library's device wrapper, slot +0x9C

// The dword `value + delta`, wrapping.
int32_t wrap_add(int32_t value, int32_t delta) {
    return int32_t(uint32_t(value) + uint32_t(delta));
}

int32_t negated(int32_t value) {
    return int32_t(0u - uint32_t(value));
}

// A step of at most `limit` from `current` toward `target`, by the difference as a signed 16-bit angle (MOVSX CX/AX):
// beyond `limit` the angle moves by `limit`, beyond -`limit` by -`limit`, and otherwise lands on the target.
int32_t step_toward(int32_t current, int32_t target, int32_t limit) {
    const int32_t difference = int16_t(uint32_t(target) - uint32_t(current));
    if (difference > limit) return wrap_add(current, limit);
    if (difference < negated(limit)) return wrap_add(current, negated(limit));
    return target;
}

}  // namespace

// 0x000AD340: FLD [ESI+0x1E0]; FSUB [ESI+0x50]; FSTP [ESP+4], and the same for y and z: each difference is taken at 53
// bits and stored as a float. 0x0014C6B0 gives the length; FMUL 10.0; FMUL -182.04; CALL 0x0017C3E8 (_ftol); ADD
// [ESI+0x204],EAX (the low dword of the truncated value).
void accumulate_travel(TravelTask* self) {
    Vector3 delta;
    delta.x = float(double(self->to.x) - double(self->from.x));
    delta.y = float(double(self->to.y) - double(self->from.y));
    delta.z = float(double(self->to.z) - double(self->from.z));
    const float length = math::length(&delta);
    double scaled = double(length) * double(global<float>(kTravelScaleA));
    scaled = scaled * double(global<float>(kTravelScaleB));
    self->travelled += uint32_t(truncate_to_int64(scaled));
}

// 0x000B9B50.
uint32_t classify_view_depth(const ViewedObject* object, float* depth) {
    // The point is a 16-byte local; when the object has neither node it is left as the stack held it (zero here).
    uint32_t point[4] = {0, 0, 0, 0};
    const SceneNode* node = object->node.get();
    if (node == nullptr) node = object->fallback_node.get();
    if (node != nullptr) std::memcpy(point, node->point, sizeof(point));

    // 0x001BAB20, in place (ECX = EDX = the local).
    Vector3 position;
    std::memcpy(&position, point, sizeof(position));
    matrix::transform_point(&position, &position);
    std::memcpy(point, &position, sizeof(position));
    // FLD [ESP+0xC]; FSTP [ESI]: the z, through the x87.
    const uint32_t z = after_x87_copy(point[2]);
    std::memcpy(depth, &z, 4);

    // MOV EAX,[0x251D6C]; MOV ECX,[EAX]; PUSH &point; PUSH EAX; CALL [ECX+0x9C]: (device, point), stdcall.
    const GuestAddr device = global<GuestAddr>(kRenderDeviceWrapper);
    const uint32_t accepted = guest::call_stdcall(guest::virtual_target(device, kDeviceSlotProject), {device, 0},
                                                  {guest::Scratch{1, point, sizeof(point)}});
    if (accepted == 0) return 3;

    // FCOMP 400.0; JP: the depth up to 400 (and not unordered) is class 0.
    if (*depth <= global<float>(kClose)) return 0;
    // FCOMP 500.0; TEST AH,5; JP: below 500 is class 1; TEST AH,0x41; JNE: above 500 is class 2.
    if (*depth < global<float>(kFar)) return 1;
    if (*depth > global<float>(kFar)) return 2;
    // 500 exactly or NaN: *depth = 0x0014C7F0 (absolute value), class 3.
    *depth = math::absolute(*depth);
    return 3;
}

// 0x000B9C20: the counter is decremented before the children are searched, first child first.
GuestAddr find_node_by_countdown(TreeNode* node, uint32_t* counter) {
    if (*counter == 0) return xmem::guest(node);
    *counter -= 1;
    if (node->first.address() != 0) {
        const GuestAddr found = find_node_by_countdown(node->first.get(), counter);
        if (found != 0) return found;
    }
    if (node->second.address() != 0) {
        const GuestAddr found = find_node_by_countdown(node->second.get(), counter);
        if (found != 0) return found;
    }
    return 0;
}

// 0x000C1300: PUSH identity; ECX = angles[1], rotate_y; ECX = -angles[0], rotate_x; ECX = angles[2], rotate_z; then
// 0x001BAC00 with ECX = the output and EDX = 0x00215DDC; pop.
void rotate_unit_vector(const int32_t* angles, Vector3* out) {
    matrix::push_identity();
    matrix::rotate_y(angles[1]);
    matrix::rotate_x(negated(angles[0]));
    matrix::rotate_z(angles[2]);
    matrix::transform_vector(out, &global<Vector3>(kForwardVector));
    matrix::pop();
}

// 0x000C1F20.
void turn_toward(int32_t* angles, const Vector3* direction, int32_t limit) {
    // FCOMP 0.001 on |x|, then on |z|: both below it (and ordered) leave the angles alone.
    const float dead_zone = global<float>(kTurnDeadZone);
    if (math::absolute(direction->x) < dead_zone && math::absolute(direction->z) < dead_zone) return;

    matrix::push_identity();
    // PUSH z; PUSH x; CALL 0x0014C7D0: atan2_angle(y = x, x = z), the direction's yaw.
    const int32_t yaw = math::atan2_angle(direction->x, direction->z);
    matrix::rotate_y(negated(yaw));
    Vector3 turned;
    matrix::transform_vector(&turned, direction);
    // |turned.z| goes through a float stack slot; atan2_angle(y = turned.y, x = |turned.z|) is the pitch.
    const float depth = math::absolute(turned.z);
    const int32_t pitch = math::atan2_angle(turned.y, depth);
    // angles[0] first: the 16-bit difference of the pitch from it, clamped; then angles[1] from the yaw.
    angles[0] = step_toward(angles[0], pitch, limit);
    angles[1] = step_toward(angles[1], yaw, limit);
    angles[2] = 0;
    matrix::pop();
}

}  // namespace game::objects
