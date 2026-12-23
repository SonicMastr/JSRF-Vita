// Jet2's DSP56300 interpreter and its effects-image loading, taken from the user's clone at build time, for the audio
// harness. Test code only.
//
// The interpreter's registers are private; the harness compares them after every frame, so the class is opened here.
// This changes no layout and is confined to the test build.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#include <algorithm>
#include <vector>

#define private public
#include <dsp56300.h>
#undef private

// The Win32 names the extracted functions use. LONG is 32 bits, as on Windows.
typedef uint32_t DWORD;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef int32_t LONG;
struct CRITICAL_SECTION {};
inline void InitializeCriticalSection(CRITICAL_SECTION *) {}
inline void EnterCriticalSection(CRITICAL_SECTION *) {}
inline void LeaveCriticalSection(CRITICAL_SECTION *) {}

constexpr int RATE = 48000;
constexpr LONG VOLUME_MIN = -10000;

void HostLog(const char * format, ...);
