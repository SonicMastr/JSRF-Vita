// What the stage's list job (stage_list.h) worked out about the meshes of the sorted object being drawn, asked by the
// mesh functions in the place of their frustum tests (IsMeshVisible, DrawMesh4). StageBin::DrawSorted sets it around
// each object's Progress::Draw, and nobody else does, so every other caller tests as before (M35).
#pragma once

#include <stdint.h>

// One mesh of the object.
struct Jet2MeshAnswer {
    unsigned char visible;      // whether the mesh is to be drawn: its sphere test's answer, but 0 when boxed
    unsigned char parts_known;  // DrawMesh4: parts_low and parts_high hold the parts' answers
    unsigned char computed;     // the job asked about this mesh (it asks about those Progress::DrawMeshes draws)
    unsigned char boxed;        // the sphere is seen and the box around the vertices is outside the view (M68):
                                // the game's own test would say visible, so checking leaves this mesh out
    unsigned int parts_low;     // bit i: part i with a sphere of its own is visible
    unsigned int parts_high;    // parts 32 to 63
};

struct Jet2KnownMeshes {
    const void * meshes;        // the Progress's mesh array the answers are for
    unsigned int count;         // 0: nothing is known
    unsigned int flags;         // Progress::flags the answers were made with
    unsigned int drawMode;      // 2: IsMeshVisible's answers; 6: DrawMesh4's
    const Jet2MeshAnswer * answers;
    int check;                  // JET2_M35_CHECK: the caller tests anyway and reports an answer that differs
};

extern "C" Jet2KnownMeshes jet2_known_meshes;   // stage_list_glue.cpp
extern "C" void jet2_list_mesh_differs(void);   // check: an answer was not the game's (counted, stage_list.h)

// Whether part i (below 64) is visible, when the mesh's parts_known holds.
inline unsigned jet2_known_part(const Jet2MeshAnswer * answer, unsigned i) {
    return ((i < 32 ? answer->parts_low : answer->parts_high) >> (i & 31)) & 1;
}

// The answer for mesh, or null: mesh is not one of the object's, or the answers were made for another test.
template <class Mesh>
inline const Jet2MeshAnswer * jet2_known_mesh(const Mesh * mesh, unsigned drawMode) {
    const Jet2KnownMeshes & known = jet2_known_meshes;
    if (known.count == 0 || known.drawMode != drawMode) return 0;
    const uintptr_t bytes = reinterpret_cast<uintptr_t>(mesh) - reinterpret_cast<uintptr_t>(known.meshes);
    if (bytes >= known.count * sizeof(Mesh)) return 0;   // (a mesh before the array wraps to a large number)
    const Jet2MeshAnswer * answer = &known.answers[bytes / sizeof(Mesh)];
    return answer->computed ? answer : 0;
}
