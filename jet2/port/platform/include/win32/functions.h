// The functions, by the file of platform/src that has them. Paths are as the host writes them: backslashes, and the
// Xbox's drive letters or the Vita's devices.
#pragma once

#include <stdarg.h>

#include "structures.h"

#ifdef __cplusplus
extern "C" {
#endif

// clock.cpp
void GetLocalTime(SYSTEMTIME*);
void GetSystemTimeAsFileTime(FILETIME*);
DWORD GetTickCount(void);
ULONGLONG GetTickCount64(void);
BOOL QueryPerformanceCounter(LARGE_INTEGER*);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* counts_a_second);

// directory.cpp
BOOL CopyFileW(LPCWSTR from, LPCWSTR to, BOOL only_if_new);
BOOL CreateDirectoryW(LPCWSTR, SECURITY_ATTRIBUTES*);
BOOL DeleteFileW(LPCWSTR);
BOOL FindClose(HANDLE search);
HANDLE FindFirstFileW(LPCWSTR mask, WIN32_FIND_DATAW*);
BOOL FindNextFileW(HANDLE search, WIN32_FIND_DATAW*);
BOOL GetFileAttributesExW(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
DWORD GetFileAttributesW(LPCWSTR);
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
BOOL RemoveDirectoryW(LPCWSTR);
BOOL SetFileAttributesW(LPCWSTR, DWORD);

// environment.cpp: these two answer with the length, or the room that would be needed
DWORD GetEnvironmentVariableW(LPCWSTR variable, wchar_t* value, DWORD room);
DWORD GetModuleFileNameA(HMODULE, char* path, DWORD room);
DWORD GetModuleFileNameW(HMODULE, wchar_t* path, DWORD room);

// fatal.cpp
__attribute__((noreturn)) void ExitProcess(UINT code);
BOOL TerminateProcess(HANDLE, UINT code);

// files.cpp
HANDLE CreateFileW(LPCWSTR, DWORD access, DWORD sharing, SECURITY_ATTRIBUTES*, DWORD what_if, DWORD flags, HANDLE like);
BOOL FlushFileBuffers(HANDLE);
DWORD GetFileSize(HANDLE, LPDWORD high_half);
BOOL GetFileSizeEx(HANDLE, LARGE_INTEGER*);
BOOL KernelReadFile(HANDLE, LPVOID to, DWORD bytes, LPDWORD bytes_read, OVERLAPPED*);
BOOL KernelWriteFile(HANDLE, const void* from, DWORD bytes, LPDWORD bytes_written, OVERLAPPED*);
DWORD SetFilePointer(HANDLE, LONG low_half, LONG* high_half, DWORD counted_from);
BOOL SetFilePointerEx(HANDLE, LARGE_INTEGER by, LARGE_INTEGER* now_at, DWORD counted_from);

// kernel.cpp
BOOL CloseHandle(HANDLE);
BOOL DuplicateHandle(HANDLE its_process, HANDLE, HANDLE for_process, HANDLE* copy, DWORD access, BOOL inherited,
                     DWORD options);
HANDLE GetCurrentProcess(void);
DWORD GetCurrentProcessId(void);
HANDLE GetCurrentThread(void);
DWORD GetLastError(void);
void SetLastError(DWORD);

// locks.cpp
void AcquireSRWLockExclusive(SRWLOCK*);
void AcquireSRWLockShared(SRWLOCK*);
void EnterCriticalSection(CRITICAL_SECTION*);
DWORD GetCurrentThreadId(void);
void InitializeCriticalSection(CRITICAL_SECTION*);
void LeaveCriticalSection(CRITICAL_SECTION*);
void ReleaseSRWLockExclusive(SRWLOCK*);
void ReleaseSRWLockShared(SRWLOCK*);
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE*, SRWLOCK*, DWORD milliseconds, ULONG flags);
BOOL TryEnterCriticalSection(CRITICAL_SECTION*);
void WakeConditionVariable(CONDITION_VARIABLE*);

// memory.cpp
HANDLE GetProcessHeap(void);
void GetSystemInfo(SYSTEM_INFO*);
void GlobalMemoryStatus(MEMORYSTATUS*);
BOOL HeapDestroy(HANDLE);
BOOL IsBadReadPtr(const void*, UINT_PTR bytes);
LPVOID KernelHeapAlloc(HANDLE, DWORD flags, SIZE_T bytes);
BOOL KernelHeapFree(HANDLE, DWORD flags, LPVOID);
LPVOID KernelVirtualAlloc(LPVOID, SIZE_T bytes, DWORD kind, DWORD protection);
BOOL KernelVirtualFree(LPVOID, SIZE_T bytes, DWORD kind);
BOOL VirtualProtect(LPVOID, SIZE_T bytes, DWORD protection, LPDWORD before);
SIZE_T VirtualQuery(const void*, MEMORY_BASIC_INFORMATION*, SIZE_T);

// overlapped.cpp
BOOL GetOverlappedResult(HANDLE, OVERLAPPED*, LPDWORD bytes, BOOL wait);
BOOL ReadFileEx(HANDLE, LPVOID to, DWORD bytes, OVERLAPPED*, LPOVERLAPPED_COMPLETION_ROUTINE);

// sync_objects.cpp
HANDLE CreateEventA(SECURITY_ATTRIBUTES*, BOOL stays_set, BOOL is_set, LPCSTR);
HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES*, LONG count, LONG most, LPCSTR);
HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES*, LPCWSTR, DWORD flags, DWORD access);
BOOL ReleaseSemaphore(HANDLE, LONG by, LONG* before);
BOOL ResetEvent(HANDLE);
BOOL SetEvent(HANDLE);
BOOL SetWaitableTimer(HANDLE, const LARGE_INTEGER* due, LONG every, PTIMERAPCROUTINE, LPVOID argument, BOOL wake_up);

// text.cpp
int WideCharToMultiByte(UINT code_page, DWORD flags, LPCWSTR, int length, char* to, int room, LPCSTR instead,
                        BOOL* used_instead);

// threads.cpp
__attribute__((noreturn)) void ExitThread(DWORD code);
DWORD GetThreadId(HANDLE);
int GetThreadPriority(HANDLE);
HANDLE KernelCreateThread(SECURITY_ATTRIBUTES*, SIZE_T stack, LPTHREAD_START_ROUTINE, LPVOID, DWORD flags, LPDWORD id);
BOOL QueryThreadCycleTime(HANDLE, ULONG64*);
DWORD ResumeThread(HANDLE);
BOOL SetThreadPriority(HANDLE, int);
BOOL SetThreadPriorityBoost(HANDLE, BOOL off);
DWORD SuspendThread(HANDLE);

// wait.cpp
DWORD QueueUserAPC(PAPCFUNC, HANDLE thread, ULONG_PTR);
void Sleep(DWORD milliseconds);
DWORD SleepEx(DWORD milliseconds, BOOL alertable);
DWORD WaitForMultipleObjects(DWORD count, const HANDLE*, BOOL all, DWORD milliseconds);
DWORD WaitForMultipleObjectsEx(DWORD count, const HANDLE*, BOOL all, DWORD milliseconds, BOOL alertable);
DWORD WaitForSingleObject(HANDLE, DWORD milliseconds);
DWORD WaitForSingleObjectEx(HANDLE, DWORD milliseconds, BOOL alertable);
void jet2_yield_processor(void);

// win32_misc.cpp and log.cpp
BOOL CopyRect(RECT* to, const RECT*);
BOOL MessageBeep(UINT);
void OutputDebugStringA(LPCSTR);
BOOL SetRect(RECT*, int left, int top, int right, int bottom);
char* _gcvt(double, int digits, char* to);
char* lstrcatA(char* to, LPCSTR);
int lstrcmpA(LPCSTR, LPCSTR);
int lstrcmpiA(LPCSTR, LPCSTR);
char* lstrcpyA(char* to, LPCSTR);
int lstrlenA(LPCSTR);
int wsprintfA(char* to, LPCSTR format, ...);
int wvsprintfA(char* to, LPCSTR format, va_list);

#ifdef __cplusplus
}
#endif

// The game's units call these by Windows' names and mean the host's own (host/xapi_names.cpp has them); a unit that
// includes this header means the platform layer's.
#define CreateThread KernelCreateThread
#define HeapAlloc KernelHeapAlloc
#define HeapFree KernelHeapFree
#define ReadFile KernelReadFile
#define VirtualAlloc KernelVirtualAlloc
#define VirtualFree KernelVirtualFree
#define WriteFile KernelWriteFile

// A short sleep and not the processor's "yield": a thread of fixed priority never leaves its core to one of lower
// priority unless it blocks (System Internals Guide, "Thread management").
#define YieldProcessor() jet2_yield_processor()
