// See MMatrix.hpp: MatrixStack.cpp includes both.
#pragma once

#include "MMatrix.hpp"

struct D3DVECTOR {
    float x, y, z;
};
float __fastcall vNorm(D3DVECTOR * v);
