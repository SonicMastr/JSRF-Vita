// NtQueryInformationFile, NtSetInformationFile and NtQueryVolumeInformationFile (spec M2 §4.5). Supported classes:
// position, standard, basic, network-open, end-of-file, allocation, disposition and rename; volume size and full
// size. Any other class returns STATUS_NOT_IMPLEMENTED with a warning (M2-D7).
// A handle to a raw volume (\Device\Harddisk0\Partition<n>, the whole disk, the disc) stands for a device, not the
// host folder or file behind it. For NtQueryInformationFile and NtSetInformationFile it accepts only
// FilePositionInformation; every other file information class returns STATUS_INVALID_DEVICE_REQUEST, so a handle to
// the device cannot delete, rename, resize or time-stamp its host storage. NtQueryVolumeInformationFile is a question
// about the volume and still answers FileFsSize / FileFsFullSize on a raw handle.
#include "io_constants.h"
#include "io_file.h"
#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

// What the host file system knows about the file, in Xbox units.
struct FileFacts {
    LARGE_INTEGER creation{}, access{}, write{};
    uint64_t size = 0;
    ULONG attributes = 0;
};

FileFacts facts_of(const FileObject& f) {
    FileFacts facts;
    xplat_path_info info{};
    if (xplat_stat(f.host_path.c_str(), &info)) {
        facts.creation = file_time(state(), info.create_ns);
        facts.access = file_time(state(), info.access_ns);
        facts.write = file_time(state(), info.modify_ns);
        facts.size = info.size;
    }
    if (f.file) {
        const int64_t size = xplat_file_size(f.file);   // includes writes not yet seen by stat
        if (size >= 0) facts.size = uint64_t(size);
    }
    facts.attributes = file_attributes(*f.device, f.directory);
    return facts;
}

int list_found_entry(void* user, const char*) {
    *static_cast<bool*>(user) = true;
    return 0;   // one entry is enough: stop
}

bool directory_is_empty(const std::string& host_path) {
    bool found = false;
    xplat_list_dir(host_path.c_str(), &list_found_entry, &found);
    return !found;
}

template <typename T>
T* info_as(PVOID buffer, ULONG length, NTSTATUS& status) {
    if (length < sizeof(T)) {
        status = STATUS_INFO_LENGTH_MISMATCH;
        return nullptr;
    }
    status = STATUS_SUCCESS;
    return xmem::host<T>(buffer);
}

NTSTATUS rename_file(KernelState& k, FileObject& f, const FILE_RENAME_INFORMATION& r) {
    // The new name is the OBJECT_STRING inside the guest's FILE_RENAME_INFORMATION.
    OBJECT_ATTRIBUTES target{r.RootDirectory,
                             xmem::GuestPtr<OBJECT_STRING>::from(const_cast<OBJECT_STRING*>(&r.FileName)),
                             OBJ_CASE_INSENSITIVE};
    std::string path;
    ResolvedPath where;
    NTSTATUS status = object_path(k, &target, path);
    if (nt_success(status)) status = k.ns.resolve(path, where);
    if (!nt_success(status)) return status;
    if (where.device != f.device) return STATUS_NOT_SAME_DEVICE;
    // A device or a drive root cannot be the new name of anything. Without this the target would be the partition's
    // host folder, and with ReplaceIfExists the result would depend on the host's rename rules (Windows refuses; a
    // POSIX rename() would replace an empty folder).
    if (where.raw_volume || where.relative.empty()) return STATUS_INVALID_PARAMETER;
    if (f.device->read_only) return STATUS_MEDIA_WRITE_PROTECTED;
    const std::string new_host = k.ns.host_path(where);
    xplat_path_info info{};
    if (xplat_stat(new_host.c_str(), &info) && !r.ReplaceIfExists) return STATUS_OBJECT_NAME_COLLISION;
    // Windows cannot rename a file that is open without delete sharing, so close the host file, rename it, and open
    // it again at the new name.
    if (f.file) {
        xplat_file_close(f.file);
        f.file = nullptr;
    }
    const bool renamed = xplat_rename(f.host_path.c_str(), new_host.c_str()) == 1;
    if (renamed) {
        f.host_path = new_host;
        f.xbox_path = k.ns.xbox_path(where);
    }
    if (!f.directory) {
        f.file = xplat_file_open(f.host_path.c_str(), f.writable ? XPLAT_OPEN_READ_WRITE : XPLAT_OPEN_READ);
        // The file is renamed but this handle lost its host file (something else opened it in the meantime). Report
        // the failure: later reads and writes on the handle fail with STATUS_FILE_CLOSED.
        if (!f.file) return STATUS_ACCESS_DENIED;
    }
    return renamed ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

}  // namespace
}  // namespace detail

NTSTATUS XBOXAPI NtQueryInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                        PVOID FileInformation, ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
    // A raw volume is a device, not the host folder or file behind it: only its position is a fact about the handle.
    if (f->raw_volume && FileInformationClass != FilePositionInformation)
        return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_INVALID_DEVICE_REQUEST, 0);
    const detail::FileFacts facts = detail::facts_of(*f);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    switch (FileInformationClass) {
        case FilePositionInformation:
            if (auto* p = detail::info_as<FILE_POSITION_INFORMATION>(FileInformation, Length, status)) {
                p->CurrentByteOffset.QuadPart = int64_t(f->position);
                written = sizeof *p;
            }
            break;
        case FileStandardInformation:
            if (auto* p = detail::info_as<FILE_STANDARD_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_STANDARD_INFORMATION{};
                p->AllocationSize.QuadPart = detail::allocation_size(facts.size);
                p->EndOfFile.QuadPart = int64_t(facts.size);
                p->NumberOfLinks = 1;
                p->DeletePending = f->delete_on_close;
                p->Directory = f->directory;
                written = sizeof *p;
            }
            break;
        case FileBasicInformation:
            if (auto* p = detail::info_as<FILE_BASIC_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_BASIC_INFORMATION{facts.creation, facts.access, facts.write, facts.write, facts.attributes};
                written = sizeof *p;
            }
            break;
        case FileNetworkOpenInformation:
            if (auto* p = detail::info_as<FILE_NETWORK_OPEN_INFORMATION>(FileInformation, Length, status)) {
                *p = FILE_NETWORK_OPEN_INFORMATION{facts.creation, facts.access, facts.write, facts.write,
                                                   {detail::allocation_size(facts.size)}, {int64_t(facts.size)},
                                                   facts.attributes};
                written = sizeof *p;
            }
            break;
        default:
            detail::warn_once("NtQueryInformationFile", FileInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, written);
}

NTSTATUS XBOXAPI NtSetInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                      PVOID FileInformation, ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
    // A raw volume stands for a whole device: its host folder or disk file must not be deleted, renamed, resized or
    // given times through a handle to it. Only the file position can be set.
    if (f->raw_volume && FileInformationClass != FilePositionInformation)
        return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_INVALID_DEVICE_REQUEST, 0);
    NTSTATUS status = STATUS_SUCCESS;
    switch (FileInformationClass) {
        case FilePositionInformation:
            if (auto* p = detail::info_as<FILE_POSITION_INFORMATION>(FileInformation, Length, status))
                f->position = uint64_t(p->CurrentByteOffset.QuadPart);
            break;
        case FileEndOfFileInformation:
            if (auto* p = detail::info_as<FILE_END_OF_FILE_INFORMATION>(FileInformation, Length, status)) {
                if (!f->writable || !f->file) status = f->device->read_only ? STATUS_MEDIA_WRITE_PROTECTED : STATUS_ACCESS_DENIED;
                else if (!xplat_file_set_size(f->file, uint64_t(p->EndOfFile.QuadPart))) status = STATUS_UNSUCCESSFUL;
            }
            break;
        case FileAllocationInformation:
            // Preallocation is a hint: files grow as they are written.
            detail::info_as<FILE_ALLOCATION_INFORMATION>(FileInformation, Length, status);
            break;
        case FileBasicInformation:
            // Times and attributes are accepted and dropped: the host file system keeps its own, and nothing in a
            // game reads them back to check.
            detail::info_as<FILE_BASIC_INFORMATION>(FileInformation, Length, status);
            break;
        case FileDispositionInformation:
            if (auto* p = detail::info_as<FILE_DISPOSITION_INFORMATION>(FileInformation, Length, status)) {
                if (f->device->read_only) status = STATUS_MEDIA_WRITE_PROTECTED;
                // FATX will not delete a directory that has entries; the host would only notice at close, where
                // there is nobody to tell.
                else if (p->DeleteFile && f->directory && !detail::directory_is_empty(f->host_path))
                    status = STATUS_DIRECTORY_NOT_EMPTY;
                else f->delete_on_close = p->DeleteFile != 0;
            }
            break;
        case FileRenameInformation:
            if (auto* p = detail::info_as<FILE_RENAME_INFORMATION>(FileInformation, Length, status))
                status = detail::rename_file(k, *f, *p);
            break;
        default:
            detail::warn_once("NtSetInformationFile", FileInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, 0);
}

NTSTATUS XBOXAPI NtQueryVolumeInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                              PVOID FsInformation, ULONG Length, ULONG FsInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    const int64_t total = int64_t(f->device->total_bytes / detail::kClusterSize);
    const int64_t available = int64_t(f->device->free_bytes / detail::kClusterSize);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    switch (FsInformationClass) {
        case FileFsSizeInformation:
            if (auto* p = detail::info_as<FILE_FS_SIZE_INFORMATION>(FsInformation, Length, status)) {
                *p = FILE_FS_SIZE_INFORMATION{{total}, {available}, detail::kSectorsPerCluster, detail::kBytesPerSector};
                written = sizeof *p;
            }
            break;
        case FileFsFullSizeInformation:
            if (auto* p = detail::info_as<FILE_FS_FULL_SIZE_INFORMATION>(FsInformation, Length, status)) {
                *p = FILE_FS_FULL_SIZE_INFORMATION{{total}, {available}, {available}, detail::kSectorsPerCluster,
                                                   detail::kBytesPerSector};
                written = sizeof *p;
            }
            break;
        default:
            detail::warn_once("NtQueryVolumeInformationFile", FsInformationClass,
                              "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
            status = STATUS_NOT_IMPLEMENTED;
    }
    return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, written);
}

}  // namespace xkrnl
