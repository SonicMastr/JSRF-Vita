#pragma once
// Constants of the Xbox I/O functions. They have the NT names and values, some of which <windows.h> also defines as
// macros, so this header must not meet <windows.h>.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// NtCreateFile CreateDisposition.
constexpr ULONG FILE_SUPERSEDE = 0;      // replace the file if it exists, else create it
constexpr ULONG FILE_OPEN = 1;           // open; fail if missing
constexpr ULONG FILE_CREATE = 2;         // create; fail if it exists
constexpr ULONG FILE_OPEN_IF = 3;        // open, or create if missing
constexpr ULONG FILE_OVERWRITE = 4;      // open and empty; fail if missing
constexpr ULONG FILE_OVERWRITE_IF = 5;   // open and empty, or create if missing

// IO_STATUS_BLOCK.Information after a successful NtCreateFile.
constexpr ULONG_PTR FILE_SUPERSEDED = 0;
constexpr ULONG_PTR FILE_OPENED = 1;
constexpr ULONG_PTR FILE_CREATED = 2;
constexpr ULONG_PTR FILE_OVERWRITTEN = 3;

// CreateOptions / OpenOptions.
constexpr ULONG FILE_DIRECTORY_FILE = 0x00000001;
constexpr ULONG FILE_SYNCHRONOUS_IO_ALERT = 0x00000010;
constexpr ULONG FILE_SYNCHRONOUS_IO_NONALERT = 0x00000020;
constexpr ULONG FILE_NON_DIRECTORY_FILE = 0x00000040;
constexpr ULONG FILE_DELETE_ON_CLOSE = 0x00001000;

// Access rights.
constexpr ACCESS_MASK FILE_READ_DATA = 0x0001;
constexpr ACCESS_MASK FILE_WRITE_DATA = 0x0002;
constexpr ACCESS_MASK FILE_APPEND_DATA = 0x0004;
constexpr ACCESS_MASK FILE_WRITE_EA = 0x0010;
constexpr ACCESS_MASK FILE_WRITE_ATTRIBUTES = 0x0100;
constexpr ACCESS_MASK DELETE = 0x00010000;
constexpr ACCESS_MASK SYNCHRONIZE = 0x00100000;
constexpr ACCESS_MASK GENERIC_ALL = 0x10000000;
constexpr ACCESS_MASK GENERIC_WRITE = 0x40000000;
constexpr ACCESS_MASK GENERIC_READ = 0x80000000;

constexpr ULONG FILE_SHARE_READ = 0x1;
constexpr ULONG FILE_SHARE_WRITE = 0x2;

constexpr ULONG FILE_ATTRIBUTE_READONLY = 0x01;
constexpr ULONG FILE_ATTRIBUTE_DIRECTORY = 0x10;
constexpr ULONG FILE_ATTRIBUTE_NORMAL = 0x80;

// FILE_INFORMATION_CLASS values used here (the NT numbering, which the Xbox shares).
constexpr ULONG FileDirectoryInformation = 1;
constexpr ULONG FileBasicInformation = 4;
constexpr ULONG FileStandardInformation = 5;
constexpr ULONG FileRenameInformation = 10;
constexpr ULONG FileDispositionInformation = 13;
constexpr ULONG FilePositionInformation = 14;
constexpr ULONG FileAllocationInformation = 19;
constexpr ULONG FileEndOfFileInformation = 20;
constexpr ULONG FileNetworkOpenInformation = 34;

// FS_INFORMATION_CLASS values used here.
constexpr ULONG FileFsSizeInformation = 3;
constexpr ULONG FileFsFullSizeInformation = 7;

// ByteOffset.QuadPart that means "use the file position" (LowPart FILE_USE_FILE_POINTER_POSITION = 0xFFFFFFFE,
// HighPart -1).
constexpr int64_t kUseFilePointerPosition = -2;

// OBJECT_ATTRIBUTES.RootDirectory value for the DOS devices directory "\??" (the XDK's ObDosDevicesDirectory()).
// XAPI's CreateFile, FindFirstFile and GetDiskFreeSpaceEx pass it with a name like "D:\dir\file"
// (xapi__FUN_001455A3 at 0x001455A3: local_24 = 0xFFFFFFFD).
inline HANDLE dos_devices_directory() {
    return reinterpret_cast<HANDLE>(intptr_t(-3));
}

}  // namespace xkrnl
