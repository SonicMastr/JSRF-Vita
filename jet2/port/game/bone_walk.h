// jet2/port/game: the walk of a skeleton's meshes at its keys, one call a bone (spec m31i).
//
// The game's DrawMeshTreeAtKeys (0x0005E9B0, JSRF/Core/KeyframeAnimation.cpp) makes each bone's matrix with one call of
// the matrix library per step: push, translate, translate by the key, rotate, scale, translate back, store. Each step
// stores rows that the next one loads again. This walk does the same steps in the same order, with the keys blended by
// the game's own vSubScaleAdd and BlendAngles, and the whole matrix in jet2_push_bone (engine/MatrixStack.cpp). The mesh
// functions are called in the game's order, with the same matrix on top of the stack and in the drawer's slot.
//
// The meshes lie in the walk's order: Progress::BuildTree (0x00047D40) lays a tree out in preorder, so the walk asks
// for the mesh three places on. A mesh takes a key record, in the same order.
//
// bone_patches.py includes it after BlendAngles: it needs the unit's types.
#pragma once

#include "walk_ahead.h"

void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,
                    const float * scale);

// The next bone's elements of its arrays, and the record after it (for the next step's ask).
__attribute__((always_inline)) inline void jet2_ask_keys(BoneKeys * next, int from, int to) {
    JET2_ASK(next + 1);
    const DWORD channels = next->channels;
    if (channels & eANIMCHANNEL_TRANSLATION) {
        JET2_ASK(next->arrays.translation + from);
        JET2_ASK(next->arrays.translation + to);
    }
    if (channels & eANIMCHANNEL_ROTATION) {
        JET2_ASK(next->arrays.rotation + from);
        JET2_ASK(next->arrays.rotation + to);
    }
    if (channels & eANIMCHANNEL_SCALE) JET2_ASK(next->arrays.scale + from);
}

void DrawMeshTreeAtKeys(Progress * drawer, ProgressMesh * mesh, AnimCursor * cursor) {
    for (; mesh != NULL; mesh = mesh->sibling) {
        jet2_ask<0, 52, 104>(reinterpret_cast<const char *>(mesh) + 3 * sizeof(ProgressMesh));
        BoneKeys * const keys = cursor->keys;
        // a mesh with a child or a sibling has a bone after it, so the next record is there
        if (mesh->child != NULL || mesh->sibling != NULL) jet2_ask_keys(keys + 1, cursor->from, cursor->to);
        const DWORD channels = keys->channels;
        // written before they are read; the game's units zero every local otherwise
        __attribute__((uninitialized)) D3DVECTOR translation, scale;
        __attribute__((uninitialized)) int angles[3];
        if (channels & eANIMCHANNEL_TRANSLATION) {
            vSubScaleAdd(&translation, &keys->arrays.translation[cursor->from], &keys->arrays.translation[cursor->to],
                         cursor->t);
        }
        if (channels & eANIMCHANNEL_ROTATION) {
            BlendAngles(angles, &keys->arrays.rotation[cursor->from], &keys->arrays.rotation[cursor->to], cursor->t,
                        cursor->from <= cursor->to ? 0 : 1);
        }
        if (channels & eANIMCHANNEL_SCALE) {
            vSubScaleAdd(&scale, &keys->arrays.scale[cursor->from], &keys->arrays.scale[cursor->to], cursor->t);
        }
        jet2_push_bone(drawer->matrices[mesh->matrix].m, mesh->nodeMatrix.m,
                       channels & eANIMCHANNEL_TRANSLATION ? &translation.x : NULL,
                       channels & eANIMCHANNEL_ROTATION ? angles : NULL,
                       channels & eANIMCHANNEL_SCALE ? &scale.x : NULL);
        if (mesh->entry != 0) {
            g_meshDrawFuncs[cursor->kind](drawer, mesh);
        }
        cursor->keys += 1;
        if (mesh->child != NULL) {
            DrawMeshTreeAtKeys(drawer, mesh->child, cursor);
        }
        PopMatrix();
    }
}
