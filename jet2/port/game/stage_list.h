// The stage's sorted list, made by a job on another core (M35). Included by the game's unit of
// StageBin::ListSorted (JSRF/Mission/TalkTriggers.cpp, game/stage_list_patches.py), after its includes: it reads the
// game's own types and calls the game's fmin.
//
// ListSorted puts the objects of type 1 in the regions in view in the order of their depth. For that it multiplies each
// object's matrix with the view's and sends its bounding sphere's centre through the product. StageBin::DrawSorted then
// multiplies the same matrices again, and its mesh functions test each mesh's sphere against the view volume. The job does all of it
// on matrices of its own, with the matrix stack's sums (engine/matrix_ops.h) and the view volume's test
// (engine/view_volume.h), so every value is the game's bit for bit.
//
// StageBin::DrawStatic (type 0) and DrawTransparent (type 3) draw their objects under the view alone, and they are the
// camera's first draw passes. The job walks those first and hands each object's answers over as soon as they are made;
// the draws take them in the walk's order, waiting for the next one when they are ahead (stage_list_skip.h).
//
// Boxes (M68). A mesh's sphere reaches far past a long flat mesh of a street, so the job also tests the box around the
// mesh's vertices (mesh_boxes.h, engine/view_box.h) under the matrix they are drawn with, and a mesh that is wholly
// outside the view volume is answered as one whose sphere is: not visible. That matrix is the one the draw has on top
// of the stack when its parts are drawn (CBufferEntryList::DrawEntryRange sends it to the device): in DrawMode2's
// DrawMesh3 the object's product itself (IsMeshVisible's push of the node's translation is for its sphere test and is
// popped before anything is drawn), in DrawMesh4 the pushed one with the node's translation.
//
// The inputs. The job starts when a camera's draw passes start (CActMan::drawMany): then the matrix on top of the stack
// is the camera's view and g_stageRegions holds the camera's visible regions. They are copied into the job with the view
// volume's constants, and when the list is asked for they are compared bit for bit with the real ones; if anything
// differs, the game's own code runs. What else the job reads is the stage's data, which is fixed while the camera
// draws: the stage file's objects (written at load only), StageBin::models and each model's Progress (made and freed by
// StageBin::LoadModelSet, ReleaseGroup and the destructor, which the FileManager's readers and freers call from its
// exec step, never from a draw; each of the three still ends the job first). The job ends at the latest with the
// camera's draw passes (jet2_list_end), so nothing outside a draw runs beside it.
#pragma once

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../engine/matrix_ops.h"
#include "../engine/view_box.h"
#ifdef __ARM_NEON
#include "../engine/view_box_neon.h"
#endif
#include "../engine/view_volume.h"
#include "mesh_boxes.h"
#include "stage_list_glue.h"
#include "stage_list_known.h"

extern float g_viewVolume[4][2];   // the view volume the game tests spheres against (MUSASHI/DeviceLights.cpp)
extern float g_someMin;            // ... its near and far planes
extern float g_someMax;
extern UINT g_objectCount;         // parts drawn (JSRF/data_00231D40.cpp)

#define JET2_LIST_NO_ANSWERS 0xFFFFFFFFu

struct Jet2ListInputs {
    StageBin * stage;
    StageVisuals * visuals;
    StageModel * models;
    float view[16];          // the matrix on top of the stack
    DWORD visible[8];        // g_stageRegions.visible
    float volume[4][2];
    float near_plane, far_plane;
    int boxes;               // test the meshes' boxes too (M68): the switch as it was when the job started
};

// One object of the list, in the order ListSorted appends them (draws[index]).
struct Jet2ListEntry {
    float product[16];       // the view times the object's matrix
    StageObject * object;
    float depth;
    DWORD key;               // the radix sort's key
    ProgressMesh * meshes;   // the model's, with its flags and drawMode: what the answers were made of
    DWORD flags;
    UINT drawMode;
    UINT meshCount;
    UINT answers;            // the index of its first answer, or JET2_LIST_NO_ANSWERS
    UINT hidden;             // nothing of it would be drawn: DrawSorted may leave it out (stage_list_skip.h)
    UINT boxed;              // meshes of it that only their box hid
};

struct Jet2ListJob {
    Jet2ListInputs in;
    // what the job made
    Jet2ListEntry * entries;
    UINT * order;            // the entries in the list's order (nearest last: the keys descend)
    UINT * sorting;          // the radix passes' other half
    UINT capacity;
    Jet2MeshAnswer * answers;
    UINT answerCapacity;
    UINT answerCount;
    UINT count;
    float nearest;
    int overflow;            // more objects than there was room for: nothing may be used
    unsigned job_us;
    UINT hiddenObjects, meshesAsked, meshesHidden;
    // the static and transparent objects (types 0 and 3) with a model, in the walk's order; product and depth are not set
    Jet2ListEntry * statics;  // capacity of them
    UINT staticsMade;         // published: entries below this are written, and their answers (jet2_list_publish)
    UINT staticsDone;         // ... and no more come
    UINT staticMeshes, staticMeshesHidden, staticHidden;
    UINT boxedMeshes, boxedParts, boxlessMeshes;   // of the sorted and the static objects (M68, stage_list_glue.h)
};

static Jet2ListJob s_jet2Job;
static StageBin * s_jet2Stage;            // the stage of the last list: the next job's
static unsigned s_jet2Filter;             // the drawMany the last list was made in (its flagFilterAll)
static unsigned s_jet2Drawing;            // the drawMany that runs now
static int s_jet2Started;                 // a job is posted or done, and not yet thrown away
static int s_jet2Asked;                   // ... and ListSorted has looked at it
static const Jet2ListJob * s_jet2Usable;  // the job whose list this stage's draw may use
static const Jet2ListJob * s_jet2Drawn;   // ... and whose matrices DrawSorted is using
static const Jet2ListJob * s_jet2Static;  // the job whose statics the static draw that runs walks
static UINT s_jet2StaticAt;               // ... the next of them
static DWORD s_jet2StaticType;            // ... and the draw's object type
static const Jet2ListEntry * s_jet2StaticEntry;   // of the object being drawn
static Jet2ListNumbers s_jet2Numbers;
static unsigned long long s_jet2Reported;  // when the last line was written
static jet2::boxes::Table s_jet2Boxes;     // the loaded models' boxes (M68)

// ---- the boxes (M68), made and freed with the models ----

// Whether DrawMesh3 (JSRF/Mission/ProgressMeshDraw.cpp) ends the mesh's draw with a draw of its own, the one point of
// g_lpMusashi->buffer at (-1, -1, -1): it does when a part's material moves its texture (its specular colour's mode is
// 7). That point is no vertex of the mesh, so such a mesh keeps no box.
static int jet2_list_draws_point(const ProgressMesh * mesh) {
    const ProgressMeshPart * part = mesh->parts;
    for (UINT i = 0; part != NULL && i < mesh->partCount; i++, part++) {
        DWORD material[5];
        g_pMGameGLInterface->GetMaterialPart(part->texture, 0x20, material);
        const DWORD colour = material[1] & 0xFFFFFF;
        if (colour != 0xFFFFFF && colour != 0xFF0000 && ((material[1] >> 16) & 7) == 7) return 1;
    }
    return 0;
}

// A model has just been loaded (StageBin::LoadModelSet, after Progress::Create made mesh i from node i, and with its
// drawMode set): the boxes of its meshes. A mesh without one is drawn as before.
extern "C" void jet2_list_boxes_keep(void * progressPointer, const void * nodePointer) {
    const Progress * progress = (const Progress *)progressPointer;
    const ProgressNode * nodes = (const ProgressNode *)nodePointer;
    engine::Box * boxes = NULL;
    // with flags 2 or 0x40 the vertices go through vertex shaders, which may draw a position elsewhere
    if (progress->meshes != NULL && !(progress->flags & (0x02 | 0x40))) {
        boxes = (engine::Box *)malloc(progress->matrixCount * sizeof *boxes);   // without memory: no boxes
    }
    if (boxes != NULL) {
        for (UINT i = 0; i < progress->matrixCount; i++) {
            jet2::boxes::mesh_box(nodes[i].model, &boxes[i]);
            if (progress->drawMode == 2 && jet2_list_draws_point(&progress->meshes[i])) {
                memset(&boxes[i], 0, sizeof boxes[i]);
            }
        }
    }
    s_jet2Boxes.keep(progress, progress->meshes, progress->matrixCount, boxes);
}

// The model goes (StageBin::ReleaseGroup): one made later at its address finds no box of it.
extern "C" void jet2_list_boxes_forget(void * progress) { s_jet2Boxes.forget(progress); }

// ---- the job ----

// IsMeshVisible's test (JSRF/Mission/ProgressMeshDraw.cpp) of a mesh under the object's matrix: pushed holds rows 0 to
// 2 of product, and its row 3 is set here as SetTranslateTransformedCoord does it.
static BOOL jet2_list_mesh_visible(const Jet2ListInputs & in, const float * product, float * pushed, DWORD flags,
                                   const ProgressMesh * mesh) {
    if (flags & 0x08) {
        D3DVECTOR4 sphere;
        sphere.w = mesh->sphere.w;
        engine::matrix::translate_transformed_row(pushed, product, mesh->nodeMatrix.m);
        engine::matrix::transform_vertex(&sphere.x, pushed, &mesh->sphere.x);
        if (flags & 0x80) {
            float radius[3] = {0.0f, 0.0f, sphere.w};
            engine::matrix::transform_normal(radius, pushed, radius);
            sphere.w = sqrtf(radius[0] * radius[0] + radius[1] * radius[1] + radius[2] * radius[2]);   // vNorm
        }
        if (!engine::sphere_visibility(sphere, in.volume, in.near_plane, in.far_plane)) return FALSE;
    }
    return TRUE;
}

// DrawMesh4's tests (the same file): the mesh's sphere through the object's matrix alone, then each part's own sphere
// after the mesh's matrix.
static void jet2_list_mesh4(const Jet2ListInputs & in, const float * product, float * pushed, const ProgressMesh * mesh,
                            Jet2MeshAnswer * answer) {
    D3DVECTOR4 sphere = mesh->sphere;
    engine::matrix::transform_vertex(&sphere.x, product, &sphere.x);
    answer->visible = engine::sphere_visibility(sphere, in.volume, in.near_plane, in.far_plane) != 0;
    if (!answer->visible) return;
    engine::matrix::translate_transformed_row(pushed, product, mesh->nodeMatrix.m);   // the parts are drawn with it
    if (mesh->partCount > 64) return;
    const ProgressMeshPart * part = mesh->parts;
    for (UINT i = 0; i < mesh->partCount; i++, part++) {
        if (part->partSphere == NULL) continue;
        float centre[4];
        memcpy(centre, part->partSphere, sizeof centre);
        engine::matrix::transform_vertex(centre, pushed, centre);
        D3DVECTOR4 own;
        memcpy(&own, centre, sizeof own);
        if (engine::sphere_visibility(own, in.volume, in.near_plane, in.far_plane) != 0) {
            (i < 32 ? answer->parts_low : answer->parts_high) |= 1u << (i & 31);
        }
    }
    answer->parts_known = 1;
}

// The draws a seen mesh makes: one for each part, and in DrawMesh4 none for a part whose own sphere is not seen.
static UINT jet2_list_parts_drawn(UINT drawMode, const ProgressMesh * mesh, const Jet2MeshAnswer * answer) {
    if (drawMode != 6 || !answer->parts_known) return mesh->partCount;
    UINT drawn = 0;
    for (UINT i = 0; i < mesh->partCount; i++) drawn += mesh->parts[i].partSphere == NULL || jet2_known_part(answer, i);
    return drawn;
}

// A mesh whose sphere is seen: its box under drawn, the matrix its vertices are drawn with, may still be wholly outside.
static void jet2_list_box(Jet2ListJob & job, Jet2ListEntry & entry, const ProgressMesh * mesh, const engine::Box * box,
                          const float * drawn, Jet2MeshAnswer * answer) {
    if (box == NULL || box->centre[3] == 0.0f) {
        job.boxlessMeshes++;
        return;
    }
    const Jet2ListInputs & in = job.in;
#ifdef __ARM_NEON
    if (!engine::box_outside_neon(*box, drawn, in.volume, &in.near_plane, &in.far_plane)) return;
#else
    if (!engine::box_outside(*box, drawn, in.volume, in.near_plane, in.far_plane)) return;
#endif
    answer->visible = 0;
    answer->boxed = 1;
    entry.boxed++;
    job.boxedMeshes++;
    job.boxedParts += jet2_list_parts_drawn(entry.drawMode, mesh, answer);
}

// The answers of one object's meshes drawn under matrix, for the drawModes whose tests are made here. The stage's models
// have 2 or 6 (StageBin::LoadModelSet).
static void jet2_list_meshes(Jet2ListJob & job, Jet2ListEntry & entry, Progress * progress, const float * matrix) {
    entry.meshes = progress->meshes;
    entry.flags = progress->flags;
    entry.drawMode = progress->drawMode;
    entry.meshCount = progress->matrixCount;
    entry.answers = JET2_LIST_NO_ANSWERS;
    entry.hidden = 0;
    entry.boxed = 0;
    if (progress->entryList == NULL || (entry.drawMode != 2 && entry.drawMode != 6)) return;
    if (entry.meshCount > job.answerCapacity - job.answerCount) return;
    entry.answers = job.answerCount;
    job.answerCount += entry.meshCount;

    float pushed[16];
    engine::matrix::copy_matrix(pushed, matrix);   // PushMatrix
    const engine::Box * boxes = job.in.boxes ? s_jet2Boxes.find(progress, entry.meshes, entry.meshCount) : NULL;
    UINT asked = 0, seen = 0;
    for (UINT i = 0; i < entry.meshCount; i++) {
        const ProgressMesh * mesh = &entry.meshes[i];
        Jet2MeshAnswer * answer = &job.answers[entry.answers + i];
        memset(answer, 0, sizeof *answer);
        if (mesh->entry == NULL) continue;   // Progress::DrawMeshes does not draw it
        if (entry.drawMode == 2) {
            answer->visible = jet2_list_mesh_visible(job.in, matrix, pushed, entry.flags, mesh) != FALSE;
        } else {
            jet2_list_mesh4(job.in, matrix, pushed, mesh, answer);
        }
        answer->computed = 1;
        asked++;
        // Without flags 0x08 IsMeshVisible makes no test and the draw asks for no answer: the mesh is always drawn.
        if (job.in.boxes && answer->visible && (entry.drawMode == 6 || (entry.flags & 0x08))) {
            jet2_list_box(job, entry, mesh, boxes == NULL ? NULL : &boxes[i],
                          entry.drawMode == 2 ? matrix : pushed, answer);
        }
        seen += answer->visible;
    }
    job.meshesAsked += asked;
    job.meshesHidden += asked - seen;
    // No mesh of it draws, and it draws no flat meshes either (flags 0x10: Progress::DrawFlat, whatever is visible).
    entry.hidden = seen == 0 && (entry.flags & 0x10) == 0;
    if (entry.hidden) job.hiddenObjects++;
}

// StageBin::RadixPass four times over the indices: stable, the buckets taken from 255 down.
static void jet2_list_sort(Jet2ListJob & job) {
    UINT * from = job.order;
    UINT * to = job.sorting;
    for (UINT i = 0; i < job.count; i++) from[i] = i;
    for (UINT shift = 0; shift < 32; shift += 8) {
        UINT at[256];
        memset(at, 0, sizeof at);
        for (UINT i = 0; i < job.count; i++) at[(job.entries[i].key >> shift) & 0xFF]++;
        UINT sum = 0;
        for (int b = 255; b >= 0; b--) {
            const UINT here = at[b];
            at[b] = sum;
            sum += here;
        }
        for (UINT i = 0; i < job.count; i++) to[at[(job.entries[from[i]].key >> shift) & 0xFF]++] = from[i];
        UINT * swap = from;
        from = to;
        to = swap;
    }
    // four passes: the result is back in job.order
}

// The walks of StageBin::DrawStatic and DrawTransparent: the objects of type 0 and 3 with a model in the visible
// regions, drawn under the view.
static void jet2_list_statics(Jet2ListJob & job) {
    const Jet2ListInputs & in = job.in;
    UINT made = 0;
    for (UINT i = 0; i < in.visuals->count; i++) {
        if (!(in.visible[i >> 5] & (1 << (i & 0x1F)))) continue;
        const StageObjectGroup & group = ((const StageObjectGroup *)in.visuals->groups.p)[i];
        StageObject * objects = (StageObject *)group.objects.p;
        for (UINT k = 0; k < group.count; k++) {
            StageObject * object = &objects[k];
            __builtin_prefetch((const char *)object + 320);
            __builtin_prefetch((const char *)object + 384);
            if (object->type != 0 && object->type != 3) continue;
            Progress * progress = in.models[object->model].progress;
            if (progress == NULL) continue;
            Jet2ListEntry & entry = job.statics[made];
            entry.object = object;
            jet2_list_meshes(job, entry, progress, in.view);
            jet2_list_publish(&job.staticsMade, ++made);
        }
    }
    job.staticMeshes = job.meshesAsked;
    job.staticMeshesHidden = job.meshesHidden;
    job.staticHidden = job.hiddenObjects;
    job.meshesAsked = job.meshesHidden = job.hiddenObjects = 0;
}

// The walk of StageBin::ListSorted.
static void jet2_list_run(void * argument) {
    Jet2ListJob & job = *(Jet2ListJob *)argument;
    const unsigned long long from = jet2_list_now_us();
    const Jet2ListInputs & in = job.in;
    float nearest = 10000.0f;
    job.count = 0;
    job.answerCount = 0;
    job.hiddenObjects = job.meshesAsked = job.meshesHidden = 0;
    job.staticMeshes = job.staticMeshesHidden = job.staticHidden = 0;
    job.boxedMeshes = job.boxedParts = job.boxlessMeshes = 0;
    jet2_list_statics(job);
    jet2_list_publish(&job.staticsDone, 1);
    for (UINT i = 0; i < in.visuals->count; i++) {
        if (!(in.visible[i >> 5] & (1 << (i & 0x1F)))) continue;
        const StageObjectGroup & group = ((const StageObjectGroup *)in.visuals->groups.p)[i];
        StageObject * objects = (StageObject *)group.objects.p;
        for (UINT k = 0; k < group.count; k++) {
            StageObject * object = &objects[k];
            __builtin_prefetch((const char *)object + 320);   // the fourth object on, and the model of the second
            __builtin_prefetch((const char *)object + 384);
            if (k + 2 < group.count) __builtin_prefetch(&in.models[object[2].model]);
            if (object->type != 1 || in.models[object->model].progress == NULL) continue;
            if (job.count == job.capacity) {
                job.overflow = 1;
                return;
            }
            Jet2ListEntry & entry = job.entries[job.count];
            engine::matrix::multiply(entry.product, object->matrix, in.view);   // PushMatrix, MultiMatrix
            Progress * progress = in.models[object->model].progress;
            D3DVECTOR centre;
            engine::matrix::transform_vertex(&centre.x, entry.product, &progress->meshes->sphere.x);
            entry.object = object;
            entry.depth = centre.z;
            float back = centre.z + progress->meshes->sphere.w;
            if (centre.z >= 0.0f) {
                entry.key = *(DWORD *)&back | 0x80000000;
            } else {
                entry.key = -*(int *)&back;
            }
            nearest = fmin(nearest, centre.z);
            jet2_list_meshes(job, entry, progress, entry.product);
            job.count++;
        }
    }
    job.nearest = nearest;
    jet2_list_sort(job);
    job.job_us = (unsigned)(jet2_list_now_us() - from);
}

// ---- the game thread's side ----

static void jet2_list_wait_job(void) {
    if (!s_jet2Started) return;
    const unsigned long long from = jet2_list_now_us();
    jet2_list_wait();
    const unsigned waited = (unsigned)(jet2_list_now_us() - from);
    s_jet2Numbers.wait_us += waited;
    if (waited > s_jet2Numbers.wait_us_most) s_jet2Numbers.wait_us_most = waited;
}

// Room for every object of the stage and their meshes' answers. False without memory.
static int jet2_list_room(Jet2ListJob & job, const StageVisuals * visuals) {
    UINT objects = 0;
    for (UINT i = 0; i < visuals->count; i++) objects += ((const StageObjectGroup *)visuals->groups.p)[i].count;
    if (objects <= job.capacity && job.entries != NULL) return 1;
    free(job.entries);
    free(job.order);
    free(job.sorting);
    free(job.answers);
    free(job.statics);
    job.capacity = objects < 64 ? 64 : objects;
    job.answerCapacity = job.capacity * 8;
    job.entries = (Jet2ListEntry *)malloc(job.capacity * sizeof(Jet2ListEntry));
    job.order = (UINT *)malloc(job.capacity * sizeof(UINT));
    job.sorting = (UINT *)malloc(job.capacity * sizeof(UINT));
    job.answers = (Jet2MeshAnswer *)malloc(job.answerCapacity * sizeof(Jet2MeshAnswer));
    job.statics = (Jet2ListEntry *)malloc(job.capacity * sizeof(Jet2ListEntry));
    if (job.entries != NULL && job.order != NULL && job.sorting != NULL && job.answers != NULL && job.statics != NULL) {
        return 1;
    }
    job.capacity = 0;
    return 0;
}

// The camera's draw passes start (CActMan::drawMany).
extern "C" void jet2_list_begin(unsigned filter) {
    s_jet2Drawing = filter;
    s_jet2Usable = NULL;
    s_jet2Static = NULL;
    if (s_jet2Started) {   // (drawMany inside drawMany, which the game has not got)
        jet2_list_wait_job();
        s_jet2Started = 0;
    }
    if (s_jet2Stage == NULL || filter != s_jet2Filter) return;
    Jet2ListJob & job = s_jet2Job;
    Jet2ListInputs & in = job.in;
    in.stage = s_jet2Stage;
    in.visuals = s_jet2Stage->fileVisuals;
    in.models = s_jet2Stage->models;
    if (in.visuals == NULL || in.visuals->count > 256 || !jet2_list_room(job, in.visuals)) return;
    memcpy(in.view, GetCurrentMatrixPointer(), sizeof in.view);
    memcpy(in.visible, g_stageRegions.visible, sizeof in.visible);
    memcpy(in.volume, g_viewVolume, sizeof in.volume);
    in.near_plane = g_someMin;
    in.far_plane = g_someMax;
    in.boxes = jet2_list_boxes();
    job.overflow = 0;
    job.staticsMade = 0;
    job.staticsDone = 0;
    s_jet2Started = 1;
    s_jet2Asked = 0;
    jet2_list_post(jet2_list_run, &job);
}

// The camera's draw passes are over: the job must be, and a line of numbers is written every second.
extern "C" void jet2_list_end(void) {
    if (s_jet2Started) {
        jet2_list_wait_job();
        if (!s_jet2Asked) {   // the stage's list was not asked for: no job until it is again
            s_jet2Numbers.not_asked++;
            s_jet2Stage = NULL;
        }
        s_jet2Started = 0;
    }
    s_jet2Usable = NULL;
    s_jet2Static = NULL;
    if (!(jet2_list_counting() || jet2_list_checking())) return;
    const unsigned long long now = jet2_list_now_us();
    if (now - s_jet2Reported < 1000000) return;
    s_jet2Reported = now;
    jet2_list_report(&s_jet2Numbers);
    memset(&s_jet2Numbers, 0, sizeof s_jet2Numbers);
}

// The stage's models are about to change or go (StageBin's destructor, ReleaseGroup, LoadModelSet).
extern "C" void jet2_list_forget(void * stage) {
    if (s_jet2Started) {
        jet2_list_wait_job();
        s_jet2Started = 0;
    }
    s_jet2Usable = NULL;
    s_jet2Static = NULL;
    if (s_jet2Stage == stage) s_jet2Stage = NULL;
}

// ListSorted is asked for stage's list: the job, waited for, if it was made of what is there now, else null.
static const Jet2ListJob * jet2_list_job_for(StageBin * stage) {
    s_jet2Usable = NULL;
    s_jet2Stage = stage;
    s_jet2Filter = s_jet2Drawing;
    if (!s_jet2Started || s_jet2Asked) {
        s_jet2Numbers.not_started++;
        return NULL;
    }
    s_jet2Asked = 1;
    jet2_list_wait_job();
    const Jet2ListJob & job = s_jet2Job;
    const Jet2ListInputs & in = job.in;
    if (in.stage != stage || in.visuals != stage->fileVisuals || in.models != stage->models) {
        s_jet2Numbers.other_stage++;
    } else if (memcmp(in.view, GetCurrentMatrixPointer(), sizeof in.view) != 0) {
        s_jet2Numbers.other_matrix++;
    } else if (memcmp(in.visible, g_stageRegions.visible, sizeof in.visible) != 0) {
        s_jet2Numbers.other_regions++;
    } else if (memcmp(in.volume, g_viewVolume, sizeof in.volume) != 0 || memcmp(&in.near_plane, &g_someMin, 4) != 0 ||
               memcmp(&in.far_plane, &g_someMax, 4) != 0) {
        s_jet2Numbers.other_volume++;
    } else if (job.overflow) {
        s_jet2Numbers.too_many++;
    } else {
        s_jet2Usable = &job;
        s_jet2Numbers.lists++;
        s_jet2Numbers.objects += job.count;
        s_jet2Numbers.hidden_objects += job.hiddenObjects;
        s_jet2Numbers.meshes += job.meshesAsked;
        s_jet2Numbers.hidden_meshes += job.meshesHidden;
        s_jet2Numbers.static_objects += job.staticsMade;
        s_jet2Numbers.static_hidden += job.staticHidden;
        s_jet2Numbers.static_meshes += job.staticMeshes;
        s_jet2Numbers.static_hidden_meshes += job.staticMeshesHidden;
        s_jet2Numbers.box_hidden += job.boxedMeshes;
        s_jet2Numbers.box_parts += job.boxedParts;
        s_jet2Numbers.no_box += job.boxlessMeshes;
        s_jet2Numbers.job_us += job.job_us;
        if (job.job_us > s_jet2Numbers.job_us_most) s_jet2Numbers.job_us_most = job.job_us;
        return &job;
    }
    return NULL;
}

// ListSorted's list, made from the job's: true when taken (the caller returns *nearest); false when the game's walk is to
// run. Asked at every ListSorted, so the next job is made for the stage that was asked for.
static int jet2_list_take(StageBin * stage, float * nearest) {
    const Jet2ListJob * job = jet2_list_job_for(stage);
    if (job == NULL || jet2_list_checking()) return 0;
    for (UINT i = 0; i < job->count; i++) {   // as the walk appends them
        const Jet2ListEntry & entry = job->entries[i];
        StageDraw & draw = stage->draws[i];
        draw.object = entry.object;
        draw.depth = entry.depth;
        draw.key = entry.key;
    }
    StageDraw ** tail = &stage->drawList;     // as the four radix passes leave them
    for (UINT i = 0; i < job->count; i++) {
        StageDraw * draw = &stage->draws[job->order[i]];
        *tail = draw;
        tail = &draw->next;
    }
    *tail = NULL;
    stage->drawTail = tail;
    stage->drawCount = job->count;
    *nearest = job->nearest;
    return 1;
}

// The game's own list has been made: is the job's the same? (checking: else the job's list is taken where it is usable)
static void jet2_list_compare(StageBin * stage, float nearest) {
    const Jet2ListJob * job = s_jet2Usable;
    if (job == NULL || !jet2_list_checking()) return;
    int differ = job->count != stage->drawCount || memcmp(&job->nearest, &nearest, sizeof nearest) != 0;
    StageDraw * draw = stage->drawList;
    for (UINT i = 0; !differ && i < job->count; i++) {
        const UINT index = job->order[i];
        const Jet2ListEntry & entry = job->entries[index];
        differ = draw != &stage->draws[index] || draw->object != entry.object || draw->key != entry.key ||
                 memcmp(&draw->depth, &entry.depth, sizeof entry.depth) != 0;
        if (!differ) draw = draw->next;
    }
    if (!differ) differ = draw != NULL;
    s_jet2Numbers.differ_list += differ;
}

// ---- StageBin::DrawSorted (JSRF/Files/StageBin.cpp, stage_list_skip.h) ----

static int s_jet2MustHide;        // check: the object being drawn was said to draw nothing
static UINT s_jet2CountWas;       // ... and g_objectCount before it

// DrawSorted starts: its objects may take the job's work while the view and the view volume are still the job's.
extern "C" void jet2_list_draw_begin(void * stage) {
    s_jet2Drawn = NULL;
    s_jet2MustHide = 0;
    jet2_known_meshes.count = 0;
    const Jet2ListJob * job = s_jet2Usable;
    if (job == NULL || job->in.stage != stage) return;
    if (memcmp(job->in.view, GetCurrentMatrixPointer(), sizeof job->in.view) != 0 ||
        memcmp(job->in.volume, g_viewVolume, sizeof job->in.volume) != 0 ||
        memcmp(&job->in.near_plane, &g_someMin, 4) != 0 || memcmp(&job->in.far_plane, &g_someMax, 4) != 0) {
        return;
    }
    s_jet2Drawn = job;
}

// The job's entry for a draw of the list, or null: draws[] are in the job's order.
static const Jet2ListEntry * jet2_list_entry(const Jet2ListJob * job, const StageBin * stage, const StageDraw * draw) {
    if (job == NULL) return NULL;
    const UINT index = (UINT)(draw - stage->draws);
    if (index >= job->count || job->entries[index].object != draw->object) return NULL;
    return &job->entries[index];
}

// Whether the object's model is still the one the job looked at.
static int jet2_list_same_model(const Jet2ListEntry & entry, const Progress * progress) {
    return progress != NULL && progress->meshes == entry.meshes && progress->flags == entry.flags &&
           progress->drawMode == entry.drawMode && progress->matrixCount == entry.meshCount;
}

// The drawMode (2 or 6) of an object DrawSorted may leave out, as nothing of it would be drawn; 0: draw it.
extern "C" int jet2_list_hidden(void * stage, void * entryOfList) {
    if (jet2_list_checking()) return 0;
    StageBin * bin = (StageBin *)stage;
    const StageDraw * draw = (const StageDraw *)entryOfList;
    const Jet2ListEntry * entry = jet2_list_entry(s_jet2Drawn, bin, draw);
    if (entry == NULL || !entry->hidden || !jet2_list_same_model(*entry, bin->models[draw->object->model].progress)) {
        return 0;
    }
    s_jet2Numbers.skipped++;
    return (int)entry->drawMode;
}

// The job's answers about entry's meshes, for the draw of the object that follows.
static void jet2_list_know(const Jet2ListJob & job, const Jet2ListEntry & entry, const Progress * progress) {
    if (entry.answers == JET2_LIST_NO_ANSWERS || !jet2_list_same_model(entry, progress)) return;
    const int checking = jet2_list_checking();
    if (checking && entry.hidden && entry.boxed == 0) {   // (checking draws what only its box hid)
        s_jet2MustHide = 1;
        s_jet2CountWas = g_objectCount;
    }
    jet2_known_meshes.meshes = entry.meshes;
    jet2_known_meshes.count = entry.meshCount;
    jet2_known_meshes.flags = entry.flags;
    jet2_known_meshes.drawMode = entry.drawMode;
    jet2_known_meshes.answers = job.answers + entry.answers;
    jet2_known_meshes.check = checking;
}

// In the place of MultiMatrix(draw->object->matrix) after DrawSorted's PushMatrix: the job's product, and the job's
// answers about the object's meshes for the object's draw.
extern "C" void jet2_list_matrix(void * stage, void * entryOfList) {
    StageBin * bin = (StageBin *)stage;
    StageDraw * draw = (StageDraw *)entryOfList;
    const Jet2ListEntry * entry = jet2_list_entry(s_jet2Drawn, bin, draw);
    const int checking = jet2_list_checking();
    if (entry == NULL || checking) {
        MultiMatrix(draw->object->matrix);
        if (entry != NULL && checking) {
            s_jet2Numbers.differ_matrix += memcmp(GetCurrentMatrixPointer(), entry->product, sizeof entry->product) != 0;
        }
    } else {
        LoadMatrix((float *)entry->product);
    }
    if (entry != NULL) jet2_list_know(*s_jet2Drawn, *entry, bin->models[draw->object->model].progress);
}

// The object is drawn: its answers are no other draw's.
extern "C" void jet2_list_draw_done(void) {
    jet2_known_meshes.count = 0;
    if (s_jet2MustHide && g_objectCount != s_jet2CountWas) s_jet2Numbers.differ_hidden++;
    s_jet2MustHide = 0;
}

extern "C" void jet2_list_mesh_differs(void) { s_jet2Numbers.differ_mesh++; }

// ---- StageBin::DrawStatic and DrawTransparent (stage_list_skip.h) ----

// A static draw starts its walk of the objects of type: it may take the job's work when the job is of what is there now.
extern "C" void jet2_list_static_begin(void * stagePointer, unsigned type) {
    StageBin * stage = (StageBin *)stagePointer;
    const Jet2ListJob & job = s_jet2Job;
    const Jet2ListInputs & in = job.in;
    s_jet2Static = NULL;
    s_jet2StaticEntry = NULL;
    s_jet2MustHide = 0;
    jet2_known_meshes.count = 0;
    if (!s_jet2Started) return;
    if (in.stage != stage || in.visuals != stage->fileVisuals || in.models != stage->models ||
        memcmp(in.view, GetCurrentMatrixPointer(), sizeof in.view) != 0 ||
        memcmp(in.visible, g_stageRegions.visible, sizeof in.visible) != 0 ||
        memcmp(in.volume, g_viewVolume, sizeof in.volume) != 0 || memcmp(&in.near_plane, &g_someMin, 4) != 0 ||
        memcmp(&in.far_plane, &g_someMax, 4) != 0) {
        s_jet2Numbers.static_other++;
        return;
    }
    s_jet2Static = &job;
    s_jet2StaticAt = 0;
    s_jet2StaticType = type;
}

#ifndef JET2_LIST_STATIC_PATIENCE_US   // (the tests set it, so that no schedule of theirs decides a result)
#define JET2_LIST_STATIC_PATIENCE_US 100
#endif

// Whether the job has made static entry index. The draw waits a little for it: a job's thread that is held up is not
// slept for, as the rest of the job is far more than the draw's own tests.
static int jet2_list_static_made(const Jet2ListJob & job, UINT index) {
    if (index < jet2_list_published(&job.staticsMade)) return 1;
    const unsigned long long from = jet2_list_now_us();
    unsigned long long now = from;
    int gave_up = 0;
    while (!jet2_list_published(&job.staticsDone) &&
           index >= jet2_list_published(&job.staticsMade)) {
        now = jet2_list_now_us();
        if (now - from > JET2_LIST_STATIC_PATIENCE_US) {
            gave_up = 1;
            break;
        }
    }
    s_jet2Numbers.wait_us += (unsigned)(now - from);
    const int made = index < jet2_list_published(&job.staticsMade);
    s_jet2Numbers.static_late += gave_up && !made;
    return made;
}

// The job's entry for object: the draw's objects come in the job's order, with the other type's between them.
static const Jet2ListEntry * jet2_list_static_entry(const Jet2ListJob & job, const StageObject * object) {
    while (jet2_list_static_made(job, s_jet2StaticAt)) {
        const Jet2ListEntry * entry = &job.statics[s_jet2StaticAt++];
        if (entry->object == object) return entry;
        if ((DWORD)entry->object->type == s_jet2StaticType) return NULL;   // not the job's walk
    }
    return NULL;
}

// The drawMode (2 or 6) of a static or transparent object the draw may leave out; 0: draw it. Asked once for each such
// object, before jet2_list_static_known.
extern "C" int jet2_list_static_hidden(void * stagePointer, void * objectPointer) {
    StageBin * stage = (StageBin *)stagePointer;
    const StageObject * object = (const StageObject *)objectPointer;
    s_jet2StaticEntry = NULL;
    if (s_jet2Static == NULL) return 0;
    const Progress * progress = stage->models[object->model].progress;
    if (progress == NULL) return 0;
    s_jet2StaticEntry = jet2_list_static_entry(*s_jet2Static, object);
    if (s_jet2StaticEntry == NULL) {
        s_jet2Static = NULL;
        return 0;
    }
    if (jet2_list_checking() || !s_jet2StaticEntry->hidden || !jet2_list_same_model(*s_jet2StaticEntry, progress)) {
        return 0;
    }
    s_jet2Numbers.static_skipped++;
    return (int)s_jet2StaticEntry->drawMode;
}

// The object is drawn next: the job's answers about its meshes.
extern "C" void jet2_list_static_known(void * stagePointer, void * objectPointer) {
    StageBin * stage = (StageBin *)stagePointer;
    const StageObject * object = (const StageObject *)objectPointer;
    if (s_jet2StaticEntry == NULL) return;
    jet2_list_know(*s_jet2Static, *s_jet2StaticEntry, stage->models[object->model].progress);
}
