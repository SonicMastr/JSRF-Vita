// Stand-ins for what jet2/port/engine/MatrixStack.cpp takes from the game's MUSASHI headers, for the PC test of the
// bone walk (test_bone_walk.py): the members it names, no more.
#pragma once

#include <stdint.h>

typedef uint32_t DWORD;

struct D3DVECTOR4 {
    float x, y, z, w;
};

struct MGLSINCOS {
    float cos, sin;
};

struct MGLTRANSFORMVERTICES {
    float * m_lpfDst;
    float * m_lpfSrc;
    float * m_lpfDstStrideBytes;
    float * m_lpfSrcStrideBytes;
};

struct MGLROTATE {
    float axis[4];
    int angle;
};

extern MGLSINCOS * s_lpSinCosTable;
extern float * g_lpMMatrixLookAt;
extern D3DVECTOR4 * g_lpMMatrix1Vector;
