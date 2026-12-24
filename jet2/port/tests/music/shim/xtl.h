/* What the CRI ADX sources ask of <xtl.h>, declared for the host compiler. The functions are fakes in
   ../fake_console.cpp. Everything is 32-bit (-m32), as on the Vita. */
#pragma once
#include <stddef.h>

typedef void *HANDLE;
typedef void *LPVOID;
typedef void *LPDIRECTSOUNDBUFFER;
typedef unsigned long DWORD;
typedef int BOOL;
typedef long LONG;
typedef long HRESULT;
typedef unsigned short WORD;
typedef unsigned char BYTE;

typedef union {
	struct {
		DWORD LowPart;
		LONG HighPart;
	} u;
	long long QuadPart;
} LARGE_INTEGER;

typedef struct {
	DWORD Internal, InternalHigh, Offset, OffsetHigh;
	HANDLE hEvent;
} OVERLAPPED;

typedef void (*LPOVERLAPPED_COMPLETION_ROUTINE)(DWORD error, DWORD bytes, OVERLAPPED *overlapped);

typedef struct {
	WORD wFormatTag, nChannels;
	DWORD nSamplesPerSec, nAvgBytesPerSec;
	WORD nBlockAlign, wBitsPerSample, cbSize;
} WAVEFORMATEX;

typedef struct {
	DWORD dwSize, dwFlags, dwBufferBytes;
	WAVEFORMATEX *lpwfxFormat;
	void *lpMixBins;
	DWORD dwInputMixBin;
} DSBUFFERDESC;

typedef struct {
	DWORD dwFileAttributes, nFileSizeLow, nFileSizeHigh;
	char cFileName[260];
} WIN32_FIND_DATA;

typedef struct {
	void *words[8];
} CRITICAL_SECTION;

#ifdef __cplusplus
extern "C" {
#endif
void Sleep(DWORD milliseconds);
DWORD SleepEx(DWORD milliseconds, BOOL alertable);
BOOL QueryPerformanceCounter(LARGE_INTEGER *out);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *out);
#ifdef __cplusplus
}
#endif
