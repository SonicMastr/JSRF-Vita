// M52 step 0: the game's side of the count of the particle meshes (profile/m52_count.h). Included in
// CParticleSystem.cpp after the game's own declarations, which it uses (particle_count_patches.py).
#pragma once

#include "../profile/m52_count.h"
#include "../profile/m52_shape.h"

// Whether no drawn node of the mesh is in the view at the current matrix (the particle's), by the test IsMeshVisible
// makes for a mesh, with the largest of the three axes' scales. The node's matrix is the model's own, not the
// animation's.
template <class Progress, class Gl>
inline bool jet2_m52_outside(Progress & progress, Gl * gl) {
    const bool skinned = progress.drawMode >= 3 && progress.drawMode <= 5;
    auto * mesh = skinned ? progress.secondMesh : progress.meshes;
    const UINT count = skinned ? 1 : progress.matrixCount;
    for (UINT i = 0; mesh != NULL && i < count; i++, mesh++) {
        if (!mesh->entry) continue;
        D3DVECTOR4 sphere;
        PushMatrix();
        SetTranslateTransformedCoord(mesh->nodeMatrix.m);
        TransformVertex(&sphere.x, &mesh->sphere.x);
        float radius = 0.0f;
        for (int axis = 0; axis < 3; axis++) {
            D3DVECTOR side = {0.0f, 0.0f, 0.0f};
            (&side.x)[axis] = mesh->sphere.w;
            TransformNormal(&side.x, &side.x);
            const float length = vNorm(&side);
            if (length > radius) radius = length;
        }
        sphere.w = radius;
        PopMatrix();
        if (gl->SphereVisibility(&sphere) != 0) return false;
    }
    return true;
}

// Around one particle's mesh->Draw.
struct Jet2M52Particle {
    bool outside;
    uint32_t draws;
};

template <class Progress, class Gl>
inline Jet2M52Particle jet2_m52_particle_begins(Progress & progress, Gl * gl) {
    Jet2M52Particle particle = {false, 0};
    if (jet2_m52_on) {
        particle.outside = jet2_m52_outside(progress, gl);
        particle.draws = jet2_m52_draws();
    }
    return particle;
}

inline void jet2_m52_particle_ends(const Jet2M52Particle & particle, BOOL lit) {
    if (jet2_m52_on) jet2_m52_mesh_particle(particle.outside, lit != 0, jet2_m52_draws() - particle.draws);
}
