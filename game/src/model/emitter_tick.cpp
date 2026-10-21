// The emitter's per-frame work (model.h): ageing its particles (0x000612D0), fading it with distance (0x0005FE80),
// looking a component up in its table of bounds (0x00060300) and sizing an emitter for a definition (0x00060A40). The x87
// runs at 53-bit precision (the CRT's _controlfp(_PC_53), 0x0017DB1E): a value the original keeps on the x87 stack is a
// double here, and a dword it stores is a float.
#include "crt/malloc.h"
#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "model/emitter.h"
#include "model/fpu.h"
#include "model/model.h"
#include "task/task.h"

namespace game::model {
namespace {

// Whether the kind's entry in the table at 0x001FA200 has `bit` set in its flags (40-byte entries, flags at +4):
// TEST BYTE [kind * 5 * 8 + 0x001FA204], bit.
bool kind_has_flag(int32_t kind, uint8_t bit) {
    return (global<uint8_t>(kKindTable + 4 + xmem::GuestAddr(kind) * 40) & bit) != 0;
}

// 0x000613CC: the end of an emitter: it and its children are killed (0x00011BE0, 0x00011C20).
void end_emitter(Emitter* self) {
    task::kill(&self->task);
    task::kill_list(self->task.first_child.get());
}

}  // namespace

void tick_particles(Emitter* self) {
    if (self->active != 0) {
        for (int32_t index = 0; index < self->definition.capacity; ++index) {
            Particle* particle = self->particles[size_t(index)].get();
            if (particle == nullptr) continue;
            const int32_t age = ++particle->age;
            // A negative life lasts for ever (JL); a particle younger than its life stays (JL).
            if (particle->life < 0 || age < particle->life) continue;
            // 0x00061314..: the particle's extra block (if any) and the particle are freed, and its slot cleared.
            if (particle->extra != 0) crt::free(particle->extra);
            crt::free(xmem::guest(particle));
            self->particles[size_t(index)] = xmem::GuestPtr<Particle>();
            --self->particle_count;
            // 0x0006134A: for a kind with flag 4, when the last particle is gone and the emitter's duration is over, the
            // emitter ends.
            if (!kind_has_flag(self->kind, 4)) continue;
            if (self->particle_count > 0) continue;
            if (self->duration < 0) continue;
            if (self->age >= self->duration) {
                end_emitter(self);
                return;
            }
        }
    }
    // 0x00061379: the emitter's own age goes on while its duration has not run out (a negative duration never does).
    const int32_t duration = self->duration;
    if (duration < 0 || self->age < duration) ++self->age;
    // 0x0006139C: the same ending, when it was not reached through a particle's.
    if (kind_has_flag(self->kind, 4) && self->keep_alive == 0 && self->particle_count <= 0 && duration >= 0 &&
        self->age >= duration) {
        end_emitter(self);
        return;
    }
    ++self->tick_count;
}

uint32_t fade_by_distance(Emitter* self) {
    // 0x0005FE86..0x0005FEA5: the definition's position through the view matrix, on the matrix stack's next slot.
    matrix::push();
    matrix::load(&self->view_matrix);
    Vector3 viewed;
    matrix::transform_point(&viewed, &self->definition.position);
    matrix::pop();
    // The distance in the view plane: z * z + x * x as doubles, stored as a float and square-rooted (0x0014C820).
    const float sum = float(double(viewed.z) * double(viewed.z) + double(viewed.x) * double(viewed.x));
    const float distance = math::square_root(sum);
    // FCOMP with the far distance, TEST AH,0x41; JNE: below, equal and NaN go on; only a distance above it (ordered) makes
    // the emitter invisible.
    if (double(distance) > double(self->fade_end)) {
        self->alpha = 0.0f;
        return 0;
    }
    ++self->visible_ticks;
    // FCOMP with the near distance, TEST AH,0x41; JP: at or below it (ordered), the emitter is fully visible.
    if (double(distance) <= double(self->fade_start)) {
        self->alpha = 1.0f;
        return 1;
    }
    // Otherwise 1 - (distance - near) / (far - near), in doubles.
    self->alpha = float(double(global<float>(kOne)) -
                        (double(distance) - double(self->fade_start)) / (double(self->fade_end) - double(self->fade_start)));
    return 1;
}

int32_t locate_pair(Emitter* self, uint32_t component, float first, float second, float* out, float first_margin,
                    float second_margin) {
    // The definition's position along the component's axis; the component indexes the emitter's memory unchecked
    // ([ECX + component * 4 + 0x27C]).
    const float shift = *xmem::host<float>(xmem::guest(&self->definition.position) + 4 * component);
    const bool relative = self->definition.space_mode == 1;
    if (relative) {
        // 0x0006031C..0x0006033A: both values are moved by the position, each sum a double stored as a float.
        first = float(double(first) + double(shift));
        second = float(double(second) + double(shift));
    }
    for (int32_t i = 0; i < self->pair_count; ++i) {
        if (self->pairs[i].id != int32_t(component)) continue;
        // FLD; FST (the bound, kept as a float on the stack); FSTP [out]: a signaling NaN comes out quiet.
        const float bound = through_the_x87(self->pairs[i].value);
        *out = bound;
        const double limit = double(bound);
        // 0x0006035D..: (first - margin) <= bound and (second - margin) >= bound (FSUB, FCOMP, TEST AH): the range is below
        // the bound's... each compare is ordered, so a NaN falls through to the next test and then the next pair.
        if (double(first) - double(first_margin) <= limit && double(second) - double(second_margin) >= limit) {
            if (relative) *out = float(limit - double(shift));   // 0x000603BF
            return -1;
        }
        if (double(second) + double(second_margin) <= limit && double(first) + double(first_margin) >= limit) {
            if (relative) *out = float(limit - double(shift));   // 0x000603D5
            return 1;
        }
    }
    return 0;
}

uint32_t emitter_bytes(const Definition* definition) {
    // 0x00060A46..: the product (a + 1) * b * c of three of the definition's ints, wrapping as IMUL does, divided by 60 (the
    // multiply-by-0x88888889 sequence is the signed division, truncating toward zero) and one added.
    const int32_t product =
        int32_t(uint32_t(definition->blended_int_25c + 1) * uint32_t(definition->blended_int_21c) *
                uint32_t(definition->blended_int_210));
    int32_t count = product / 60 + 1;
    if (definition->capacity < count) count = definition->capacity;   // CMP; JGE keeps the quotient, else the capacity
    // 0x00060A86: 0x1558 (the emitter's own size) + count * 181 + a * 12, then count times 16, 24 or 112 for mode 0, 1, 2.
    uint32_t bytes = 0x1558u + uint32_t(count) * 0xB5u + uint32_t(definition->blended_int_25c) * 12u;
    switch (definition->mode) {
        case 0: return bytes + uint32_t(count) * 16u;
        case 1: return bytes + uint32_t(count) * 24u;
        case 2: return bytes + uint32_t(count) * 0x70u;
        default: return bytes;
    }
}

}  // namespace game::model
