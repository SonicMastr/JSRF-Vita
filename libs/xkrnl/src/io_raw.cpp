// Raw disk and volume access: opening the device itself, reading and writing it, and the two control requests XAPI's
// cache-partition format sends (spec M2 §4.5, io_raw.h).
#include "io_raw.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "host_listing.h"
#include "io_constants.h"
#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// Opens (creating on the first use) the host file that holds the whole disk's bytes.
NTSTATUS open_disk_image(FileObject& f, bool write) {
    const size_t slash = f.host_path.find_last_of("/\\");
    if (slash != std::string::npos) xplat_mkdir(f.host_path.substr(0, slash).c_str());   // the userdata folder
    xplat_path_info info{};
    if (!xplat_stat(f.host_path.c_str(), &info)) {
        // XPLAT_CREATE_READ_WRITE makes the file, or would empty an existing one, which is why it is used only here.
        xplat_file* created = xplat_file_open(f.host_path.c_str(), XPLAT_CREATE_READ_WRITE);
        if (!created) return STATUS_ACCESS_DENIED;
        if (write) f.file = created;
        else xplat_file_close(created);
    }
    if (!f.file) f.file = xplat_file_open(f.host_path.c_str(), write ? XPLAT_OPEN_READ_WRITE : XPLAT_OPEN_READ);
    if (!f.file) return STATUS_ACCESS_DENIED;   // for example another handle holds the disk file open for writing
    f.writable = write;
    return STATUS_SUCCESS;
}

// Deletes everything inside `folder` and keeps the folder. False if something could not be deleted (for example a
// file that is still open, which Windows will not delete). A link (symbolic link or junction) is removed itself and
// never entered: xplat_stat shows a link to a directory as a directory, and walking into it would delete files
// outside the partition's folder.
bool remove_contents(const std::string& folder) {
    const std::vector<std::string> names = list_host_directory(folder);
    bool all_removed = true;
    for (const std::string& name : names) {
        const std::string path = folder + "/" + name;
        xplat_path_info info{};
        const bool is_real_directory = !xplat_is_link(path.c_str()) && xplat_stat(path.c_str(), &info) &&
                                       info.type == XPLAT_PATH_DIRECTORY;
        if (is_real_directory) all_removed = remove_contents(path) && all_removed;
        all_removed = xplat_remove(path.c_str()) && all_removed;
    }
    return all_removed;
}

// FSCTL_DISMOUNT_VOLUME ends xapi__FUN_0014AF17 (0x0014B20A), after the superblock, FAT and root directory were
// written to the raw volume. Those writes are discarded, because a FATX volume here is a host folder; what they
// mean is "this partition is empty now", so the folder is emptied. A dismount with nothing written, or of the disc or
// the whole disk, is just accepted.
NTSTATUS dismount_volume(FileObject& f) {
    if (f.raw_bytes_written == 0 || f.device->read_only || f.device->raw_only) return STATUS_SUCCESS;
    f.raw_bytes_written = 0;   // one format per set of writes
    if (!remove_contents(f.host_path)) {
        log(LogLevel::Warn, "format %s: could not empty %s completely", f.device->name.c_str(), f.host_path.c_str());
        return STATUS_ACCESS_DENIED;
    }
    log(LogLevel::Info, "format %s: emptied %s", f.device->name.c_str(), f.host_path.c_str());
    return STATUS_SUCCESS;
}

// Whether the caller's output buffer can take `needed` bytes; the status to return if not.
NTSTATUS check_output_buffer(const void* buffer, ULONG length, size_t needed) {
    if (!buffer) return STATUS_INVALID_PARAMETER;
    return length < needed ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
}

NTSTATUS fill_geometry(const Device& device, void* buffer, ULONG length, ULONG_PTR& written) {
    const NTSTATUS status = check_output_buffer(buffer, length, sizeof(DISK_GEOMETRY));
    if (!nt_success(status)) return status;
    const uint64_t cylinder_bytes = uint64_t(kBytesPerSector) * kSectorsPerTrack * kTracksPerCylinder;
    auto* g = static_cast<DISK_GEOMETRY*>(buffer);
    g->Cylinders.QuadPart = int64_t((device.total_bytes + cylinder_bytes - 1) / cylinder_bytes);
    g->MediaType = kFixedMedia;
    g->TracksPerCylinder = kTracksPerCylinder;
    g->SectorsPerTrack = kSectorsPerTrack;
    g->BytesPerSector = kBytesPerSector;
    written = sizeof *g;
    return STATUS_SUCCESS;
}

NTSTATUS fill_partition_info(const Device& device, void* buffer, ULONG length, ULONG_PTR& written) {
    const NTSTATUS status = check_output_buffer(buffer, length, sizeof(PARTITION_INFORMATION));
    if (!nt_success(status)) return status;
    auto* p = static_cast<PARTITION_INFORMATION*>(buffer);
    *p = PARTITION_INFORMATION{};
    p->StartingOffset.QuadPart = 0;   // nothing reads it: XAPI uses only PartitionLength (0x0014AFFA)
    p->PartitionLength.QuadPart = int64_t(device.total_bytes);
    p->PartitionNumber = device.partition_number;
    p->RecognizedPartition = TRUE;
    written = sizeof *p;
    return STATUS_SUCCESS;
}

}  // namespace

NTSTATUS open_raw_volume(FileObject& f, ACCESS_MASK access, ULONG disposition, ULONG options, ULONG_PTR& information) {
    const Device& device = *f.device;
    if (options & FILE_DIRECTORY_FILE) return STATUS_NOT_A_DIRECTORY;
    // Deleting on close would delete the partition's host folder or the disk file.
    if (options & FILE_DELETE_ON_CLOSE) return STATUS_INVALID_PARAMETER;
    if (disposition == FILE_CREATE) return STATUS_OBJECT_NAME_COLLISION;   // the device is already there
    if (disposition == FILE_SUPERSEDE || disposition == FILE_OVERWRITE || disposition == FILE_OVERWRITE_IF)
        return STATUS_INVALID_PARAMETER;   // a device cannot be emptied like a file
    if (wants_any_write(access) && device.read_only) return STATUS_MEDIA_WRITE_PROTECTED;

    f.directory = false;
    f.raw_volume = true;
    if (device.raw_only) {
        const NTSTATUS status = open_disk_image(f, wants_data_write(access));
        if (!nt_success(status)) return status;
    } else {
        // A partition exists once it is used, so a fresh userdata folder works (like the root directory open).
        if (!device.read_only) xplat_mkdir(device.host_root.c_str());
        f.writable = !device.read_only && wants_data_write(access);
    }
    information = FILE_OPENED;
    return STATUS_SUCCESS;
}

NTSTATUS raw_read(KernelState& k, FileObject& f, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                  xmem::GuestPtr<IO_STATUS_BLOCK> iosb, PVOID buffer, ULONG length, const LARGE_INTEGER* byte_offset) {
    uint64_t offset = 0;
    NTSTATUS status = choose_offset(f, byte_offset, /*for_write=*/false, offset);
    if (!nt_success(status)) return complete_io(k, 0, 0, 0, iosb, status, 0);
    const uint64_t size = f.device->total_bytes;
    if (length > 0 && offset >= size) return complete_io(k, 0, 0, 0, iosb, STATUS_END_OF_FILE, 0);
    // A read that runs past the end of the device is cut short, like any file.
    const ULONG count = ULONG(std::min<uint64_t>(length, size - std::min(offset, size)));
    int64_t from_host = 0;
    if (f.file) {
        from_host = xplat_file_read_at(f.file, offset, xmem::host<void>(buffer), count);
        if (from_host < 0) return complete_io(k, 0, 0, 0, iosb, STATUS_UNSUCCESSFUL, 0);
    }
    // What the host file does not have, a disk has as zeros: the table on a fresh disk, the volume's blocks.
    std::memset(xmem::host<uint8_t>(buffer) + from_host, 0, size_t(count - from_host));
    f.position = offset + count;
    note_first_read(f, count, offset);
    return complete_io(k, event, apc, apc_context, iosb, STATUS_SUCCESS, count);
}

NTSTATUS raw_write(KernelState& k, FileObject& f, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                   xmem::GuestPtr<IO_STATUS_BLOCK> iosb, PVOID buffer, ULONG length, const LARGE_INTEGER* byte_offset) {
    // "Write at the end of the file" means nothing on a disk.
    if (byte_offset && byte_offset->QuadPart == kWriteToEndOfFile)
        return complete_io(k, 0, 0, 0, iosb, STATUS_INVALID_PARAMETER, 0);
    uint64_t offset = 0;
    NTSTATUS status = choose_offset(f, byte_offset, /*for_write=*/true, offset);
    if (!nt_success(status)) return complete_io(k, 0, 0, 0, iosb, status, 0);
    // A device has a size, and the disk file must not grow without bound on the host.
    const uint64_t size = f.device->total_bytes;
    if (offset > size || length > size - offset)
        return complete_io(k, 0, 0, 0, iosb, STATUS_DISK_FULL, 0);
    if (f.file && length > 0 && xplat_file_write_at(f.file, offset, xmem::host<const void>(buffer), length) < 0)
        return complete_io(k, 0, 0, 0, iosb, STATUS_UNSUCCESSFUL, 0);
    f.raw_bytes_written += length;
    f.position = offset + length;
    return complete_io(k, event, apc, apc_context, iosb, STATUS_SUCCESS, length);
}

}  // namespace detail

NTSTATUS XBOXAPI NtDeviceIoControlFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                       xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG IoControlCode,
                                       PVOID /*InputBuffer*/, ULONG /*InputBufferLength*/, PVOID OutputBuffer,
                                       ULONG OutputBufferLength) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;   // files and directories take no disk IOCTLs
    ULONG_PTR written = 0;
    if (f->raw_volume) {
        switch (IoControlCode) {
            case IOCTL_DISK_GET_DRIVE_GEOMETRY:
                status = detail::fill_geometry(*f->device, xmem::host<void>(OutputBuffer), OutputBufferLength, written);
                break;
            case IOCTL_DISK_GET_PARTITION_INFO:
                status = detail::fill_partition_info(*f->device, xmem::host<void>(OutputBuffer), OutputBufferLength,
                                                     written);
                break;
            default:
                detail::warn_once("NtDeviceIoControlFile", IoControlCode,
                                  "unsupported control code; returning STATUS_NOT_IMPLEMENTED");
                status = STATUS_NOT_IMPLEMENTED;
        }
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, written);
}

NTSTATUS XBOXAPI NtFsControlFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                 xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG FsControlCode,
                                 PVOID /*InputBuffer*/, ULONG /*InputBufferLength*/, PVOID /*OutputBuffer*/,
                                 ULONG /*OutputBufferLength*/) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;   // only a raw volume can be dismounted
    if (f->raw_volume) {
        if (FsControlCode == FSCTL_DISMOUNT_VOLUME) {
            std::lock_guard<std::mutex> guard(f->lock);
            status = detail::dismount_volume(*f);
        } else {
            detail::warn_once("NtFsControlFile", FsControlCode,
                              "unsupported control code; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
        }
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, 0);
}

}  // namespace xkrnl
