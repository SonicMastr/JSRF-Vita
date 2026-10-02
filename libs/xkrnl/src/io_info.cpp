// NtQueryInformationFile, NtSetInformationFile and NtQueryVolumeInformationFile (spec M2 §4.5). Supported classes:
// position, standard, basic, network-open, end-of-file, allocation, disposition and rename; volume size and full
// size. Any other class returns STATUS_NOT_IMPLEMENTED with a warning (M2-D7).
#include <cstring>

#include "io_constants.h"
#include "io_file.h"
#include "kernel_state.h"
#include "time_util.h"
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

LARGE_INTEGER xbox_time(int64_t unix_ns) {
    return LARGE_INTEGER{unix_ns / 100 + kUnixEpochIn100ns};
}

FileFacts facts_of(const FileObject& f) {
    FileFacts facts;
    xplat_path_info info{};
    if (xplat_stat(f.host_path.c_str(), &info)) {
        facts.creation = xbox_time(info.create_ns);
        facts.access = xbox_time(info.access_ns);
        facts.write = xbox_time(info.modify_ns);
        facts.size = info.size;
    }
    if (f.file) {
        const int64_t size = xplat_file_size(f.file);   // includes writes not yet seen by stat
        if (size >= 0) facts.size = uint64_t(size);
    }
    facts.attributes = f.directory ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (f.device->read_only) facts.attributes |= FILE_ATTRIBUTE_READONLY;
    if (facts.attributes == 0) facts.attributes = FILE_ATTRIBUTE_NORMAL;
    return facts;
}

// Files occupy whole clusters on FATX.
int64_t allocation_size(uint64_t size) {
    return int64_t((size + kClusterSize - 1) / kClusterSize * kClusterSize);
}

template <typename T>
T* info_as(PVOID buffer, ULONG length, NTSTATUS& status) {
    if (length < sizeof(T)) {
        status = STATUS_INFO_LENGTH_MISMATCH;
        return nullptr;
    }
    status = STATUS_SUCCESS;
    return static_cast<T*>(buffer);
}

NTSTATUS rename_file(KernelState& k, FileObject& f, const FILE_RENAME_INFORMATION& r) {
    OBJECT_ATTRIBUTES target{r.RootDirectory, const_cast<OBJECT_STRING*>(&r.FileName), OBJ_CASE_INSENSITIVE};
    std::string path;
    ResolvedPath where;
    NTSTATUS status = object_path(k, &target, path);
    if (nt_success(status)) status = k.ns.resolve(path, where);
    if (!nt_success(status)) return status;
    if (where.device != f.device) return STATUS_NOT_SAME_DEVICE;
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
    }
    return renamed ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

}  // namespace
}  // namespace detail

NTSTATUS XBOXAPI NtQueryInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                        ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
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
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, written);
}

NTSTATUS XBOXAPI NtSetInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation,
                                      ULONG Length, ULONG FileInformationClass) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    std::lock_guard<std::mutex> guard(f->lock);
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
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, 0);
}

NTSTATUS XBOXAPI NtQueryVolumeInformationFile(HANDLE FileHandle, IO_STATUS_BLOCK* IoStatusBlock, PVOID FsInformation,
                                              ULONG Length, ULONG FsInformationClass) {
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
    return detail::complete_io(k, nullptr, nullptr, nullptr, IoStatusBlock, status, written);
}

}  // namespace xkrnl
