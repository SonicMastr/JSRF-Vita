#pragma once
// Raw disk and volume access (spec M2 §4.5). XAPI's XMountUtilityDrive (0x00146766) sets up the cache partition
// through the disk itself, not through files:
//   - XapiSelectCachePartition (0x00146562) opens "\Device\Harddisk0\Partition0", the whole disk, and reads and
//     writes the cache-partition table at offset 0x800;
//   - the format, xapi__FUN_0014AF17 (0x0014AF17), opens the raw volume "\Device\Harddisk0\Partition<n>", asks the
//     disk for its geometry and size, writes a FATX superblock, FAT and root directory from offset 0, and sends
//     FSCTL_DISMOUNT_VOLUME.
// The Namespace tells a raw volume (ResolvedPath::raw_volume) from the device's root directory. This file's
// functions give the raw File objects (FileObject::raw_volume) their behavior:
//   - Partition0 is backed by the host file <userdata>/partition0.bin. Reads past its end return zeros and writes
//     extend it, so the table survives between runs.
//   - The raw volume of partitions 1 and 3-5 reads zeros and discards writes, but remembers that something was
//     written. A FSCTL_DISMOUNT_VOLUME after that is the end of a format: the partition's host folder is emptied.
//   - The raw volume of the disc reads zeros and refuses writes.
#include <cstdint>

#include "io_file.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// The geometry reported for every raw device. Nothing reads these but the Cylinders * TracksPerCylinder *
// SectorsPerTrack * BytesPerSector product, which has to cover the device. 255 heads and 63 sectors per track are
// the conventional values of the PC partition scheme the Xbox disk also uses.
constexpr uint32_t kFixedMedia = 12;          // MEDIA_TYPE FixedMedia
constexpr uint32_t kTracksPerCylinder = 255;
constexpr uint32_t kSectorsPerTrack = 63;

// Opens the device itself into `f` (called by NtCreateFile / NtOpenFile when the path names a raw volume). Disk
// devices are never created, truncated, deleted on close or opened as directories.
NTSTATUS open_raw_volume(FileObject& f, ACCESS_MASK access, ULONG disposition, ULONG options, ULONG_PTR& information);

// NtReadFile / NtWriteFile on a raw File object. The caller holds f.lock and has already checked that the handle
// can be written. Both complete synchronously through complete_io.
// `buffer` is the guest's buffer, by its guest address.
NTSTATUS raw_read(KernelState& k, FileObject& f, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                  xmem::GuestPtr<IO_STATUS_BLOCK> iosb, PVOID buffer, ULONG length, const LARGE_INTEGER* byte_offset);
NTSTATUS raw_write(KernelState& k, FileObject& f, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                   xmem::GuestPtr<IO_STATUS_BLOCK> iosb, PVOID buffer, ULONG length, const LARGE_INTEGER* byte_offset);

}  // namespace xkrnl::detail
