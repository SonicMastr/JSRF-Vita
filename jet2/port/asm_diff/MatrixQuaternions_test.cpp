// MUSASHI/MatrixQuaternions.asm (converted by masm_to_gas.py) against jet2/vita/engine/MatrixQuaternions.cpp.
//
// Each trial builds a random matrix stack, runs the original, puts the stack back, runs the C++ and compares the
// whole stack (the bottom matrix is Quaternion's scratch) and the top-of-stack pointer.
#include "asm_diff.h"

#include "MUSASHI/MMatrix.hpp"

extern "C" {
void __attribute__((fastcall)) orig_Quaternion(MGLQUATERNION * q);
void orig_ScaleX(float a);
void orig_ScaleY(float a);
void orig_ScaleZ(float a);
}

namespace engine_under_test {
void __fastcall Quaternion(MGLQUATERNION * q);
void ScaleX(float a);
void ScaleY(float a);
void ScaleZ(float a);
}

namespace mine = engine_under_test;

constexpr int STACK_FLOATS = 8 * 16;

alignas(16) static float g_stack[STACK_FLOATS];
static float * g_head;
float * * g_lplpCurrentMatrix = &g_head;
float * g_lpMatrixStackBase = g_stack;

using namespace asm_diff;

template <class Original, class Rewritten>
static void compare(const char * what, int trial, Original original, Rewritten rewritten) {
    static float before[STACK_FLOATS], after_original[STACK_FLOATS];
    float * const head = g_head;
    memcpy(before, g_stack, sizeof g_stack);
    original();
    memcpy(after_original, g_stack, sizeof g_stack);
    float * const head_after_original = g_head;
    memcpy(g_stack, before, sizeof g_stack);
    g_head = head;
    rewritten();
    for (int i = 0; i < STACK_FLOATS; i += 8) expect_same(what, after_original + i, g_stack + i, 32, trial);
    expect_same(what, &head_after_original, &g_head, sizeof g_head, trial);
}

static float random_value() {
    switch (next_bits() % 16) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return 1.0f;
        case 3: return -1.0f;
        default: return next_float(10.0f);
    }
}

static void random_stack() {
    for (int i = 0; i < STACK_FLOATS; i++) g_stack[i] = random_value();
    g_head = g_stack + 16 * (3 + next_bits() % 3);
}

int main() {
    for (int trial = 0; trial < 20000; trial++) {
        random_stack();
        float outside[8];
        for (float & value : outside) value = random_value();
        float * place = outside + next_bits() % 4;
        switch (next_bits() % 6) {
            case 0: place = g_head + next_bits() % 13; break;    // inside the current matrix
            case 1: place = g_stack + next_bits() % 13; break;   // inside the matrix being built
            default: break;
        }
        MGLQUATERNION * q = (MGLQUATERNION *)place;
        if (next_bits() % 3 == 0) {   // a unit quaternion
            const float length = sqrtf(q->w * q->w + q->x * q->x + q->y * q->y + q->z * q->z);
            if (length > 0.0f) {
                q->w /= length;
                q->x /= length;
                q->y /= length;
                q->z /= length;
            }
        }
        compare("Quaternion", trial, [=] { orig_Quaternion(q); }, [=] { mine::Quaternion(q); });

        random_stack();
        const float a = random_value();
        compare("ScaleX", trial, [=] { orig_ScaleX(a); }, [=] { mine::ScaleX(a); });
        compare("ScaleY", trial, [=] { orig_ScaleY(a); }, [=] { mine::ScaleY(a); });
        compare("ScaleZ", trial, [=] { orig_ScaleZ(a); }, [=] { mine::ScaleZ(a); });
    }
    return finish("MatrixQuaternions");
}
