"""Changes of the game's C++ for speed, and the one that cross-unit inlining needs (config.PATCH_LISTS). The NEON
routines the edits call are jet2/vita/engine/GameLoops.cpp's, from the earlier Vita build (claude/wt-jet2 6dd4a6d9)."""
import re


def host_edits():
    return []


# The four lines of CActMan::IdleSub that build and commit the gamma ramp, every tick.
GAMMA_RAMP = ('\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_R), GSF(G_LUMINANCE_R), CHANNEL_R);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_G), GSF(G_LUMINANCE_G), CHANNEL_G);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_B), GSF(G_LUMINANCE_B), CHANNEL_B);\n'
              '\t\tg_graphicsCOMChild->commitGammaRamp();\n')

GAME_EDITS = [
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

    # The commit ends in D3DDevice_SetGammaRamp, which does nothing in Jet2's host/device.cpp, and no code that runs
    # reads the ramp again (its only other reader, allocateSomeMember, has no caller, nor has freeSomeMember). The
    # settings are only read. So the Vita build leaves the four lines out, and the picture is the same.
    ('JSRF/Event/ActMan.cpp', GAMMA_RAMP,
     '\t\t// The Vita build builds no gamma ramp: D3DDevice_SetGammaRamp is empty in the host\'s device.cpp and nothing\n'
     '\t\t// else reads the ramp (jet2/port/game/game_patches.py).\n'
     '#ifndef __vita__\n' + GAMMA_RAMP + '#endif\n', 1,
     'no gamma ramp is built for a function that does nothing'),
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
