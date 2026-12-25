// Windows' structures, member for member as its documentation lists them: the game or the host reads and writes them.
// The names behind "struct" are its own too: C++ puts them into the linked names of the functions that take one.
#pragma once

#include "constants.h"
#include "types.h"

// -------- two halves of 64 bits
typedef union _LARGE_INTEGER {
    LONGLONG QuadPart;
    struct {
        DWORD LowPart;
        LONG HighPart;
    };
} LARGE_INTEGER;

typedef union _ULARGE_INTEGER {
    ULONGLONG QuadPart;
    struct {
        DWORD LowPart;
        DWORD HighPart;
    };
} ULARGE_INTEGER;

// Units of 100 ns since the year 1601.
typedef struct _FILETIME {
    DWORD dwLowDateTime;
    DWORD dwHighDateTime;
} FILETIME;

typedef struct _SYSTEMTIME {
    WORD wYear;
    WORD wMonth;      // 1 is January
    WORD wDayOfWeek;  // 0 is Sunday
    WORD wDay;
    WORD wHour;
    WORD wMinute;
    WORD wSecond;
    WORD wMilliseconds;
} SYSTEMTIME;

// -------- files
// A transfer that goes on while its caller does. Internal is STATUS_PENDING until it is done.
typedef struct _OVERLAPPED {
    ULONG_PTR Internal;
    ULONG_PTR InternalHigh;  // the bytes that were moved
    DWORD Offset;
    DWORD OffsetHigh;
    HANDLE hEvent;
} OVERLAPPED;

typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA;
typedef enum { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;

// What a search found, for a kind of character. (Nothing here gives cAlternateFileName, the 8.3 name.)
#define JET2_FIND_DATA(tag, Character)    \
    struct tag {                          \
        DWORD dwFileAttributes;           \
        FILETIME ftCreationTime;          \
        FILETIME ftLastAccessTime;        \
        FILETIME ftLastWriteTime;         \
        DWORD nFileSizeHigh;              \
        DWORD nFileSizeLow;               \
        DWORD dwReserved0;                \
        DWORD dwReserved1;                \
        Character cFileName[MAX_PATH];    \
        Character cAlternateFileName[14]; \
    }
typedef JET2_FIND_DATA(_WIN32_FIND_DATAA, char) WIN32_FIND_DATAA;
typedef JET2_FIND_DATA(_WIN32_FIND_DATAW, wchar_t) WIN32_FIND_DATAW;

// -------- threads and locks
typedef struct _SECURITY_ATTRIBUTES {
    DWORD nLength;
    LPVOID lpSecurityDescriptor;
    BOOL bInheritHandle;
} SECURITY_ATTRIBUTES;

// The game has these inside its own objects, so the size and the places are the XDK's: four words that the Xbox's kernel
// waits on and nothing here touches, then the counts. The lock is LockCount (locks.cpp): 0 free, 1 held, 2 held and
// waited for. So a section of zeros is a free one, initialized or not, and the game does enter some that it never
// initialized.
typedef struct _RTL_CRITICAL_SECTION {
    ULONG_PTR kernel_event[4];
    LONG LockCount;
    LONG RecursionCount;
    HANDLE OwningThread;
} CRITICAL_SECTION;

// Both are a word that is zero to begin with.
typedef struct {
    LPVOID Ptr;
} SRWLOCK, CONDITION_VARIABLE;
#define SRWLOCK_INIT {NULL}
#define CONDITION_VARIABLE_INIT {NULL}

typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
typedef void (*PAPCFUNC)(ULONG_PTR);
typedef void (*PTIMERAPCROUTINE)(LPVOID argument, DWORD due_low, DWORD due_high);
typedef void (*LPOVERLAPPED_COMPLETION_ROUTINE)(DWORD error, DWORD bytes, OVERLAPPED*);

// -------- memory and the machine
typedef struct _MEMORY_BASIC_INFORMATION {
    LPVOID BaseAddress;
    LPVOID AllocationBase;
    DWORD AllocationProtect;
    SIZE_T RegionSize;
    DWORD State;
    DWORD Protect;
    DWORD Type;
} MEMORY_BASIC_INFORMATION;

typedef struct _MEMORYSTATUS {
    DWORD dwLength;
    DWORD dwMemoryLoad;  // percent
    SIZE_T dwTotalPhys;
    SIZE_T dwAvailPhys;
    SIZE_T dwTotalPageFile;
    SIZE_T dwAvailPageFile;
    SIZE_T dwTotalVirtual;
    SIZE_T dwAvailVirtual;
} MEMORYSTATUS;

typedef struct _SYSTEM_INFO {
    DWORD dwPageSize;
    LPVOID lpMinimumApplicationAddress;
    LPVOID lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors;
    DWORD dwProcessorType;
    DWORD dwAllocationGranularity;
    WORD wProcessorLevel;
    WORD wProcessorRevision;
} SYSTEM_INFO;

// -------- windows, identifiers and pictures
typedef struct tagPOINT {
    LONG x;
    LONG y;
} POINT;
typedef struct tagRECT {
    LONG left;
    LONG top;
    LONG right;   // the first column outside
    LONG bottom;  // the first row outside
} RECT;

typedef struct _GUID {
    DWORD Data1;
    WORD Data2;
    WORD Data3;
    BYTE Data4[8];
} GUID;

// The start of a .bmp file: this one has no padding before bfSize.
typedef struct __attribute__((packed, aligned(2))) tagBITMAPFILEHEADER {
    WORD bfType;  // "BM"
    DWORD bfSize;
    WORD bfReserved1;
    WORD bfReserved2;
    DWORD bfOffBits;  // where the pixels begin
} BITMAPFILEHEADER;
typedef struct tagBITMAPINFOHEADER {
    DWORD biSize;
    LONG biWidth;
    LONG biHeight;  // negative: the top row comes first
    WORD biPlanes;
    WORD biBitCount;
    DWORD biCompression;  // 0: none
    DWORD biSizeImage;
    LONG biXPelsPerMeter;
    LONG biYPelsPerMeter;
    DWORD biClrUsed;
    DWORD biClrImportant;
} BITMAPINFOHEADER;
