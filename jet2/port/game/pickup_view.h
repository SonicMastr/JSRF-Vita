// jet2/port/game: a pickup's view test before its matrix (object_patches.py, PickupList::DrawListDefault).
//
// The game draws a pickup so: PushMatrix, SetTranslateTransformedCoord(position), Scale(s, s, s), then
// CActBase::GetFadeInView, and only if that says TRUE anything is written or drawn. GetFadeInView reads the origin of
// the current matrix, TransformVertex(&v, NULL), which is row 3: Scale changes rows 0 to 2 alone, and row 3 is what
// SetTranslateTransformedCoord wrote there, the position through the matrix below, the same sums as TransformVertex
// makes of it (engine/MatrixStack.cpp: both are transform_point). So the answer is known before the push, from the
// matrix below, by the engine's own transform and the game's own test on the same values, and a pickup that is too far
// or out of view needs no push, translation, scale or pop: they change nothing that stays (the stack above its top is
// written by each PushMatrix before it is read).
//
// The includer declares D3DVECTOR4, TransformVertex, DrawScale and g_pMGameGLInterface.
#pragma once

// Whether GetFadeInView would say TRUE for a pickup at `position`: its two tests, in its order.
__attribute__((always_inline)) inline bool jet2_pickup_in_view(float * position) {
    D3DVECTOR4 v = { 0.0f, 0.0f, 0.0f, 5.0f };   // the radius GetFadeInView gives it
    TransformVertex(&v.x, position);
    return !(v.z > 500.0f * DrawScale()) && g_pMGameGLInterface->SphereVisibility(&v);
}
