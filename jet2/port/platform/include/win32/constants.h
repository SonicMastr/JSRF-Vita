// The numbers of Windows' interface that a caller or the platform layer names, by what they are given to.
#pragma once

#ifndef NULL
#define NULL 0
#endif
#ifndef TRUE
#define FALSE 0
#define TRUE 1
#endif

#define MAX_PATH 260

// -------- results
#define SUCCEEDED(result) ((HRESULT)(result) >= 0)
#define FAILED(result) (!SUCCEEDED(result))
#define S_OK 0
#define E_INVALIDARG ((HRESULT)0x80070057)
#define E_FAIL ((HRESULT)0x80004005)

// GetLastError: nothing wrong, then in the alphabet's order
#define ERROR_SUCCESS 0
#define ERROR_ACCESS_DENIED 5
#define ERROR_ALREADY_EXISTS 183
#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_DIR_NOT_EMPTY 145
#define ERROR_DISK_FULL 112
#define ERROR_ENVVAR_NOT_FOUND 203
#define ERROR_FILE_EXISTS 80
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_GEN_FAILURE 31
#define ERROR_HANDLE_EOF 38
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_INVALID_ADDRESS 487
#define ERROR_INVALID_HANDLE 6
#define ERROR_INVALID_PARAMETER 87
#define ERROR_IO_INCOMPLETE 996
#define ERROR_IO_PENDING 997
#define ERROR_NEGATIVE_SEEK 131
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_NOT_SUPPORTED 50
#define ERROR_NO_MORE_FILES 18
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_TIMEOUT 1460
#define ERROR_TOO_MANY_POSTS 298

// -------- CreateFileW
#define INVALID_HANDLE_VALUE ((HANDLE)~(ULONG_PTR)0)
// access
#define GENERIC_ALL (1u << 28)
#define GENERIC_WRITE (1u << 30)
#define GENERIC_READ (1u << 31)
// who else may open it
#define FILE_SHARE_READ 1
// what becomes of a file that is there, or is not
#define OPEN_EXISTING 3      // it has to be there
#define TRUNCATE_EXISTING 5  // it has to be there, and is emptied
#define CREATE_NEW 1         // it must not be there
#define CREATE_ALWAYS 2      // it is emptied or made
#define OPEN_ALWAYS 4        // it is taken as it is or made
// how it is read
#define FILE_FLAG_DELETE_ON_CLOSE (1u << 26)
#define FILE_FLAG_NO_BUFFERING (1u << 29)
#define FILE_FLAG_OVERLAPPED (1u << 30)

// -------- other file functions
#define INVALID_FILE_ATTRIBUTES (~0u)
#define FILE_ATTRIBUTE_NORMAL 0x80  // none of the others
#define FILE_ATTRIBUTE_ARCHIVE 0x20
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_HIDDEN 0x2
#define FILE_ATTRIBUTE_READONLY 0x1
#define INVALID_FILE_SIZE (~0u)
#define INVALID_SET_FILE_POINTER (~0u)
enum { FILE_BEGIN, FILE_CURRENT, FILE_END };  // where SetFilePointer counts from
#define MOVEFILE_REPLACE_EXISTING 1
#define STATUS_PENDING 259  // OVERLAPPED's Internal until the transfer is done

// -------- waits
#define INFINITE (~0u)
#define MAXIMUM_WAIT_OBJECTS 64
#define WAIT_OBJECT_0 0u  // and the object's number
#define WAIT_ABANDONED 128u
#define WAIT_IO_COMPLETION 192u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED (~0u)

// -------- threads and handles
#define CREATE_SUSPENDED 4
#define STILL_ACTIVE 259
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_ERROR_RETURN 0x7FFFFFFF
#define DUPLICATE_SAME_ACCESS 2
#define DUPLICATE_CLOSE_SOURCE 1
#define CREATE_WAITABLE_TIMER_MANUAL_RESET 1
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#define TIMER_ALL_ACCESS 0x1F0003
#define CONDITION_VARIABLE_LOCKMODE_SHARED 1

// -------- memory
#define MEM_RESERVE 0x2000
#define MEM_COMMIT 0x1000
#define MEM_DECOMMIT 0x4000
#define MEM_RELEASE 0x8000
#define MEM_TOP_DOWN 0x100000
#define MEM_WRITE_WATCH 0x200000
#define WRITE_WATCH_FLAG_RESET 1
// what VirtualQuery says of a region, besides reserved and committed
#define MEM_FREE 0x10000
#define MEM_PRIVATE 0x20000
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_READWRITE 4
#define PAGE_READONLY 2
#define PAGE_NOACCESS 1
#define HEAP_ZERO_MEMORY 8

// -------- the rest
#define CP_ACP 0
#define CP_UTF8 65001
#define MB_OK 0

// parts of a number, and a number from parts
#define LOBYTE(number) ((BYTE)(number))
#define HIBYTE(number) ((BYTE)((DWORD_PTR)(number) >> 8))
#define LOWORD(number) ((WORD)(DWORD_PTR)(number))
#define HIWORD(number) ((WORD)((DWORD_PTR)(number) >> 16))
#define MAKEWORD(low, high) ((WORD)((BYTE)(low) | (BYTE)(high) << 8))
#define MAKELONG(low, high) ((LONG)((WORD)(low) | (DWORD)(WORD)(high) << 16))
