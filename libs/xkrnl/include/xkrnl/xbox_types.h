#pragma once
// Xbox kernel types and structures, laid out exactly as in the XDK 4134 kernel headers (spec M2 §4). Each structure
// has static_asserts on its size and field offsets, which hold on every host: a pointer the guest can see is a 32-bit
// guest address (spec M14-D2), an xmem::GuestPtr<T> field or an xmem::GuestAddr value, converted to a host pointer
// with xmem::host where the kernel follows it.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "xkrnl/callconv.h"

namespace xkrnl {

// ---- Scalar types --------------------------------------------------------------------------------------------
using NTSTATUS = int32_t;
using BOOLEAN = uint8_t;
using UCHAR = uint8_t;
using CCHAR = int8_t;
using CSHORT = int16_t;
using USHORT = uint16_t;
using LONG = int32_t;
using ULONG = uint32_t;
// Pointer-sized on the Xbox, so 32 bits on every host (spec M14-D2).
using ULONG_PTR = uint32_t;
using SIZE_T = uint32_t;
using ACCESS_MASK = uint32_t;
using KIRQL = uint8_t;
using KPROCESSOR_MODE = int8_t;
constexpr KPROCESSOR_MODE kKernelMode = 0;   // the XDK's KernelMode and UserMode
constexpr KPROCESSOR_MODE kUserMode = 1;
// A handle: a small number from the handle table (ob.cpp), or a pseudo-handle such as -2 (the current thread).
using HANDLE = uint32_t;
// An untyped guest address: an object's body, a buffer, or a value the kernel only passes on (a DPC's context).
using PVOID = xmem::GuestAddr;

// TRUE and FALSE as the XDK spells them. <windows.h> defines both as macros with the same values; when it is
// included first, these are skipped.
#ifndef FALSE
constexpr BOOLEAN FALSE = 0;
#endif
#ifndef TRUE
constexpr BOOLEAN TRUE = 1;
#endif
// The IRQL levels have the same values and names as the macros <windows.h> (winnt.h) defines, so they are skipped
// the same way when it is included first (the x86-only files under src/x86/ and their tests do that).
#ifndef PASSIVE_LEVEL
constexpr KIRQL PASSIVE_LEVEL = 0;
#endif
#ifndef APC_LEVEL
constexpr KIRQL APC_LEVEL = 1;
#endif
#ifndef DISPATCH_LEVEL
constexpr KIRQL DISPATCH_LEVEL = 2;
#endif

// ---- Basic structures ----------------------------------------------------------------------------------------

// LARGE_INTEGER: a signed 64-bit value. The XDK declares a union with LowPart/HighPart; only QuadPart is used here,
// and the layout (8 bytes, 8-byte aligned) is the same.
struct LARGE_INTEGER {
    int64_t QuadPart;
};

struct LIST_ENTRY {
    xmem::GuestPtr<LIST_ENTRY> Flink;
    xmem::GuestPtr<LIST_ENTRY> Blink;
};

// STRING, also called ANSI_STRING and OBJECT_STRING: counted 8-bit characters, not necessarily NUL-terminated.
struct STRING {
    USHORT Length;          // bytes in use
    USHORT MaximumLength;   // bytes in Buffer
    xmem::GuestPtr<char> Buffer;
};
using ANSI_STRING = STRING;
using OBJECT_STRING = STRING;

// OBJECT_ATTRIBUTES (Xbox version): unlike NT, there is no Length, SecurityDescriptor or SecurityQualityOfService.
struct OBJECT_ATTRIBUTES {
    HANDLE RootDirectory;
    xmem::GuestPtr<OBJECT_STRING> ObjectName;
    ULONG Attributes;
};
constexpr ULONG OBJ_CASE_INSENSITIVE = 0x40;

// IO_STATUS_BLOCK. The XDK's first member is a union of NTSTATUS Status and PVOID Pointer; only Status is used.
struct IO_STATUS_BLOCK {
    NTSTATUS Status;
    ULONG_PTR Information;
};

// ---- Callbacks the guest hands to the kernel ------------------------------------------------------------------
// The address of a guest routine, or a host routine's id (spec M14-D5: xkrnl::host_routine). The kernel calls one
// through call_routine (kernel.h) with its dwords; each is stdcall:
//   PIO_APC_ROUTINE(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG Reserved);
//   PKDEFERRED_ROUTINE(KDPC* Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2);
//   PKSTART_ROUTINE(PVOID StartContext);
//   PKSYSTEM_ROUTINE(PKSTART_ROUTINE StartRoutine, PVOID StartContext).
using PIO_APC_ROUTINE = xmem::GuestAddr;
using PKDEFERRED_ROUTINE = xmem::GuestAddr;
using PKSTART_ROUTINE = xmem::GuestAddr;
using PKSYSTEM_ROUTINE = xmem::GuestAddr;

// ---- Dispatcher objects ---------------------------------------------------------------------------------------

// DISPATCHER_HEADER: the start of every object a thread can wait on.
struct DISPATCHER_HEADER {
    UCHAR Type;          // a KOBJECTS value
    UCHAR Absolute;
    UCHAR Size;          // object size in dwords
    UCHAR Inserted;
    LONG SignalState;    // > 0 means signaled
    LIST_ENTRY WaitListHead;
};

// XDK KOBJECTS values JSRF's imports can create or initialize (spec M2 §4.1 "Types").
enum KOBJECTS : UCHAR {
    EventNotificationObject = 0,
    EventSynchronizationObject = 1,
    ThreadObject = 6,
    TimerNotificationObject = 8,
    TimerSynchronizationObject = 9,
    DpcObject = 19,
};

// NtCreateEvent's EventType. The values equal the event KOBJECTS above.
enum EVENT_TYPE : ULONG { NotificationEvent = 0, SynchronizationEvent = 1 };
// NtWaitForMultipleObjectsEx's WaitType.
enum WAIT_TYPE : ULONG { WaitAll = 0, WaitAny = 1 };
// KeInitializeTimerEx's Type: added to TimerNotificationObject to give the KOBJECTS value.
enum TIMER_TYPE : ULONG { NotificationTimer = 0, SynchronizationTimer = 1 };
// MAXIMUM_WAIT_OBJECTS in the XDK; renamed because <windows.h> defines that name as a macro.
constexpr ULONG kMaximumWaitObjects = 64;

struct KEVENT {
    DISPATCHER_HEADER Header;
};

struct KDPC {
    CSHORT Type;                // DpcObject
    BOOLEAN Inserted;           // queued and not yet run
    UCHAR Padding;
    LIST_ENTRY DpcListEntry;
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID DeferredContext;
    PVOID SystemArgument1;
    PVOID SystemArgument2;
};

struct KTIMER {
    DISPATCHER_HEADER Header;
    uint64_t DueTime;           // interrupt time (100 ns, monotonic) at which it expires
    LIST_ENTRY TimerListEntry;
    xmem::GuestPtr<KDPC> Dpc;   // queued when it expires; may be null
    LONG Period;                // milliseconds between expiries; 0 = once
};

// RTL_CRITICAL_SECTION (Xbox version): a synchronization event followed by NT-style counters.
struct RTL_CRITICAL_SECTION {
    DISPATCHER_HEADER Synchronization;   // a synchronization event; waiters block on it
    LONG LockCount;                      // -1 when free; otherwise unmatched Enters (owner re-entries included) minus 1
    LONG RecursionCount;
    HANDLE OwningThread;                 // the owner's KTHREAD
};

// TIME_FIELDS: a broken-down time (RtlTimeToTimeFields). Weekday: 0 = Sunday. XAPI copies it field by field into a
// SYSTEMTIME, with Weekday (+0x0E here) landing at wDayOfWeek (+4) (Ghidra: xapi__FUN_00147750 at 0x00147750).
struct TIME_FIELDS {
    CSHORT Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday;
};

// XBE_SECTION_HEADER (the XDK's XBEIMAGE_SECTION in xbeimage.h; the plan names it XBE_SECTION_HEADER): one entry of the
// XBE's section table, 0x38 bytes each, at 0x10348 + 0x38 * index in the guest (spec M2 §3.2). XAPI's section handle
// (XGetSectionHandle) is a pointer to one of these. Ghidra, default.xbe: XGetSectionHandle (FUN_0014B6C4) reads the
// count at [0x1011C] and the table pointer at [0x10120] (= 0x00010348), steps through it with `IMUL ESI,ESI,0x38` at
// 0x0014B6E8 and `ADD EDI,0x38` at 0x0014B70C, and compares the section name read from +0x14 (0x0014B6EF). The file
// bytes at 0x10348 show +0x18 = 0 and the head/tail USHORT pointers at +0x1C / +0x20; section n's tail pointer is
// section n+1's head pointer. The address fields are guest virtual addresses, kept as 32-bit integers so the layout
// (and the static_asserts below) are the same on any host.
struct XBE_SECTION_HEADER {
    // Flag bits, as this XBE's sections use them (public XBE format notes): 0x01 writable, 0x02 preload (loaded before
    // the entry point), 0x04 executable, 0x08 inserted file (the section holds a file such as $$XTIMAGE), 0x10 head
    // page read-only, 0x20 tail page read-only.
    ULONG SectionFlags;
    ULONG VirtualAddress;             // where the section is loaded
    ULONG VirtualSize;
    ULONG PointerToRawData;
    ULONG SizeOfRawData;
    ULONG SectionNameAddress;         // +0x14: VA of the NUL-terminated name
    ULONG SectionReferenceCount;      // +0x18: XeLoadSection / XeUnloadSection count; 0 = not loaded
    ULONG HeadSharedPageReferenceCountAddress;   // +0x1C: VA of a USHORT: loads of the section's first (shared) page
    ULONG TailSharedPageReferenceCountAddress;   // +0x20: VA of a USHORT: loads of its last (shared) page
    UCHAR SectionDigest[20];
};

// XBOX_HARDWARE_INFO (the XboxHardwareInfo data export, 8 bytes per libs/xkrnl/src/exports.cpp).
struct XBOX_HARDWARE_INFO {
    ULONG Flags;
    UCHAR GpuRevision;
    UCHAR McpRevision;
    UCHAR Reserved[2];
};

// ---- Objects --------------------------------------------------------------------------------------------------

// OBJECT_TYPE. Only the address matters here: it is the type's identity. The guest never calls the procedures.
struct OBJECT_TYPE {
    PVOID AllocateProcedure;
    PVOID FreeProcedure;
    PVOID CloseProcedure;
    PVOID DeleteProcedure;
    PVOID ParseProcedure;
    PVOID DefaultObject;
    ULONG PoolTag;
};

// OBJECT_HEADER: sits right before every object body.
struct OBJECT_HEADER {
    LONG PointerCount;
    LONG HandleCount;
    xmem::GuestPtr<OBJECT_TYPE> Type;
    ULONG Flags;
};

// ---- Memory ---------------------------------------------------------------------------------------------------

// MEMORY_BASIC_INFORMATION: what NtQueryVirtualMemory reports about a run of pages.
struct MEMORY_BASIC_INFORMATION {
    PVOID BaseAddress;
    PVOID AllocationBase;
    ULONG AllocationProtect;
    SIZE_T RegionSize;
    ULONG State;     // MEM_COMMIT, MEM_RESERVE or MEM_FREE
    ULONG Protect;   // PAGE_* (committed pages only)
    ULONG Type;      // MEM_PRIVATE, or 0 for free memory
};

// ---- File information (NtQuery/SetInformationFile, NtQueryDirectoryFile, NtQueryVolumeInformationFile) ----
// Times are LARGE_INTEGERs in 100 ns since 1601-01-01 UTC. Names are 8-bit characters on the Xbox (OCHAR): XAPI's
// FindFirstFile copy (xapi__FUN_00145E12, 0x00145E12) moves FileNameLength bytes from offset 0x40 byte by byte.

struct FILE_BASIC_INFORMATION {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime;
    ULONG FileAttributes;
};
struct FILE_STANDARD_INFORMATION {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
};
struct FILE_POSITION_INFORMATION {
    LARGE_INTEGER CurrentByteOffset;
};
struct FILE_END_OF_FILE_INFORMATION {
    LARGE_INTEGER EndOfFile;
};
struct FILE_ALLOCATION_INFORMATION {
    LARGE_INTEGER AllocationSize;
};
struct FILE_DISPOSITION_INFORMATION {
    BOOLEAN DeleteFile;
};
// Xbox version: the new name is an OBJECT_STRING, not an inline wide-character array as on NT.
struct FILE_RENAME_INFORMATION {
    BOOLEAN ReplaceIfExists;
    HANDLE RootDirectory;
    OBJECT_STRING FileName;
};
struct FILE_NETWORK_OPEN_INFORMATION {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, AllocationSize, EndOfFile;
    ULONG FileAttributes;
};
struct FILE_DIRECTORY_INFORMATION {
    ULONG NextEntryOffset;
    ULONG FileIndex;
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, EndOfFile, AllocationSize;
    ULONG FileAttributes;
    ULONG FileNameLength;   // bytes
    char FileName[1];       // FileNameLength characters, not NUL-terminated
};
struct FILE_FS_SIZE_INFORMATION {
    LARGE_INTEGER TotalAllocationUnits, AvailableAllocationUnits;
    ULONG SectorsPerAllocationUnit, BytesPerSector;
};
struct FILE_FS_FULL_SIZE_INFORMATION {
    LARGE_INTEGER TotalAllocationUnits, CallerAvailableAllocationUnits, ActualAvailableAllocationUnits;
    ULONG SectorsPerAllocationUnit, BytesPerSector;
};

// ---- Disk IOCTL output (NtDeviceIoControlFile) ----

// DISK_GEOMETRY, the output of IOCTL_DISK_GET_DRIVE_GEOMETRY. xapi__FUN_0014AF17 (0x0014AF17) passes a 0x18-byte
// buffer and reads BytesPerSector at +0x14.
struct DISK_GEOMETRY {
    LARGE_INTEGER Cylinders;
    ULONG MediaType;   // MEDIA_TYPE: FixedMedia (12) for a hard disk
    ULONG TracksPerCylinder;
    ULONG SectorsPerTrack;
    ULONG BytesPerSector;
};

// PARTITION_INFORMATION, the output of IOCTL_DISK_GET_PARTITION_INFO. xapi__FUN_0014AF17 passes a 0x20-byte buffer
// and reads PartitionLength (a LARGE_INTEGER at +8).
struct PARTITION_INFORMATION {
    LARGE_INTEGER StartingOffset;
    LARGE_INTEGER PartitionLength;
    ULONG HiddenSectors;
    ULONG PartitionNumber;
    UCHAR PartitionType;
    BOOLEAN BootIndicator;
    BOOLEAN RecognizedPartition;
    BOOLEAN RewritePartition;
};

static_assert(sizeof(XBE_SECTION_HEADER) == 0x38 && offsetof(XBE_SECTION_HEADER, VirtualAddress) == 4 &&
                  offsetof(XBE_SECTION_HEADER, SectionNameAddress) == 0x14 &&
                  offsetof(XBE_SECTION_HEADER, SectionReferenceCount) == 0x18 &&
                  offsetof(XBE_SECTION_HEADER, HeadSharedPageReferenceCountAddress) == 0x1C &&
                  offsetof(XBE_SECTION_HEADER, TailSharedPageReferenceCountAddress) == 0x20 &&
                  offsetof(XBE_SECTION_HEADER, SectionDigest) == 0x24, "XBE_SECTION_HEADER");

static_assert(sizeof(LARGE_INTEGER) == 8 && alignof(LARGE_INTEGER) == 8, "LARGE_INTEGER");
static_assert(sizeof(LIST_ENTRY) == 8, "LIST_ENTRY");
static_assert(sizeof(STRING) == 8 && offsetof(STRING, Buffer) == 4, "STRING");
static_assert(sizeof(OBJECT_ATTRIBUTES) == 12 && offsetof(OBJECT_ATTRIBUTES, ObjectName) == 4 &&
                  offsetof(OBJECT_ATTRIBUTES, Attributes) == 8, "OBJECT_ATTRIBUTES");
static_assert(sizeof(IO_STATUS_BLOCK) == 8 && offsetof(IO_STATUS_BLOCK, Information) == 4, "IO_STATUS_BLOCK");
static_assert(sizeof(DISPATCHER_HEADER) == 16 && offsetof(DISPATCHER_HEADER, SignalState) == 4 &&
                  offsetof(DISPATCHER_HEADER, WaitListHead) == 8, "DISPATCHER_HEADER");
static_assert(sizeof(KEVENT) == 16, "KEVENT");
static_assert(sizeof(KDPC) == 28 && offsetof(KDPC, DpcListEntry) == 4 && offsetof(KDPC, DeferredRoutine) == 0x0C &&
                  offsetof(KDPC, SystemArgument2) == 0x18, "KDPC");
static_assert(sizeof(KTIMER) == 40 && offsetof(KTIMER, DueTime) == 0x10 && offsetof(KTIMER, TimerListEntry) == 0x18 &&
                  offsetof(KTIMER, Dpc) == 0x20 && offsetof(KTIMER, Period) == 0x24, "KTIMER");
static_assert(sizeof(RTL_CRITICAL_SECTION) == 28 && offsetof(RTL_CRITICAL_SECTION, LockCount) == 0x10 &&
                  offsetof(RTL_CRITICAL_SECTION, RecursionCount) == 0x14 &&
                  offsetof(RTL_CRITICAL_SECTION, OwningThread) == 0x18, "RTL_CRITICAL_SECTION");
static_assert(sizeof(TIME_FIELDS) == 16 && offsetof(TIME_FIELDS, Weekday) == 0x0E, "TIME_FIELDS");
static_assert(sizeof(XBOX_HARDWARE_INFO) == 8 && offsetof(XBOX_HARDWARE_INFO, GpuRevision) == 4 &&
                  offsetof(XBOX_HARDWARE_INFO, McpRevision) == 5, "XBOX_HARDWARE_INFO");
static_assert(sizeof(OBJECT_TYPE) == 0x1C && offsetof(OBJECT_TYPE, PoolTag) == 0x18, "OBJECT_TYPE");
static_assert(sizeof(OBJECT_HEADER) == 0x10 && offsetof(OBJECT_HEADER, Type) == 8, "OBJECT_HEADER: body at +0x10");
static_assert(sizeof(MEMORY_BASIC_INFORMATION) == 28 && offsetof(MEMORY_BASIC_INFORMATION, RegionSize) == 0x0C &&
                  offsetof(MEMORY_BASIC_INFORMATION, State) == 0x10 && offsetof(MEMORY_BASIC_INFORMATION, Type) == 0x18,
              "MEMORY_BASIC_INFORMATION");
static_assert(sizeof(FILE_BASIC_INFORMATION) == 40 && offsetof(FILE_BASIC_INFORMATION, FileAttributes) == 0x20,
              "FILE_BASIC_INFORMATION");
static_assert(sizeof(FILE_STANDARD_INFORMATION) == 24 && offsetof(FILE_STANDARD_INFORMATION, NumberOfLinks) == 0x10 &&
                  offsetof(FILE_STANDARD_INFORMATION, Directory) == 0x15, "FILE_STANDARD_INFORMATION");
static_assert(sizeof(FILE_POSITION_INFORMATION) == 8 && sizeof(FILE_END_OF_FILE_INFORMATION) == 8 &&
                  sizeof(FILE_ALLOCATION_INFORMATION) == 8 && sizeof(FILE_DISPOSITION_INFORMATION) == 1,
              "FILE_POSITION_INFORMATION, FILE_END_OF_FILE_INFORMATION, FILE_ALLOCATION_INFORMATION, FILE_DISPOSITION_INFORMATION");
static_assert(sizeof(FILE_RENAME_INFORMATION) == 16 && offsetof(FILE_RENAME_INFORMATION, FileName) == 8,
              "FILE_RENAME_INFORMATION");
static_assert(sizeof(FILE_NETWORK_OPEN_INFORMATION) == 56 &&
                  offsetof(FILE_NETWORK_OPEN_INFORMATION, FileAttributes) == 0x30, "FILE_NETWORK_OPEN_INFORMATION");
static_assert(offsetof(FILE_DIRECTORY_INFORMATION, FileAttributes) == 0x38 &&
                  offsetof(FILE_DIRECTORY_INFORMATION, FileName) == 0x40, "FILE_DIRECTORY_INFORMATION");
static_assert(sizeof(FILE_FS_SIZE_INFORMATION) == 24, "FILE_FS_SIZE_INFORMATION");
static_assert(sizeof(FILE_FS_FULL_SIZE_INFORMATION) == 32, "FILE_FS_FULL_SIZE_INFORMATION");
static_assert(sizeof(DISK_GEOMETRY) == 0x18 && offsetof(DISK_GEOMETRY, BytesPerSector) == 0x14, "DISK_GEOMETRY");
static_assert(sizeof(PARTITION_INFORMATION) == 0x20 && offsetof(PARTITION_INFORMATION, PartitionLength) == 8 &&
                  offsetof(PARTITION_INFORMATION, PartitionType) == 0x18, "PARTITION_INFORMATION");

}  // namespace xkrnl
