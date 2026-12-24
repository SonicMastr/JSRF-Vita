"""Changes of the game's C++ for speed, the one that cross-unit inlining needs (config.PATCH_LISTS), and what late
ticks need (jet2/port/device/late_ticks.h). The NEON routines the edits call are jet2/port/engine/GameLoops.cpp's, from
the earlier Vita build (claude/wt-jet2 6dd4a6d9)."""
import re
from pathlib import Path


def host_edits():
    return []


# The four lines of CActMan::IdleSub that build and commit the gamma ramp, every tick.
GAMMA_RAMP = ('\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_R), GSF(G_LUMINANCE_R), CHANNEL_R);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_G), GSF(G_LUMINANCE_G), CHANNEL_G);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_B), GSF(G_LUMINANCE_B), CHANNEL_B);\n'
              '\t\tg_graphicsCOMChild->commitGammaRamp();\n')

GAME_EDITS = [
    # The title's menu had a line of Jet2's in its bottom left corner, "Y  Settings", which the disc's has not. The
    # button still opens the settings; DrawMenuScreen draws them while they are open.
    ('JSRF/Menu/CTitleScreen.cpp',
     '\tPauseSettingsOverlay();   // the hint, while the settings are closed\n', '', 1,
     "no hint of the settings' button on the title"),

    # CActMan::IdleSub waits for the next blank with `while (getVblankCount() == this->m_dwFrameCount_MAYBE) {}`. The
    # getter is in another unit: once ThinLTO inlines it, the count is loaded once, C++ lets the empty loop be assumed
    # to end, and the wait is gone (build/check_waits.py finds such waits). The volatile load keeps every turn reading
    # the count the vblank callback writes.
    ('MUSASHI/LinearCurve.cpp',
     'UINT __cdecl getVblankCount() {\n\treturn g_vblankCount;\n}',
     'UINT __cdecl getVblankCount() {\n\treturn *(volatile UINT *)&g_vblankCount;   /* polled by a wait loop */\n}', 1,
     'a wait loop polls it'),

    # The transposed copy copied sixteen floats one by one through `this` (which `out` may alias, so each pointer was
    # read again) and then swapped six pairs.
    ('MUSASHI/GraphicsInitialize.cpp',
     'void CMGameGL::GetTransposedCurrentMatrix(float * out) {\n'
     + ''.join(f'\tout[{i}] = (*this->m_lplpMMatrixCurrentMatrix)[{i}];\n' for i in range(16))
     + '\ttranspose((D3DMATRIX *)out);\n}',
     'void jet2_transposed_copy(float * out, const float * in);\n'
     'void CMGameGL::GetTransposedCurrentMatrix(float * out) {\n'
     '\tjet2_transposed_copy(out, *this->m_lplpMMatrixCurrentMatrix);\n}', 1,
     'the transposed copy as one NEON routine'),

    # The boost's ripple is a quad whose texture coordinates move. Its list entry was freed and made again in every frame:
    # two buffers let go and two made, which the device thread has to have played everything for. The buffer's layout is
    # the mesh's, so making an entry copies these same bytes.
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\tthis->quadList->FreeEntry(this->quadEntry);\n\t\t\tif (this->boostAlpha > 0x3C) {\n',
     '\t\t\tif (this->boostAlpha > 0x3C) {\n', 1, "the boost's quad keeps its buffers"),
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\tthis->quadEntry = this->quadList->MakeEntryFromMesh(0x202, &this->quadMesh, 0);\n',
     '\t\t\t{   // [jet2/port/game] the new vertices into the same buffer\n'
     '\t\t\t\tBYTE * quadData = NULL;\n'
     '\t\t\t\tif (this->quadEntry != NULL && this->quadList->LockVertices(this->quadEntry, &quadData, NULL, NULL) >= 0) {\n'
     '\t\t\t\t\tmemcpy(quadData, g_boostQuadVertices, sizeof(BoostQuadVertex) * 4);\n'
     '\t\t\t\t\tthis->quadList->UnlockVertices(this->quadEntry);\n'
     '\t\t\t\t}\n'
     '\t\t\t}\n', 1, 'and is written in place'),

    # The boost lays two quads over the screen, the ripple and the scene's picture blended over it: each pixel shaded
    # twice, the second time blended. In one view of the whole screen, and where the state allows it
    # (device/boost_picture.h), one draw makes both, asked where the first is due and drawn where the second is.
    ('JSRF/Event/PlayerCameraModes.cpp',
     'extern "C" void HostShrinkScene(void * from, void * to);   // host/device.cpp\n',
     'extern "C" void HostShrinkScene(void * from, void * to);   // host/device.cpp\n'
     'extern "C" int HostBoostCheck(void);   // [jet2/port/game] jet2/port/calls/entry_points.cpp\n'
     'extern "C" void HostBoostPicture(void * bump, void * ghost, void * scene, float fade, DWORD alpha,\n'
     '                                 const float * matrix, float depth, DWORD address);\n', 1,
     'the port draws the boost in one'),
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\tif (g_lpMusashi->pixelShaders[9]->SelectPixelShader() >= 0) {\n',
     '\t\t\tint oneBoost = -1;   // [jet2/port/game] the bump map\'s address modes, when one draw makes both quads\n'
     '\t\t\tif (g_lpMusashi->pixelShaders[9]->SelectPixelShader() >= 0) {\n', 1, 'whether it does'),
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\t\tif (this->boostFrame != 1) {\n\t\t\t\t\tthis->quadList->DrawBufferEntry(this->quadEntry);\n'
     '\t\t\t\t}\n',
     '\t\t\t\tif (this->boostFrame != 1) {\n'
     '\t\t\t\t\tif (this->m_Viewport.x1 == 0 && this->m_Viewport.y1 == 0 && this->m_Viewport.x2 == 640 &&\n'
     '\t\t\t\t\t    this->m_Viewport.y2 == 480) {   // [jet2/port/game]\n'
     '\t\t\t\t\t\toneBoost = HostBoostCheck();\n'
     '\t\t\t\t\t}\n'
     '\t\t\t\t\tif (oneBoost >= 0) {\n'
     '\t\t\t\t\t\tg_pMGameGLInterface->setTransform(6, (D3DMATRIX *)-1);   // as DrawBufferEntry leaves it\n'
     '\t\t\t\t\t} else {\n'
     '\t\t\t\t\t\tthis->quadList->DrawBufferEntry(this->quadEntry);\n'
     '\t\t\t\t\t}\n'
     '\t\t\t\t}\n', 1, 'the first quad is drawn with the second'),
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\tthis->quadDrawer_MAYBE->DrawQuad(g_boostBlendVertices, 0);\n',
     '\t\t\tif (oneBoost >= 0) {   // [jet2/port/game] both, and the stream and shader DrawQuad would have left\n'
     '\t\t\t\tHostBoostPicture(g_someTextureArray[g_textureSlots.getTexIndex((UINT)(size_t)this->miscFile)],\n'
     '\t\t\t\t                 g_someTextureArray[g_textureSlots.getTexIndex(this->boostTexture1)],\n'
     '\t\t\t\t                 g_someTextureArray[g_textureSlots.getTexIndex(this->boostTexture0)],\n'
     '\t\t\t\t                 this->boostFade, this->boostAlpha, g_boostBumpMatrix, this->quadDrawer_MAYBE->depth, '
     'oneBoost);\n'
     '\t\t\t\tthis->quadDrawer_MAYBE->buffer->SetStreamSource(0);\n'
     '\t\t\t\tthis->quadDrawer_MAYBE->buffer->SelectVertexShader();\n'
     '\t\t\t} else {\n'
     '\t\t\t\tthis->quadDrawer_MAYBE->DrawQuad(g_boostBlendVertices, 0);\n'
     '\t\t\t}\n', 1, 'one draw for the two'),

    # A boost draws the scene into a square picture of 512x512, and the screen shows its rows 64 to 448 (the quad's v
    # above, and the 640x480 picture's shape): a quarter of it was drawn for nothing. SetProjection takes the focal length
    # from the viewport's width and the middle from its centre, so in this view everything stands where it stood, the
    # game's own culling (g_viewVolume, from the height) leaves out what is above and below, and the GPU skips those
    # tiles. The ripple reads beyond these rows: device/shrink_shader.h.
    ('JSRF/Event/PlayerCameraModes.cpp',
     '\t\t\tg_pMGameGLInterface->setViewport(NULL);\n',
     '\t\t\tstatic D3DRECT shown = { 0, 64, 512, 448 };   // [jet2/port/game] the rows the screen shows\n'
     '\t\t\tg_pMGameGLInterface->setViewport(&shown);\n', 1, "a boost's scene is drawn where it is seen"),

    # Six comparisons a point, each a VCMPE and a VMRS, which waits for the whole VFP pipeline on the Cortex-A9.
    ('JSRF/Stage/CSysColiManager.cpp',
     'void CSysColiManager::PointsBounds(AABB * outBounds, D3DVECTOR * points, UINT cnt) {\n'
     '\tif (outBounds != NULL && points != NULL && cnt > 0) {\n'
     '\t\toutBounds->min = points[0];\n'
     '\t\toutBounds->max = points[0];\n'
     '\t\tfor (UINT i = 1; i < cnt; i++) {\n'
     '\t\t\toutBounds->min.x = fmin(outBounds->min.x, points[i].x);\n'
     '\t\t\toutBounds->max.x = fmax(outBounds->max.x, points[i].x);\n'
     '\t\t\toutBounds->min.y = fmin(outBounds->min.y, points[i].y);\n'
     '\t\t\toutBounds->max.y = fmax(outBounds->max.y, points[i].y);\n'
     '\t\t\toutBounds->min.z = fmin(outBounds->min.z, points[i].z);\n'
     '\t\t\toutBounds->max.z = fmax(outBounds->max.z, points[i].z);\n'
     '\t\t}\n\t}\n}',
     'void jet2_points_bounds(float * out_min, float * out_max, const float * points, uint32_t count);\n'
     'void CSysColiManager::PointsBounds(AABB * outBounds, D3DVECTOR * points, UINT cnt) {\n'
     '\tif (outBounds != NULL && points != NULL && cnt > 0) {\n'
     '\t\tjet2_points_bounds(&outBounds->min.x, &outBounds->max.x, &points[0].x, cnt);\n'
     '\t}\n}', 1,
     'the bounds of a point array in one NEON loop (the same selection per comparison as fmin and fmax)'),

    # When a file has not arrived after 15 seconds, or a sound stream fails, the game shows "There's a problem with the
    # disc" and then sleeps for good (CActMan::Idle). During a load the message is not drawn: the screen stays black.
    ('JSRF/Event/ActMan.cpp', 'void CActMan::Fatal() {\n\tm_bFatal = TRUE;\n',
     'void HostLog(const char * format, ...);   // [jet2/port/game] host/log.cpp\n'
     'void CActMan::Fatal() {\n\tm_bFatal = TRUE;\n'
     '\tHostLog("THE GAME STOPPED ITSELF: its message says the disc has a problem (a file took over 15 s, or a stream "\n'
     '\t        "failed); it sleeps until it is closed");\n', 1, 'the log says why the game stands still'),

    # The commit ends in D3DDevice_SetGammaRamp, which does nothing in Jet2's host/device.cpp, and no code that runs
    # reads the ramp again (its only other reader, allocateSomeMember, has no caller, nor has freeSomeMember). The
    # settings are only read. So the Vita build leaves the four lines out, and the picture is the same.
    ('JSRF/Event/ActMan.cpp', GAMMA_RAMP,
     '\t\t// The Vita build builds no gamma ramp: D3DDevice_SetGammaRamp is empty in the host\'s device.cpp and nothing\n'
     '\t\t// else reads the ramp (jet2/port/game/game_patches.py).\n'
     '#ifndef __vita__\n' + GAMMA_RAMP + '#endif\n', 1,
     'no gamma ramp is built for a function that does nothing'),
]


# Ask ahead (walk_ahead.h): walking these lists, the game thread of a crowded scene mostly waits for memory (the
# m31c capture of the Dogenzaka market). Each edit adds a step that asks for the lines of an object met some steps
# later in the walk's last pass; nothing else of a walk changes.
WALK_AHEAD = (Path(__file__).resolve().parent / 'walk_ahead.h').as_posix()
WALK_INCLUDE = f'#include "{WALK_AHEAD}"   // jet2/port/game: the walks ask ahead\n'
ASKS = 'the walk asks for the lines it reads ahead of time'
ACTION = 'JSRF/Event/Action.cpp'
ACT_MAN = 'JSRF/Event/ActMan.cpp'
DRAW_TABLE = (Path(__file__).resolve().parent / 'draw_table.h').as_posix()
TABLE_INCLUDE = f'#include "{DRAW_TABLE}"   // jet2/port/game: the draw passes read a table of the flags\n'
DRAW_SORT = (Path(__file__).resolve().parent / 'draw_sort.h').as_posix()
SORT_INCLUDE = f'#include "{DRAW_SORT}"   // jet2/port/game: the draw list sorted in a table\n'
TABLE = 'the draw passes look through one table of the flags instead of every action'


def array_walk(rel, start, lines, before=''):
    """The walk of a class over its array of objects, whose loop opens the function `start`: ask for those `lines`."""
    loop = '\tfor (UINT i = 0; i < this->count; i++) {\n'
    return (rel, start + loop, before + start + loop
            + f'\t\tjet2_ask<{lines}>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n', 1, ASKS)


MESH_DRAW = 'JSRF/Mission/ProgressMeshDraw.cpp'
PARTS_LOOP = ('\tPushMatrix();\n\tSetTranslateTransformedCoord(mesh->nodeMatrix.m);\n'
              '\tfor (UINT i = 0; i < mesh->partCount; i++, part++) {\n')
PARTS_BODY = '\t\tBOOL visible = TRUE;\n'

WALK_EDITS = [
    # The two walks of the action tree recurse; the call for the root (CActRoot, the one action without a parent)
    # restarts the count.
    (ACTION,
     'void CActBase::recursiveExec0Default() {\n'
     '\tfor (CActBase* lpAct = this; lpAct != NULL; lpAct = lpAct->m_lpSiblingNext) {\n',
     WALK_INCLUDE + TABLE_INCLUDE + SORT_INCLUDE + 'void CActBase::recursiveExec0Default() {\n'
     '\tif (this->m_lpParent == NULL) jet2_exec0_walk.start(), jet2_child0_walk.start();   // [jet2/port/game] ask ahead\n'
     '\tfor (CActBase* lpAct = this; lpAct != NULL; lpAct = lpAct->m_lpSiblingNext) {\n'
     '\t\tjet2_exec0_walk.meet(lpAct);\n', 1, ASKS),
    (ACTION,
     'void CActBase::recursiveExec1Default() {\n\tCActBase* lpAct = this;\n\twhile (lpAct) {\n'
     '\t\tCActBase* lpSibling = lpAct->m_lpSiblingNext;\n',
     'void CActBase::recursiveExec1Default() {\n'
     '\tif (this->m_lpParent == NULL) jet2_exec1_walk.start(), jet2_child1_walk.start();   // [jet2/port/game] ask ahead\n'
     '\tCActBase* lpAct = this;\n\twhile (lpAct) {\n'
     '\t\tCActBase* lpSibling = lpAct->m_lpSiblingNext;\n'
     '\t\tjet2_exec1_walk.meet(lpAct);\n', 1, ASKS),
    # The draw passes (draw_table.h). The five drawMany functions (Default and the four other modes) have the same text.
    (ACTION, '\tCActBase * lpAct;\n\n\tif (flagFilterAny1 & 0x1110) {\n',
     '\tCActBase * lpAct;\n\tunsigned jet2Sorted = 0;   // [jet2/port/game]\n'
     '\tJet2DrawWalk<CActBase> jet2Walk((unsigned)flagFilterAny1, otherBitfieldFilterAny, (unsigned)flagFilterAll);\n\n'
     '\tif (flagFilterAny1 & 0x1110) {\n', 5, TABLE),
    (ACTION, '\t\t\tlpAct = this;\n\t\t\tdo {\n',
     '\t\t\tlpAct = jet2Walk.first(this);\n\t\t\tif (lpAct != NULL) do {\n', 5, TABLE),
    (ACTION, '\t\t\t\tlpAct = lpAct->m_lpDrawNext;\n', '\t\t\t\tlpAct = jet2Walk.next(lpAct);\n', 5, TABLE),
    (ACTION, '\t\tlpAct = g_lpActMan->getSortList();\n\t\tif (lpAct != NULL) {\n\t\t\tdo {\n',
     '\t\tlpAct = g_lpActMan->getSortList();\n\t\tif (lpAct != NULL) {\n\t\t\tdo {\n'
     '\t\t\t\tjet2_draw_sort.ask(jet2Sorted++);\n', 5, ASKS),
    (ACTION, '\t\tfor (lpAct = this; lpAct != NULL; lpAct = lpAct->m_lpDrawNext) {\n',
     '\t\tfor (lpAct = jet2Walk.first(this); lpAct != NULL; lpAct = jet2Walk.next(lpAct)) {\n', 5, TABLE),
    (ACT_MAN, 'void CActMan::drawMany(eACTFLAG flagFilterAll, BOOL bTranslated) {\n',
     TABLE_INCLUDE + 'void CActMan::drawMany(eACTFLAG flagFilterAll, BOOL bTranslated) {\n'
     '\tJet2DrawTableScope jet2Table(this->m_lpDrawRoot);   // [jet2/port/game]\n', 1, TABLE),
    (ACT_MAN, 'void CActMan::InsertDrawList(CActBase * lpAct) {\n',
     TABLE_INCLUDE + 'void CActMan::InsertDrawList(CActBase * lpAct) {\n'
     '\tjet2_draw_table.changed();   // [jet2/port/game]\n', 1, TABLE),
    (ACT_MAN, 'void CActMan::DeleteDrawList(CActBase * lpAct) {\n',
     'void CActMan::DeleteDrawList(CActBase * lpAct) {\n\tjet2_draw_table.changed();   // [jet2/port/game]\n', 1, TABLE),

    # The trees: a node's child and sibling are asked for as soon as the node is known, and what it points at. The
    # recursion works through the child's subtree before it comes to the sibling, so asking at the node's start is
    # early enough for both.
    ('JSRF/Stage/CSysColiManager.cpp',
     '\tfor (; node != NULL; node = node->next) {\n\t\tPushMatrix();\n',
     '\tfor (; node != NULL; node = node->next) {\n'
     '\t\tjet2_ask<24, 40>(node->model);   // [jet2/port/game] ask ahead: the model (frame, counts)\n'
     '\t\tjet2_ask<0, 44>(node->child);    // and the nodes (position to next, 0x30 bytes)\n'
     '\t\tjet2_ask<0, 44>(node->next);\n'
     '\t\tPushMatrix();\n', 1, ASKS),
    # The queries' walk of the stage's collision models (0x70 bytes) and their triangles (8 bytes), arrays both.
    ('JSRF/Stage/CSysColiManager.cpp',
     'void CSysColiManager::RunQueries() {\n',
     WALK_INCLUDE + 'void CSysColiManager::RunQueries() {\n', 1, ASKS),
    ('JSRF/Stage/CSysColiManager.cpp',
     'CollisionModel * model = &group->models[m];\n',
     'CollisionModel * model = &group->models[m];\n\t\t\t\t\t\tjet2_ask<0>(model + 3);\n', 1, ASKS),
    ('JSRF/Stage/CSysColiManager.cpp',
     '\t\t\t\t\t\t\tTransformVertices(&this->transform, model->vertexCnt);\n',
     '\t\t\t\t\t\t\tjet2_ask<0, 32, 64>(model->triangles);   // [jet2/port/game] ask ahead\n'
     '\t\t\t\t\t\t\tTransformVertices(&this->transform, model->vertexCnt);\n', 1, ASKS),
    ('JSRF/Stage/CSysColiManager.cpp',
     'CollisionTriangle * triangle = &model->triangles[t];\n',
     'CollisionTriangle * triangle = &model->triangles[t];\n\t\t\t\t\t\t\t\tjet2_ask<96>(triangle);\n', 1, ASKS),
    # ProgressMesh (0x6C bytes): entry 0, nodeMatrix 0x14..0x53, child 0x64, sibling 0x68.
    ('JSRF/Core/KeyframeAnimation.cpp',
     'void DrawMeshTreeAtKeys(Progress * drawer, ProgressMesh * mesh, AnimCursor * cursor) {\n'
     '\tfor (; mesh != NULL; mesh = mesh->sibling) {\n',
     WALK_INCLUDE + 'void DrawMeshTreeAtKeys(Progress * drawer, ProgressMesh * mesh, AnimCursor * cursor) {\n'
     '\tfor (; mesh != NULL; mesh = mesh->sibling) {\n'
     '\t\tjet2_ask<0, 52, 104>(mesh->child);     // [jet2/port/game] ask ahead\n'
     '\t\tjet2_ask<0, 52, 104>(mesh->sibling);\n', 1, ASKS),
    # The bouncing stage objects (0x1D0 bytes each) and the falling ones (0x1CC): most of them rest,
    # and a walk reads a few fields of each. Four places ahead, the lines that a resting object's step reads. Bouncing:
    # active 0, region 12, visible 28, the record's flags 72, flags 148, lift 164, radius 240. Falling: flags 0,
    # inView_MAYBE 20, the record's flags 100, regionHandle 136.
    ('JSRF/Actor/CBouncingStageObjects.cpp',
     '\tint atRest = 1;\n\tfor (UINT i = 0; i < this->count; i++) {\n',
     '\tint atRest = 1;\n\tfor (UINT i = 0; i < this->count; i++) {\n'
     '\t\tjet2_ask<0, 28, 148, 164, 240>(this->objects + i + 4);   // [jet2/port/game] ask ahead\n', 1, ASKS),
    array_walk('JSRF/Actor/CBouncingStageObjects.cpp', 'void CBouncingStageObjects::Exec1Default() {\n', '0, 28, 72'),
    array_walk('JSRF/Actor/CBouncingStageObjects.cpp',
               'void CBouncingStageObjects::DrawListDefault(unsigned phase) {\n', '0, 12'),
    array_walk('JSRF/Stage/FallingStageObjectsExec.cpp', 'void CFallingStageObjects::Exec0Default() {\n', '0, 20',
               WALK_INCLUDE),
    array_walk('JSRF/Stage/FallingStageObjectsExec.cpp',
               'void CFallingStageObjects::Exec1Default() {\n\tvoid * found;\n', '0, 20, 100'),
    array_walk('JSRF/Stage/FallingStageObjectsExec.cpp',
               'void CFallingStageObjects::DrawListDefault(unsigned phase) {\n', '136'),
    # Mesh function 4 reads a line of each part (ProgressMeshPart, 32 bytes) and the part's sphere behind a pointer: the
    # first two parts while the mesh's own sphere is tested, then two parts ahead and the next part's sphere.
    (MESH_DRAW, 'void DrawMesh4(Progress * progress, ProgressMesh * mesh) {\n\tD3DVECTOR4 sphere;\n',
     WALK_INCLUDE + 'void DrawMesh4(Progress * progress, ProgressMesh * mesh) {\n'
     '\tjet2_ask<0, 32>(mesh->parts);   // [jet2/port/game] ask ahead\n\tD3DVECTOR4 sphere;\n', 1, ASKS),
    (MESH_DRAW, PARTS_LOOP + PARTS_BODY,
     PARTS_LOOP + '\t\tjet2_ask<64>(part);   // [jet2/port/game] ask ahead\n'
     '\t\tif (i + 1 < mesh->partCount) jet2_ask<0>(part[1].partSphere);\n' + PARTS_BODY, 1, ASKS),
    # The stage's child objects, an action each: their steps read the state (76, asked for by the walk of the tree) and
    # the parent's id at the object's end (512).
    ('JSRF/Stage/CStageChildObject.cpp', 'void CStageChildObject::Exec0Default() {\n',
     WALK_INCLUDE + 'void CStageChildObject::Exec0Default() {\n'
     '\tjet2_child0_walk.meet(this);   // [jet2/port/game] ask ahead\n', 1, ASKS),
    ('JSRF/Stage/CStageChildObject.cpp', 'void CStageChildObject::Exec1Default() {\n',
     'void CStageChildObject::Exec1Default() {\n'
     '\tjet2_child1_walk.meet(this);   // [jet2/port/game] ask ahead\n', 1, ASKS),
    ('JSRF/Actor/CBouncingStageObjects.cpp',
     'void CBouncingStageObjects::Exec0Default() {\n',
     WALK_INCLUDE + 'void CBouncingStageObjects::Exec0Default() {\n', 1, ASKS),
    # The depth sort (draw_sort.h). The game's four passes stay for a list longer than the table.
    (ACT_MAN,
     'static inline void sortDrawListInline(CActMan * lpMan) {\n',
     SORT_INCLUDE + 'static inline void sortDrawListInline(CActMan * lpMan) {\n'
     '\tif (jet2_draw_sort.sort(lpMan->m_lpDrawSortRoot, lpMan->m_lplpDrawSortPtr)) return;   // [jet2/port/game]\n',
     1, 'the draw list is sorted in a table of its keys'),
]
GAME_EDITS += WALK_EDITS


# The cars' track search (track_segment.h): the segment found before is looked at first, and the answer is the
# search's. The samples of FindTrackSegment in the m31c capture are waits for the table's points.
TRACK_INCLUDE = (f'#include "{(Path(__file__).resolve().parent / "track_segment.h").as_posix()}"'
                 '   // jet2/port/game: the search remembered\n')
CARS = 'JSRF/Actor/CCarGroup.cpp'
GAME_EDITS += [
    (CARS, 'int CCarGroup::FindTrackSegment(', TRACK_INCLUDE + 'int CCarGroup::FindTrackSegment(', 1,
     'the search remembered'),
    (CARS, 'int segment = this->FindTrackSegment(table, distance, 0, track->entryCount - 1);',
     'int segment = jet2_track_segment(this, table, distance, track->entryCount - 1);   // [jet2/port/game]', 1,
     'the segment found before is looked at first'),
    (CARS, 'CarTrackPoint * source = this->points[i];\n',
     'CarTrackPoint * source = this->points[i];\n\t\t\tjet2_track_register(source, this->tracks[i]->entryCount);\n', 1,
     'the table of a new car group: are its distances in order'),
]


# Late ticks (jet2/port/device/late_ticks.h). A draw marks what it drew; the next tick's steps read the marks (stage
# objects and pickups take part in that tick's collisions only if drawn) and clear them for the next draw. A late tick
# is not drawn, so its steps must leave the marks as the last drawn tick left them. Every site where a step clears or
# moves a mark that a draw sets is below; a new one in Jet2's text needs an edit here.
LATE_TICKS = (Path(__file__).resolve().parents[1] / 'device' / 'late_ticks.h').as_posix()
LATE_INCLUDE = f'#include "{LATE_TICKS}"   // jet2/port/device: what a late tick leaves alone\n'
KEPT = '   // [jet2/port/game] a late tick keeps the draws\' marks (late_ticks.h)'


def late_include(rel, function):
    """late_ticks.h in front of the first function of a file that needs it."""
    return (rel, function, LATE_INCLUDE + function, 1, 'late_ticks.h for the steps')


def unless_kept(rel, before, lines, after):
    """The lines that clear marks, run only when the tick does not keep them. `before` and `after` are the lines around
    them, which make the anchor one of a kind."""
    indent = lines[:len(lines) - len(lines.lstrip('\t'))]
    body = ''.join('\t' + line for line in lines.splitlines(keepends=True))
    return (rel, before + lines + after,
            before + f'{indent}if (!jet2_flags_kept()) {{{KEPT}\n{body}{indent}}}\n' + after, 1,
            "a late tick keeps the draws' marks")


def only_unless_kept(rel, before, condition, after):
    """A clear the game already makes under `condition`: it now also needs that the tick does not keep the marks."""
    return (rel, f'{before}if ({condition}) {{\n{after}',
            f'{before}if ({condition} && !jet2_flags_kept()) {{{KEPT}\n{after}', 1, "a late tick keeps the draws' marks")


# The eight files that keep a mark for "drawn in the last 60 Hz frame" (Jet2's Seen and SeenFrameEnd): the collisions
# of moving, swinging, bouncing and knockable stage objects, and the life of a flying model.
SEEN_FRAME_END = ('static inline void SeenFrameEnd(int * flag) {\n'
                  '\tif (g_frame) *flag = (*flag & 1) ? 2 : 0;\n'
                  '}\n')
SEEN_FILES = ['JSRF/Actor/CBouncingStageObjects.cpp', 'JSRF/Actor/CKnockableObject.cpp',
              'JSRF/Actor/CSwingDoors_MAYBE.cpp', 'JSRF/Stage/CAnimatedStageObject.cpp',
              'JSRF/Stage/CFlyingModel.cpp', 'JSRF/Stage/CMotionStageObject.cpp',
              'JSRF/Stage/CMotionStageObjects.cpp', 'JSRF/Stage/CStageHitObject.cpp']
GAME_EDITS += [(rel, SEEN_FRAME_END,
                LATE_INCLUDE + 'static inline void SeenFrameEnd(int * flag) {\n'
                '\t// [jet2/port/game] a late tick keeps the frame\'s mark as well (late_ticks.h)\n'
                '\tif (g_frame) *flag = jet2_flag_frame_end(*flag);\n'
                '}\n', 1, 'a late tick keeps what the last draw saw') for rel in SEEN_FILES]

# Pickups, graffiti souls and collectibles have marks of their own (CPlayer.cpp).
PLAYER = 'JSRF/Player/CPlayer.cpp'
GAME_EDITS += [
    late_include(PLAYER, 'void PickupList::Exec1Default() {\n'),
    only_unless_kept(PLAYER, '\t\t', 'g_frame', '\t\t\tthis->allocatedPickups[i].drawn = FALSE;\n'),
    only_unless_kept(PLAYER, '\t// in view on any tick of the 60 Hz frame counts for the next\n\t', 'g_frame',
                     '\t\tthis->inView = FALSE;\n'),
    only_unless_kept(PLAYER, '\tif (this->notCollected) {\n\t\t', 'g_frame', '\t\t\tthis->inView = FALSE;\n'),
]

# Stage objects that clear their marks at the end of every step: cloth, the pieces that answer a hit, and the parents of
# breakable objects. Jet2 has not converted these classes to tick rates, so they have no g_frame.
for rel, name in [('JSRF/Effect/CClothStageObject.cpp', 'CClothStageObject'),
                  ('JSRF/Effect/CStageHitEffect.cpp', 'CStageHitEffect'),
                  ('JSRF/Stage/CStageParentObject.cpp', 'CStageParentObject')]:
    GAME_EDITS += [late_include(rel, f'void {name}::Exec1Default() {{\n'),
                   unless_kept(rel, '', '\tthis->drawn = 0;\n\tthis->visible = 0;\n', '}')]

# Shards, sparks and falling stage objects: what is out of view is removed or left alone by their steps.
SHARDS = 'JSRF/Effect/ShardsUpdate.cpp'
SPARKS = 'JSRF/Effect/SparksUpdate.cpp'
FALLING = 'JSRF/Stage/FallingStageObjectsExec.cpp'
GAME_EDITS += [
    late_include(SHARDS, 'void CShards::Exec1Default() {\n'),
    only_unless_kept(SHARDS, '\t\t', 'g_frame', '\t\t\tthis->objects[i].regionVisible = 0;\n'),

    late_include(SPARKS, 'void CSparks::Exec1Default() {\n'),
    unless_kept(SPARKS, '',
                '\t\t\t\tthis->objects[i].drawn_MAYBE = 0;\n\t\t\t\tthis->objects[i].regionVisible = 0;\n',
                '\t\t\t}\n\t\t} else {\n'),
    only_unless_kept(SPARKS, '\t\t\t', 'g_frame', '\t\t\t\tthis->objects[i].regionVisible = 0;\n'),

    late_include(FALLING, 'void CFallingStageObjects::Exec1Default() {\n'),
    unless_kept(FALLING, '', '\t\t\tthis->objects[i].drawn_MAYBE = 0;\n\t\t\tthis->objects[i].regionVisible = 0;\n',
                '\t\t} else {\n'),
    unless_kept(FALLING, '',
                '\t\t\tthis->objects[i].regionVisible = 0;\n\t\t\tthis->objects[i].drawn_MAYBE = 0;\n'
                '\t\t\tthis->objects[i].inView_MAYBE = 0;\n', '\t\t}\n'),
]

# A particle system only ages while no draw counted it. Its step runs before the mission's, which may hide the frame: a
# tick that is both late and hidden then moves the particles once where the original would only have aged them.
PARTICLES = 'JSRF/Effect/CParticleSystem.cpp'
GAME_EDITS += [
    late_include(PARTICLES, 'void CParticleSystem::Exec0Default() {\n'),
    (PARTICLES, '\tthis->age++;\n\tthis->drawnSinceUpdate = 0;\n',
     '\tthis->age++;\n'
     f'\tif (!jet2_flags_kept()) this->drawnSinceUpdate = 0;{KEPT}\n', 1, "a late tick keeps the draws' count"),
]

# CActMan::IdleSub says before the actions step whether this tick is late, and the two ways the game itself leaves a tick
# undrawn keep the original's behaviour: the mission hides the frame (DrawSkip), or nothing is drawn at all.
ACTMAN = 'JSRF/Event/ActMan.cpp'
GAME_EDITS += [
    (ACTMAN, '#include "../Core/TickRate.hpp"\n', '#include "../Core/TickRate.hpp"\n' + LATE_INCLUDE, 1,
     'late_ticks.h for the update'),
    (ACTMAN, '\tif (g_tick60) s_hidden = FALSE;\n',
     '\tif (g_tick60) s_hidden = FALSE;\n'
     '\t// [jet2/port/game] a late tick keeps the draws\' marks, unless the game would not draw it anyway (late_ticks.h)\n'
     '\tjet2_late_tick_begins(skip && !s_hidden && this->m_DrawMode == eDRAWMODE_YES, g_tickRate == 60);\n', 1,
     'the steps learn that the tick is not drawn'),
    (ACTMAN, 'void CActMan::DrawSkip() {\n\tthis->m_bSkipDraw = TRUE;\n',
     'void CActMan::DrawSkip() {\n\tthis->m_bSkipDraw = TRUE;\n'
     '\tjet2_late_tick_hidden();   // [jet2/port/game] the mission hides the frame: nothing is kept (late_ticks.h)\n', 1,
     'a hidden frame is as the original has it'),
    (ACTMAN, 'void CActMan::SetDrawMode(eDRAWMODE Mode) {\n\tthis->m_DrawMode = Mode;\n',
     'void CActMan::SetDrawMode(eDRAWMODE Mode) {\n\tthis->m_DrawMode = Mode;\n'
     '\tif (Mode != eDRAWMODE_YES) jet2_late_tick_draws_nothing();   // [jet2/port/game] nothing is drawn\n', 1,
     'a tick that draws nothing is as the original has it'),
]


# A texture change in the draw code asks for the same texture index three times over:
#     if (g_texIndexPerStage[N] != X) { g_texIndexPerStage[N] = X; g_pMGameGLInterface->setTextureByIndex(N, X); }
# where X is getTexIndex or GetPartTexture: a search of the texture table that only reads. The sites are all of this
# one shape (claude/wt-jet2 a5dda66c); the counts below stop the build if the decompilation changes.
TEXTURE_CHANGE = re.compile(
    r'if \(g_texIndexPerStage\[(?P<stage>\d)\] != (?P<index>[^\n]+?)\) \{\n'
    r'(?P<indent>[ \t]*)g_texIndexPerStage\[(?P=stage)\] = (?P=index);\n'
    r'[ \t]*g_pMGameGLInterface->setTextureByIndex\((?P=stage), (?P=index)\);\n'
    r'(?P<outdent>[ \t]*)\}(?![ \t\n]*else)')
TEXTURE_CHANGE_SITES = {
    'JSRF/Effect/CLensFlare.cpp': 6, 'JSRF/Effect/CMotionTrail.cpp': 1, 'JSRF/Effect/CParticleSystem.cpp': 3,
    'JSRF/Effect/RibbonTrail.cpp': 1, 'JSRF/Event/PlayerCameraModes.cpp': 3, 'JSRF/Graffiti/ColourPicker.cpp': 1,
    'JSRF/Graffiti/GraffitiMenuEditor.cpp': 6, 'JSRF/Graffiti/GraffitiMenuPictures.cpp': 3,
    'JSRF/Graffiti/SprayRing.cpp': 1, 'JSRF/Hud/CPlayerMarker.cpp': 3, 'JSRF/Menu/Opening.cpp': 1,
    'JSRF/Menu/VersusTagDraw.cpp': 1, 'JSRF/Mission/CGizaProgress_MAYBE.cpp': 4, 'JSRF/Mission/CMission.cpp': 1,
    'JSRF/Mission/CWeightedProgress_MAYBE.cpp': 16, 'JSRF/Mission/Progress.cpp': 15,
    'JSRF/Mission/ProgressMeshDraw.cpp': 12,
}


def ask_for_texture_once(text):
    """(the text with every texture change computing its index once, the number rewritten)."""
    count = 0

    def once(match):
        nonlocal count
        index = match.group('index')
        if not re.search(r'getTexIndex|GetPartTexture|PartTexture', index):
            return match.group(0)   # a plain variable: nothing to save
        stage, indent, outdent = match.group('stage', 'indent', 'outdent')
        count += 1
        return (f'{{\n{indent}const int jet2_texture = {index};   /* asked once (game_patches) */\n'
                f'{indent}if (g_texIndexPerStage[{stage}] != jet2_texture) {{\n'
                f'{indent}\tg_texIndexPerStage[{stage}] = jet2_texture;\n'
                f'{indent}\tg_pMGameGLInterface->setTextureByIndex({stage}, jet2_texture);\n'
                f'{indent}}}\n{outdent}}}')

    return TEXTURE_CHANGE.sub(once, text), count


# (rewrite(text) -> (text, count), {file: the count it must give}, why)
GAME_REWRITES = [(ask_for_texture_once, TEXTURE_CHANGE_SITES, 'a changed texture asks for its index once')]
