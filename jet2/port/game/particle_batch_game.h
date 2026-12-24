// jet2/port/game: M52 step 1, a particle system's one draw in the game (particle_batch.h has the vertices). Included by
// the patched JSRF/Effect/CParticleSystem.cpp after its headers (particle_batch_patches.py).
//
// DrawKind3 draws a particle's mesh with Progress::Draw, which for draw mode 4 is DrawMode3 (Mission/Progress.cpp):
// the mesh's matrix is the current one (Animate with no motion), its alpha the particle's, and each part is drawn by the
// progress program of the mesh's format. For a system whose mesh has one node and one part of two triangles,
// Jet2ParticleSystem takes that draw's place: it keeps each particle's matrix and alpha and draws them together, with
// the state DrawMode3 sets, set once. Every other system takes the game's path. The mesh's outside test (flags & 8) is
// off in DrawKind3, so no particle is left out.
#pragma once

#include "bone_palette.h"
#include "particle_batch.h"

extern "C" int jet2_m52_batch_on(void);                                          // particle_batch_vita.cpp
extern "C" int jet2_batch_banked(const uint32_t * program, uint32_t attributes);
extern "C" void jet2_batch_refused(unsigned why);   // logs each reason once, for a device run

extern DWORD g_progressLayouts[];
extern DWORD g_progressProgram04[], g_progressProgram14[], g_progressProgram24[], g_progressProgram34[];
extern float g_colourShaderConstants[4];
extern BOOL g_lighting;
extern int g_texIndexPerStage[4];
extern DWORD g_textureOps[4];
extern UINT g_objectCount;
extern "C" const void * const _ZTV8Progress[];   // Progress's vtable: a class that draws itself another way is not one

// The progress program of draw mode 4 with its colour from v5, made once a row of g_progressLayouts; NULL when it
// cannot be (the bank lacks it, say).
inline CVertexShader * jet2_particle_shader(unsigned row) {
	static CVertexShader * shaders[4];
	static bool tried[4];
	if (tried[row]) return shaders[row];
	tried[row] = true;
	DWORD * const programs[4] = {g_progressProgram04, g_progressProgram14, g_progressProgram24, g_progressProgram34};
	const jet2::particle::Format * format = jet2::particle::format_of(g_progressLayouts[row]);
	static uint32_t words[4][1 + 4 * 64];
	if (format == NULL || !jet2::particle::colour_from_vertex(reinterpret_cast<const uint32_t *>(programs[row]),
	                                                          words[row], 1 + 4 * 64))
		return NULL;
	if (!jet2_batch_banked(words[row], format->attributes)) return NULL;
	CVertexShader * shader = NULL;
	if (g_pMGameGLInterface->CreateVertexShader(reinterpret_cast<size_t>(format->declaration),
	                                            reinterpret_cast<DWORD *>(words[row]), 1, &shader) < 0)
		return NULL;
	shader->vertexSize = format->stride;   // what SelectShader leaves in the graphics object, as the mesh's own
	return shaders[row] = shader;
}

// One system's particles. The constructor decides for the system; add() takes a particle where the game would draw it.
class Jet2ParticleSystem {
public:
	Jet2ParticleSystem(Progress * mesh, bool frames, bool counting) : mesh_(NULL) { take(mesh, frames, counting); }

	~Jet2ParticleSystem() { flush(); }

	// Inside the particle's PushMatrix, after its transforms, with its alpha in the mesh. False: draw it the game's way.
	bool add() {
		if (mesh_ == NULL) return false;
		StoreMatrix(mesh_->matrices[0].m);   // Progress::Animate with no motion, one node
		matrices()[quads().count()] = mesh_->matrices[0];
		if (mesh_->alphaOverride >= 0.0f) diffuse_[3] = mesh_->alphaOverride;
		quads().add(diffuse_[3]);
		if (quads().full()) flush();
		return true;
	}

private:
	// Whether the system is one the batch takes, and then the mesh's corners in the batch; mesh_ is set only then.
	void take(Progress * mesh, bool frames, bool counting) {
		if (counting || frames || mesh == NULL || !jet2_m52_batch_on()) return;
		if (*reinterpret_cast<const void * const * const *>(mesh) != _ZTV8Progress + 2) return jet2_batch_refused(1);
		if (mesh->drawMode != 4 || mesh->entryList == NULL || mesh->matrixCount != 1 || (mesh->flags & 0x10) ||
		    mesh->shaderIndex >= 4 || mesh->drawEntryRange != &Progress::DrawEntryPrimitives)
			return jet2_batch_refused(2);
		ProgressMesh * second = mesh->secondMesh;
		if (second == NULL || second->partCount != 1 || second->entry == NULL || (second->entry->flags & 1) ||
		    second->parts->triangles != 2)
			return jet2_batch_refused(3);
		CVertexBuffer * buffer = second->entry->buffer;
		const jet2::particle::Format * format = jet2::particle::format_of(g_progressLayouts[mesh->shaderIndex]);
		if (buffer == NULL || buffer->vertexBuffer == NULL || buffer->indexBuffer == NULL || format == NULL ||
		    buffer->vertexSize != format->stride)
			return jet2_batch_refused(4);
		shader_ = jet2_particle_shader(mesh->shaderIndex);
		if (shader_ == NULL) return jet2_batch_refused(5);
		DWORD material;
		g_pMGameGLInterface->GetMaterialPart(second->parts->texture, 1, &material);
		diffuse_[0] = (float)((material >> 16) & 0xFF) * (1.0f / 255.0f);
		diffuse_[1] = (float)((material >> 8) & 0xFF) * (1.0f / 255.0f);
		diffuse_[2] = (float)(material & 0xFF) * (1.0f / 255.0f);
		diffuse_[3] = (float)(material >> 24) * (1.0f / 255.0f);
		const uint8_t * vertices = reinterpret_cast<const uint8_t *>(buffer->vertexBuffer->Data);
		const WORD * indices = reinterpret_cast<const WORD *>(buffer->indexBuffer->Data) + second->parts->firstIndex;
		if (!quads().begin(*format, vertices, reinterpret_cast<const uint16_t *>(indices), diffuse_[0], diffuse_[1],
		                   diffuse_[2]))
			return jet2_batch_refused(6);
		mesh_ = mesh;
	}

	static jet2::particle::Quads & quads() {
		static jet2::particle::Quads all;
		return all;
	}
	static ProgressMatrix * matrices() {
		alignas(16) static ProgressMatrix all[jet2::particle::kMatrixSlots];
		return all;
	}
	static void texture(int stage, int index) {
		if (g_texIndexPerStage[stage] != index) {
			g_texIndexPerStage[stage] = index;
			g_pMGameGLInterface->setTextureByIndex(stage, index);
		}
	}

	// DrawMode3's calls in its order, once for the particles kept.
	void flush() {
		if (mesh_ == NULL || quads().count() == 0) return;
		const unsigned count = quads().count();
		ProgressMeshPart * part = mesh_->secondMesh->parts;
		CVertexBuffer * buffer = mesh_->secondMesh->entry->buffer;
		if (g_lighting != FALSE) {
			g_lighting = FALSE;
			g_pMGameGLInterface->setLighting(FALSE);
		}
		PushMatrix();
		LoadMatrix(matrices()[count - 1].m);   // the current matrix of the last particle's draw
		g_pMGameGLInterface->SetAddressMode(1, FALSE);
		if (g_textureOps[1] != mesh_->stage1Operation) {
			g_textureOps[1] = mesh_->stage1Operation;
			g_pMGameGLInterface->setTextureOps(1, mesh_->stage1Operation);
		}
		texture(1, g_textureSlots.getTexIndex(mesh_->stage1Key));
		if (shader_->SelectShader() >= 0) {
			float colour[4];
			memcpy(colour, &mesh_->stage1Colour, sizeof colour);
			colour[3] += mesh_->stage1AlphaOffset;
			shader_->SetShaderConstant(0, g_colourShaderConstants, 1);
			shader_->SetShaderConstant(2, colour, 1);
			shader_->SetShaderConstant(6, NULL, 0x30);
			shader_->SetShaderConstant(7, NULL, 3);
			PushMatrix();
			jet2_bone_constants(matrices(), count);
			PopMatrix();
			shader_->SetShaderConstant(1, diffuse_, 1);   // unread by this program; left as the last particle's
			texture(0, mesh_->GetPartTexture(part->partTextureIndex));
			g_pMGameGLInterface->setTransform(6, (D3DMATRIX *)-1);   // DrawEntryRange's
			D3DDevice_DrawVerticesUP(D3DPT_TRIANGLELIST, quads().vertex_count(), quads().data(), quads().stride());
			// the streams the game's draw of the mesh leaves
			D3DDevice_SetStreamSource(0, buffer->vertexBuffer, buffer->vertexSize);
			D3DDevice_SetIndices(buffer->indexBuffer, 0);
			g_perfCounters->frameTriangleCnt += 2 * count;
			g_perfCounters->drawCallCount++;
			g_objectCount += count;
			shader_->ClearShaderHandle();
		}
		g_pMGameGLInterface->SetAddressMode(1, TRUE);
		texture(1, -1);
		PopMatrix();
		quads().clear();
	}

	Progress * mesh_;
	CVertexShader * shader_ = NULL;
	float diffuse_[4];
};
