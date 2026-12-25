// A box for each mesh of a stage model (M68), made from the model's vertices while the model loads
// (StageBin::LoadModelSet) and kept here, by the model's Progress, until the model goes (StageBin::ReleaseGroup). The
// stage's list job reads them (stage_list.h).
//
// The table is written only while no list job runs: LoadModelSet and ReleaseGroup end the job first
// (jet2_list_forget), and the next job's start hands the table to its core. Nothing here is a structure of the game's.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../engine/view_box.h"

namespace jet2 {
namespace boxes {

// The box around a mesh description's vertex positions (MUSASHI/MeshDescription.hpp: vertices, vertexCount, flags,
// stride), in the mesh's own space. False, and no box (centre[3] = 0), unless every vertex starts with its position as
// three finite floats that are drawn where they stand: the position kind XYZ (FVF bits 0xE = 2). The screen-space kind
// (XYZRHW) has no view volume to test against, and in the blended kinds (XYZB1 and up) weights may move the position.
template <class Description> bool mesh_box(const Description * mesh, engine::Box * box) {
    memset(box, 0, sizeof *box);
    if (mesh == NULL || mesh->vertices == NULL || mesh->vertexCount == 0) return false;
    if ((mesh->flags & 0xE) != 2 || mesh->stride < 3 * sizeof(float)) return false;

    float low[3], high[3];
    for (unsigned int i = 0; i < mesh->vertexCount; i++) {
        float position[3];
        memcpy(position, (const uint8_t *)mesh->vertices + (size_t)i * mesh->stride, sizeof position);
        for (int k = 0; k < 3; k++) {
            if (!(position[k] - position[k] == 0.0f)) return false;   // a NaN or an infinity
            if (i == 0 || position[k] < low[k]) low[k] = position[k];
            if (i == 0 || position[k] > high[k]) high[k] = position[k];
        }
    }

    engine::Box out;
    for (int k = 0; k < 3; k++) {
        out.centre[k] = (low[k] + high[k]) * 0.5f;
        const float above = high[k] - out.centre[k], below = out.centre[k] - low[k];
        out.half[k] = above > below ? above : below;
        if (!(out.half[k] - out.half[k] == 0.0f)) return false;   // too far apart for floats
        // the subtractions rounded: widen until the box holds both ends
        while (out.centre[k] - out.half[k] > low[k] || out.centre[k] + out.half[k] < high[k]) {
            out.half[k] = nextafterf(out.half[k], HUGE_VALF);
        }
    }
    out.centre[3] = 1.0f;
    out.half[3] = 0.0f;
    *box = out;
    return true;
}

// The boxes of the loaded models, sorted by their Progress. A plain static object starts empty; it takes memory only
// while it holds models.
class Table {
public:
    // Keeps `boxes` (from malloc; the table frees it), one for each of the model's `count` meshes, in place of any older
    // boxes under the same model. NULL, or no memory to note the model, means the model has no boxes.
    void keep(const void * model, const void * meshes, unsigned int count, engine::Box * boxes) {
        forget(model);
        if (boxes == NULL) return;
        if (used == room) {
            const unsigned int wider = room == 0 ? 16 : room * 2;
            Model * more = (Model *)realloc(models, wider * sizeof *models);
            if (more == NULL) {
                free(boxes);
                return;
            }
            models = more;
            room = wider;
        }
        const unsigned int at = place(model);
        memmove(models + at + 1, models + at, (used - at) * sizeof *models);
        models[at].model = model;
        models[at].meshes = meshes;
        models[at].count = count;
        models[at].boxes = boxes;
        used++;
    }

    // The boxes kept for this model with these meshes, or NULL. A box whose centre[3] is 0 is no box.
    const engine::Box * find(const void * model, const void * meshes, unsigned int count) const {
        const unsigned int at = place(model);
        if (at == used || models[at].model != model) return NULL;
        return models[at].meshes == meshes && models[at].count == count ? models[at].boxes : NULL;
    }

    // Frees a model's boxes; a model made later at its address then finds none.
    void forget(const void * model) {
        const unsigned int at = place(model);
        if (at == used || models[at].model != model) return;
        free(models[at].boxes);
        used--;
        memmove(models + at, models + at + 1, (used - at) * sizeof *models);
        if (used == 0) {
            free(models);
            models = NULL;
            room = 0;
        }
    }

    unsigned int size() const { return used; }

private:
    struct Model {
        const void * model;
        const void * meshes;
        unsigned int count;
        engine::Box * boxes;
    };

    // Where the model is, or would be.
    unsigned int place(const void * model) const {
        unsigned int from = 0, to = used;
        while (from < to) {
            const unsigned int middle = (from + to) / 2;
            if ((uintptr_t)models[middle].model < (uintptr_t)model) from = middle + 1;
            else to = middle;
        }
        return from;
    }

    Model * models = NULL;
    unsigned int used = 0;
    unsigned int room = 0;
};

}  // namespace boxes
}  // namespace jet2
