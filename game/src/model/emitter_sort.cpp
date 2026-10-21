// Sorting an emitter's visible particles by depth (model.h): 0x00061F10 builds the keys, 0x00060470 sorts them. The x87
// runs at 53-bit precision (the CRT's _controlfp(_PC_53), 0x0017DB1E): a value the original keeps on the x87 stack is a
// double here, and a dword it stores is a float.
#include "game/global.h"
#include "model/emitter.h"
#include "model/fpu.h"
#include "model/model.h"

namespace game::model {

void sort_depths(Emitter* self, int32_t descending, int32_t low, int32_t high) {
    for (;;) {
        float* keys = self->sort_keys.get();
        int32_t* values = self->sort_values.get();
        // 0x00060483..0x00060499: the pivot is the mean of the first and last keys, a double sum halved (FADD, FMUL 0.5
        // from 0x001C4550) and stored as a float.
        const float pivot = float((double(keys[low]) + double(keys[high])) * double(global<float>(kHalf)));
        int32_t i = low, j = high;
        if (low < high) {   // CMP EBP,EDI; JGE 0x00060579
            for (;;) {
                // FCOMP against the pivot and TEST AH: a key that is NaN is neither less nor greater, so it stops a scan.
                if (descending == 0) {
                    while (keys[i] < pivot) ++i;   // ascending: skip the keys below the pivot from the left
                    while (keys[j] > pivot) --j;   // and the keys above it from the right
                } else {
                    while (keys[i] > pivot) ++i;
                    while (keys[j] < pivot) --j;
                }
                if (i >= j) break;   // CMP ECX,ESI; JGE 0x00060575
                // 0x00060539: swap the two keys and the two values. The key at i goes through the x87 (FLD, then FSTP
                // after the key at j was copied over it); the others are dword moves.
                const float key_i = keys[i];
                const int32_t value_i = values[i];
                keys[i] = keys[j];
                values[i] = values[j];
                keys[j] = through_the_x87(key_i);
                values[j] = value_i;
                ++i;
                --j;
                if (i == j) ++j;   // 0x0006056A: two scans meeting on one element step past it, and the loop goes on
                if (!(i < j)) break;
            }
        }
        if (low < i - 1) sort_depths(self, descending, low, i - 1);   // 0x00060579..0x00060589
        if (high > j + 1) {   // 0x0006058E..0x00060597: the right part, by iteration
            low = j + 1;
            continue;
        }
        return;
    }
}

void sort_visible_particles(Emitter* self) {
    self->sorted_count = 0;
    const Definition& definition = self->definition;
    for (int32_t index = 0; index < definition.capacity; ++index) {
        const Particle* particle = self->particles[size_t(index)].get();
        if (particle == nullptr) continue;
        float x = particle->position.x, y = particle->position.y;
        double z = double(particle->position.z);
        if (definition.space_mode == 1) {
            // 0x00061F5E: x and y are added to the definition's position and stored as floats; z is added and stays on the
            // x87 stack as a double, unrounded.
            x = float(double(x) + double(definition.position.x));
            y = float(double(y) + double(definition.position.y));
            z = z + double(definition.position.z);
        }
        // 0x00061F8A: the depth is z * m22 + y * m12 + x * m02 + m32, each product and sum in doubles (the third column of
        // the view matrix).
        const matrix::Matrix& view = self->view_matrix;
        double depth = z * double(view.m[2][2]);
        depth = depth + double(y) * double(view.m[1][2]);
        depth = depth + double(x) * double(view.m[0][2]);
        depth = depth + double(view.m[3][2]);
        // FCOM with 0.0; TEST AH,5; JNP: a depth below zero (ordered) is skipped; zero, above and NaN are kept.
        if (!(depth < double(global<float>(kZero)))) {
            self->sort_keys[size_t(self->sorted_count)] = float(depth);
            self->sort_values[size_t(self->sorted_count)] = index;
            ++self->sorted_count;
        }
    }
    // 0x00061FF0: CMP EAX,1; JLE: with two or more keys, sort them descending (the flag 1) from the first to the last.
    if (self->sorted_count > 1) sort_depths(self, 1, 0, self->sorted_count - 1);
}

}  // namespace game::model
