// StageBin::DrawSorted, DrawStatic and DrawTransparent leave out the objects of which nothing would be drawn (M35).
// Included by their unit (JSRF/Files/StageBin.cpp, stage_list_patches.py).
//
// What drawing such an object does, and what becomes of each effect. DrawSorted: a matrix push and multiply (gone with
// the pop), lighting to the model's, stage1AlphaOffset to the object's, Progress::Draw. The model's draw mode is 2 or 6
// (StageBin::LoadModelSet), and no mesh of it draws, so no part's texture, material, blend, fog or shader state is set,
// and g_objectCount does not move. What is left:
// - both modes: lighting off; stage 1's texture cleared;
// - mode 2 (Progress::DrawMode2): texture coordinate set 1 for stage 1; the current matrix copied to the model's
//   matrices, which only the same call reads again (Progress::DrawFlat, flags 0x10: such a model is not left out; and
//   DrawAnimated, which DrawSorted's motion 0 does not take), and which every draw writes before it reads;
// - mode 6 (Progress::DrawMode6): stage 1's operations to preset 2, its address mode to wrap;
// - stage1AlphaOffset: written here all the same, as StageBin::DrawStatic and the others draw the same models with
//   whatever it last was. (DrawStatic and DrawTransparent do not write it.)
// All but the last are values that the next draw would see, whenever before it they are set: so they are owed, and paid
// once before the next object that draws and after the last. (IsMeshVisible's vNorm also writes g_floatResults[0], a
// scratch cell that its readers write first.)
#pragma once

extern "C" int jet2_list_hidden(void * stage, void * draw);   // stage_list.h: the drawMode of an object to leave out
extern "C" int jet2_list_static_hidden(void * stage, void * object);
extern "C" void jet2_list_static_begin(void * stage, unsigned type);
extern "C" void jet2_list_static_known(void * stage, void * object);
extern "C" void jet2_list_draw_done(void);

extern DWORD g_textureOps[4];

#define JET2_OWED         1   // lighting off, stage 1's texture cleared
#define JET2_OWED_MODE_2  2   // ... and texture coordinate set 1 for stage 1
#define JET2_OWED_MODE_6  4   // ... and stage 1's operations and address mode
#define JET2_OWED_TEXTURE 8   // ... a texture was bound to stage 1 and cleared again

// What a left-out object of drawMode mode owes, added to owed.
static void jet2_list_owe(Progress * progress, int mode, unsigned * owed) {
    *owed |= JET2_OWED;
    if (mode == 2) {
        *owed |= JET2_OWED_MODE_2;
    } else {
        *owed |= JET2_OWED_MODE_6;
        if (g_textureSlots.getTexIndex(progress->stage1Key) != -1) *owed |= JET2_OWED_TEXTURE;
    }
}

// True when the sorted object is left out; what it owes is added to owed.
static int jet2_list_left_out(StageBin * stage, StageDraw * draw, unsigned * owed) {
    const int mode = jet2_list_hidden(stage, draw);
    if (mode == 0) return 0;
    Progress * progress = stage->models[draw->object->model].progress;
    progress->stage1AlphaOffset = draw->object->modelValue_MAYBE;
    jet2_list_owe(progress, mode, owed);
    return 1;
}

// ... and the same for a static or transparent object.
static int jet2_list_static_left_out(StageBin * stage, StageObject * object, unsigned * owed) {
    const int mode = jet2_list_static_hidden(stage, object);
    if (mode == 0) return 0;
    jet2_list_owe(stage->models[object->model].progress, mode, owed);
    return 1;
}

static void jet2_list_pay(unsigned * owed) {
    if (*owed == 0) return;
    if (g_lighting != FALSE) {
        g_lighting = FALSE;
        g_pMGameGLInterface->setLighting(FALSE);
    }
    if (*owed & JET2_OWED_MODE_6) {
        if (g_textureOps[1] != 2) {
            g_textureOps[1] = 2;
            g_pMGameGLInterface->setTextureOps(1, 2);
        }
        g_pMGameGLInterface->SetAddressMode(1, TRUE);
    }
    if (*owed & JET2_OWED_MODE_2) g_pMGameGLInterface->setTexCoordIndex(1, 1);
    if (g_texIndexPerStage[1] != -1 || (*owed & JET2_OWED_TEXTURE)) {
        g_texIndexPerStage[1] = -1;
        g_pMGameGLInterface->setTextureByIndex(1, -1);
    }
    *owed = 0;
}
