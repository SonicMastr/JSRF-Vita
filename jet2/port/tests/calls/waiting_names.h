// The tests' stand-in for the header the build writes from calls/entries.py (spec M30-D12): the same shape, with only
// some of the waiting entries.
#pragma once

#define JET2_WAITING_COUNT 12
static const char* const kJet2WaitingNames[JET2_WAITING_COUNT] = {
    "D3DDevice_Swap",  "D3DResource_Release",       "D3DDevice_CreateTexture", "HostSetVSync",
    "HostMaxSamples",  "HostHdrChanged",            "HostHdrPeakChanged",      "D3DVertexBuffer_Lock",
    "D3DDevice_SetRenderTarget", "HostWindowBar",   "HostHudBar",              "HostSkipDraw"};
#define JET2_WAITING_D3DDevice_Swap 0
#define JET2_WAITING_D3DResource_Release 1
#define JET2_WAITING_D3DDevice_CreateTexture 2
#define JET2_WAITING_HostSetVSync 3
#define JET2_WAITING_HostMaxSamples 4
#define JET2_WAITING_HostHdrChanged 5
#define JET2_WAITING_HostHdrPeakChanged 6
#define JET2_WAITING_D3DVertexBuffer_Lock 7
#define JET2_WAITING_D3DDevice_SetRenderTarget 8
#define JET2_WAITING_HostWindowBar 9
#define JET2_WAITING_HostHudBar 10
#define JET2_WAITING_HostSkipDraw 11
