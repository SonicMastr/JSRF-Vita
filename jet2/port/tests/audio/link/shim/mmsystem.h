// The wave format, as host/sound.cpp reads it from the game (windows.h here).
#pragma once
#include "windows.h"
#pragma pack(push, 1)
struct WAVEFORMATEX {
	WORD wFormatTag, nChannels;
	DWORD nSamplesPerSec, nAvgBytesPerSec;
	WORD nBlockAlign, wBitsPerSample, cbSize;
};
#pragma pack(pop)
