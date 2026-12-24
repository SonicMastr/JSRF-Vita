// What Jet2's host/sound.cpp takes of Windows, for the tests of the port's edits of it (../run.sh): 32-bit types as on
// Windows and the Vita, critical sections of std::recursive_mutex (which ThreadSanitizer sees), and no threads: the
// test calls Frame() itself, so the mixer's thread is never made.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <mutex>
#include <thread>

#define __stdcall
#define TRUE 1
#define FALSE 0

typedef int32_t LONG, HRESULT, BOOL;
typedef uint32_t DWORD, ULONG;
typedef uint16_t WORD;
typedef int16_t SHORT;
typedef uint8_t BYTE;
typedef void * HANDLE, * HMODULE;
union LARGE_INTEGER { long long QuadPart; };

#define S_OK 0
#define E_FAIL ((HRESULT)0x80004005)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define THREAD_PRIORITY_TIME_CRITICAL 15

struct CRITICAL_SECTION { std::recursive_mutex * mutex; };
inline void InitializeCriticalSection(CRITICAL_SECTION * s) { s->mutex = new std::recursive_mutex; }
inline void EnterCriticalSection(CRITICAL_SECTION * s) { s->mutex->lock(); }
inline void LeaveCriticalSection(CRITICAL_SECTION * s) { s->mutex->unlock(); }

inline LONG InterlockedIncrement(volatile LONG * p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline LONG InterlockedDecrement(volatile LONG * p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline LONG InterlockedExchange(volatile LONG * p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }

inline void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
inline void SwitchToThread() { std::this_thread::yield(); }
inline BOOL QueryPerformanceCounter(LARGE_INTEGER * out) {
	out->QuadPart = std::chrono::steady_clock::now().time_since_epoch().count();
	return 1;
}
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER * out) {
	out->QuadPart = std::chrono::steady_clock::period::den / std::chrono::steady_clock::period::num;
	return 1;
}
inline BOOL CloseHandle(HANDLE) { return 1; }
inline BOOL SetThreadPriority(HANDLE, int) { return 1; }
