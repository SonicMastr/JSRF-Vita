// jet2/port/game: M73, the pickups' draw (pickup_repeat.h says which are played again). Included by the patched
// JSRF/Player/CPlayer.cpp after its headers: MMatrix, CVertexBuffer, Progress, ProgressMeshDraw and KeyframeAnimation
// (pickup_repeat_patches.py).
//
// PickupList::DrawListDefault draws each pickup with Progress::Draw, which for draw mode 0 is DrawMode0 (mesh function
// 1) and for 2 DrawMode2 (mesh function 3): a walk of the model's nodes that calls the mesh function for each mesh, at
// the node's matrix. jet2_pickup_walk() is that walk with a function that only notes the mesh and the matrix, so that
// the port can tell before a draw whether it makes the same calls as the one before. The spray cans also have outlines
// (flags 0x10), which DrawFlat draws after the meshes: they are noted too.
#pragma once

#include <string.h>

#include "pickup_repeat_glue.h"

extern UINT g_objectCount;
extern "C" const void * const _ZTV8Progress[];   // Progress's vtable: a class that draws itself another way is not one

static Jet2PickupObject jet2_pickup_object;

// The place for the matrix that the next noted draw is made at, or null when there are more than are kept.
static float * jet2_pickup_next(const void * drawn) {
	const uint32_t i = jet2_pickup_object.meshes++;
	if (i >= JET2_PICKUP_MESHES) return 0;
	jet2_pickup_object.mesh[i] = drawn;
	return jet2_pickup_object.world[i];
}

// In the mesh function's place: the mesh it would draw and its matrix, which is the current one. IsMeshVisible() is the
// test mesh functions 1 and 3 make, and a mesh of no part draws nothing.
static void jet2_pickup_note(Progress * progress, ProgressMesh * mesh) {
	if (!IsMeshVisible(progress->flags, mesh) || mesh->partCount == 0) return;
	float * world = jet2_pickup_next(mesh);
	if (world != 0) StoreMatrix(world);
}

// What Progress::DrawFlat draws after the meshes: the outline of every mesh that has one, seen or not, at the matrix
// the walk left in the model, moved by the model's height.
static void jet2_pickup_note_outlines(const Progress * model) {
	for (UINT i = 0; i < model->matrixCount; i++) {
		if (model->meshes[i].colouredEntry == 0) continue;
		float * world = jet2_pickup_next(model->meshes[i].colouredEntry);
		if (world == 0) continue;
		memcpy(world, model->matrices[i].m, 16 * sizeof world[0]);
		world[14] += model->height;
	}
}

// What DrawMode0 and DrawMode2 do around their mesh function, with jet2_pickup_note in its place; the matrices the walk
// keeps in the model are stored as the draw stores them.
static void jet2_pickup_walk(Progress * model, Motion * anim, float frame) {
	const int kind = model->drawMode == 0 ? 1 : 3;
	void (* const draw)(Progress *, ProgressMesh *) = g_meshDrawFuncs[kind];
	g_meshDrawFuncs[kind] = &jet2_pickup_note;
	PushMatrix();
	if (anim == 0) {
		model->DrawMeshes(model->meshes, kind);
		StoreMatrix(model->matrices[0].m);
		for (UINT i = 1; i < model->matrixCount; i++) model->matrices[i] = model->matrices[0];
	} else {
		DrawAnimated(model, model->meshes, anim, frame, kind);
	}
	PopMatrix();
	g_meshDrawFuncs[kind] = draw;
	if (model->flags & 0x10) jet2_pickup_note_outlines(model);
}

// A model this takes: a plain Progress drawn by mode 0 or 2, without the vertex shader (0x40).
static bool jet2_pickup_takes(const Progress * model) {
	return model != 0 && *reinterpret_cast<const void * const * const *>(model) == _ZTV8Progress + 2 &&
	       model->entryList != 0 && (model->drawMode == 0 || model->drawMode == 2) && !(model->flags & 0x40);
}

static int jet2_pickup_list;   // whether the list being drawn goes this way

// Before the list's loop.
static void jet2_pickup_begin() {
	jet2_pickup_list = jet2_pickup_list_begin();
}

// In Progress::Draw's place, inside the pickup's PushMatrix, with its light in the model.
static void jet2_pickup_draw(Progress * model, Motion * anim, float frame) {
	if (!jet2_pickup_list) {
		model->Draw(anim, frame);
		return;
	}
	if (!jet2_pickup_takes(model)) {
		jet2_pickup_other();
		model->Draw(anim, frame);
		return;
	}
	Jet2PickupObject & object = jet2_pickup_object;
	object.model = model;
	object.motion = anim;
	memcpy(&object.light, &model->stage1AlphaOffset, sizeof object.light);
	object.meshes = 0;
	jet2_pickup_walk(model, anim, frame);
	Jet2PickupCounts counts = {0, 0, 0};
	const int plan = jet2_pickup_plan(&object, &counts);
	if (plan == JET2_PICKUP_REPEATED) {
		g_perfCounters->frameTriangleCnt += counts.triangles;
		g_perfCounters->drawCallCount += counts.draws;
		g_objectCount += counts.objects;
		return;
	}
	if (plan == JET2_PICKUP_DRAW) {
		model->Draw(anim, frame);
		return;
	}
	const Jet2PickupCounts before = {g_perfCounters->frameTriangleCnt, g_perfCounters->drawCallCount, g_objectCount};
	model->Draw(anim, frame);
	const Jet2PickupCounts made = {g_perfCounters->frameTriangleCnt - before.triangles,
	                               g_perfCounters->drawCallCount - before.draws, g_objectCount - before.objects};
	jet2_pickup_drawn(plan, &object, &made);
}
