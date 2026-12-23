"""Changes of the game's C++ for speed, and the one that cross-unit inlining needs (config.PATCH_LISTS). The NEON
routines the edits call are jet2/vita/engine/GameLoops.cpp's, from the earlier Vita build (claude/wt-jet2 6dd4a6d9)."""


def host_edits():
    return []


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
]
