// NtCreateFile, NtOpenFile, NtReadFile, NtWriteFile, NtFlushBuffersFile (spec M2 §4.5, M2-D4).
#include "io_file.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>

#include "io_constants.h"
#include "io_raw.h"
#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/functions.h"
#include "xkrnl/kernel.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

// Spec M18-D0's scene signature: the Xbox path of the last file a successful open opened, for the render thread to read.
// Host state; a leaf lock, taken by the opening thread and the reader only.
std::mutex g_last_file_lock;
std::string g_last_file;

}  // namespace

std::string last_opened_file() {
    const std::lock_guard<std::mutex> lock(g_last_file_lock);
    return g_last_file;
}

namespace detail {
namespace {

bool parent_exists(const std::string& host_path) {
    const size_t slash = host_path.find_last_of("/\\");
    if (slash == std::string::npos) return false;
    xplat_path_info info{};
    return xplat_stat(host_path.substr(0, slash).c_str(), &info) && info.type == XPLAT_PATH_DIRECTORY;
}

// Opens or creates `f.host_path` according to the NtCreateFile rules (dispositions and directory options). Fills
// `f` and the IO_STATUS_BLOCK Information value.
NTSTATUS open_on_host(FileObject& f, ACCESS_MASK access, ULONG disposition, ULONG options, ULONG_PTR& information) {
    if (disposition > FILE_OVERWRITE_IF) return STATUS_INVALID_PARAMETER;
    if (f.raw_volume) return open_raw_volume(f, access, disposition, options, information);
    const Device& device = *f.device;
    // A hard-disk folder is made on first use, so a fresh userdata folder works.
    if (!device.read_only) xplat_mkdir(device.host_root.c_str());
    const bool want_directory = options & FILE_DIRECTORY_FILE;
    const bool want_file = options & FILE_NON_DIRECTORY_FILE;
    const bool write = wants_data_write(access);
    const bool any_write = wants_any_write(access);
    const bool delete_requested = (options & FILE_DELETE_ON_CLOSE) != 0;
    xplat_path_info info{};
    const bool exists = xplat_stat(f.host_path.c_str(), &info) == 1;
    const bool is_directory = exists && info.type == XPLAT_PATH_DIRECTORY;

    if (exists) {
        if (disposition == FILE_CREATE) return STATUS_OBJECT_NAME_COLLISION;
        if (is_directory && want_file) return STATUS_FILE_IS_A_DIRECTORY;
        if (!is_directory && want_directory) return STATUS_NOT_A_DIRECTORY;
        const bool truncate =
            disposition == FILE_SUPERSEDE || disposition == FILE_OVERWRITE || disposition == FILE_OVERWRITE_IF;
        // Deleting on close counts as a write: it must never remove a disc file.
        if ((any_write || truncate || delete_requested) && device.read_only) return STATUS_MEDIA_WRITE_PROTECTED;
        if (is_directory) {
            if (truncate) return STATUS_INVALID_PARAMETER;   // a directory cannot be emptied like a file
            f.directory = true;
            information = FILE_OPENED;
            return STATUS_SUCCESS;
        }
        const xplat_open_mode mode = truncate ? XPLAT_CREATE_READ_WRITE : write ? XPLAT_OPEN_READ_WRITE : XPLAT_OPEN_READ;
        f.file = xplat_file_open(f.host_path.c_str(), mode);
        if (!f.file) return STATUS_ACCESS_DENIED;   // e.g. another program holds it open
        f.writable = mode != XPLAT_OPEN_READ;
        information = !truncate ? FILE_OPENED : disposition == FILE_SUPERSEDE ? FILE_SUPERSEDED : FILE_OVERWRITTEN;
        return STATUS_SUCCESS;
    }

    if (disposition == FILE_OPEN || disposition == FILE_OVERWRITE) {
        return parent_exists(f.host_path) ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (device.read_only) return STATUS_MEDIA_WRITE_PROTECTED;
    if (!parent_exists(f.host_path)) return STATUS_OBJECT_PATH_NOT_FOUND;
    if (want_directory) {
        if (!xplat_mkdir(f.host_path.c_str())) return STATUS_ACCESS_DENIED;
        f.directory = true;
    } else {
        f.file = xplat_file_open(f.host_path.c_str(), XPLAT_CREATE_READ_WRITE);
        if (!f.file) return STATUS_ACCESS_DENIED;
        f.writable = true;
    }
    information = FILE_CREATED;
    return STATUS_SUCCESS;
}

// Creates the File object for `where` and opens the host file into it. On success the handle is inserted,
// `information` is the IO_STATUS_BLOCK Information value and `directory` says whether a directory was opened.
NTSTATUS open_object(KernelState& k, const ResolvedPath& where, ACCESS_MASK access, ULONG disposition, ULONG options,
                     HANDLE* handle, std::string& host, ULONG_PTR& information, bool& directory) {
    void* body = k.ob.create(k.ob.file_type, kFileBodySize);
    if (!body) return STATUS_INSUFFICIENT_RESOURCES;
    FileObject* f = &file_objects().add(xmem::guest(body));
    f->device = where.device;
    f->raw_volume = where.raw_volume;
    f->xbox_path = k.ns.xbox_path(where);
    f->host_path = host = k.ns.host_path(where);
    NTSTATUS status = open_on_host(*f, access, disposition, options, information);
    directory = f->directory;
    if (nt_success(status)) status = k.ob.insert_handle(body, handle);
    // Only now may closing the object delete the host file. Setting it earlier would let a failed open (a COLLISION
    // on an existing file, a refused write to the disc) delete the file that was already there.
    if (nt_success(status)) f->delete_on_close = (options & FILE_DELETE_ON_CLOSE) != 0;
    k.ob.dereference(body);   // success: the handle holds it; failure: this destroys it
    return status;
}

// The shared body of NtCreateFile and NtOpenFile. ShareAccess, FileAttributes and AllocationSize are accepted and
// ignored: the guest's handles share freely, the host decides attributes, and files grow as written.
NTSTATUS create_file(const char* function, HANDLE* handle, ACCESS_MASK access, OBJECT_ATTRIBUTES* attributes,
                     IO_STATUS_BLOCK* iosb, ULONG disposition, ULONG options) {
    *handle = 0;
    KernelState& k = state();
    std::string requested;
    ResolvedPath where;
    std::string host = "(not resolved)";
    ULONG_PTR information = 0;
    NTSTATUS status = STATUS_SUCCESS;
    // The name first, so that even a refused open is logged with the path that was asked for.
    status = object_path(k, attributes, requested);
    const ULONG unsupported = options & ~kSupportedCreateOptions;
    if (nt_success(status) && unsupported) {
        warn_once(function, unsupported, "unsupported CreateOptions bits; returning STATUS_NOT_IMPLEMENTED");
        status = STATUS_NOT_IMPLEMENTED;
    }
    if (nt_success(status)) status = k.ns.resolve(requested, where);
    bool directory = false;
    if (nt_success(status))
        status = open_object(k, where, access, disposition, options, handle, host, information, directory);
    // Spec M18-D0: a file the game opened (not a directory, not a refused open) names the scene the run is in.
    if (nt_success(status) && !directory) {
        const std::lock_guard<std::mutex> lock(g_last_file_lock);
        g_last_file = requested;
    }
    // One line per open (spec M2 §4.5): Xbox path as given, host path, status.
    log(LogLevel::Info, "%s \"%s\" -> \"%s\": 0x%08X", function, requested.c_str(), host.c_str(), unsigned(status));
    iosb->Status = status;
    iosb->Information = information;
    return status;
}

}  // namespace

// Where a read or write starts: see io_file.h.
NTSTATUS choose_offset(const FileObject& f, const LARGE_INTEGER* given, bool for_write, uint64_t& offset) {
    if (!given || given->QuadPart == kUseFilePointerPosition) {
        offset = f.position;
        return STATUS_SUCCESS;
    }
    if (given->QuadPart == kWriteToEndOfFile && for_write) {
        const int64_t size = xplat_file_size(f.file);
        if (size < 0) return STATUS_UNSUCCESSFUL;
        offset = uint64_t(size);
        return STATUS_SUCCESS;
    }
    if (given->QuadPart < 0) return STATUS_INVALID_PARAMETER;
    offset = uint64_t(given->QuadPart);
    return STATUS_SUCCESS;
}

// Only data-write rights need the host file opened for writing. DELETE, FILE_WRITE_ATTRIBUTES and FILE_WRITE_EA
// alone (XAPI's DeleteFile 0x00145D84 asks for DELETE, 0x10000; SetFileAttributes 0x00145CDE for 0x100100) only
// need a shared read handle on the host.
bool wants_data_write(ACCESS_MASK access) {
    return (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
}

bool wants_any_write(ACCESS_MASK access) {
    return wants_data_write(access) || (access & (DELETE | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA)) != 0;
}

void note_first_read(FileObject& f, int64_t bytes, uint64_t offset) {
    if (bytes <= 0 || f.first_read_logged) return;
    // One line per file object: it shows which files the game reads (spec M2 §4.5) without flooding the log.
    f.first_read_logged = true;
    log(LogLevel::Info, "NtReadFile \"%s\": first read of %lld bytes at offset %llu", f.xbox_path.c_str(),
        static_cast<long long>(bytes), static_cast<unsigned long long>(offset));
}

HostTable<FileObject>& file_objects() {
    static HostTable<FileObject> table;
    return table;
}

void destroy_file_object(void* body) {
    const std::unique_ptr<FileObject> f = file_objects().remove(xmem::guest(body));
    if (!f) return;   // the open failed before the host state was added
    if (f->file) xplat_file_close(f->file);
    f->file = nullptr;   // closed before the delete below, which a host file still open would block
    if (f->delete_on_close && !xplat_remove(f->host_path.c_str())) {
        // Nothing can be returned to the guest from here (the last close already succeeded), so say so in the log.
        log(LogLevel::Warn, "File \"%s\": could not delete \"%s\" on close", f->xbox_path.c_str(),
            f->host_path.c_str());
    }
}

LARGE_INTEGER xbox_time(int64_t unix_ns) {
    return LARGE_INTEGER{unix_ns / 100 + kUnixEpochIn100ns};
}

LARGE_INTEGER file_time(const KernelState& k, int64_t unix_ns) {
    if (k.clock) {
        LARGE_INTEGER epoch;
        epoch.QuadPart = kDeterministicEpoch100ns;
        return epoch;
    }
    return xbox_time(unix_ns);
}

int64_t allocation_size(uint64_t size) {
    return int64_t((size + kClusterSize - 1) / kClusterSize * kClusterSize);
}

ULONG file_attributes(const Device& device, bool directory) {
    ULONG attributes = directory ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (device.read_only) attributes |= FILE_ATTRIBUTE_READONLY;
    return attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
}

FileRef::FileRef(KernelState& k, HANDLE handle) : k_(k) {
    status_ = k.ob.reference_by_handle(handle, k.ob.file_type.guest, &body_);
    if (!body_) return;
    object_ = file_objects().find(xmem::guest(body_));
    if (!object_) {
        // Every File object gets its host state as it is created (open_object), so this is corrupt kernel state.
        std::fprintf(stderr, "xkrnl: File object %08X has no host state\n", unsigned(xmem::guest(body_)));
        std::abort();
    }
}

FileRef::~FileRef() {
    if (body_) k_.ob.dereference(body_);
}

NTSTATUS object_path(KernelState& k, const OBJECT_ATTRIBUTES* attributes, std::string& out) {
    if (!attributes || !attributes->ObjectName || !attributes->ObjectName->Buffer) return STATUS_OBJECT_NAME_INVALID;
    const std::string name(attributes->ObjectName->Buffer.get(), attributes->ObjectName->Length);
    if (!attributes->RootDirectory) {
        out = name;
        return STATUS_SUCCESS;
    }
    // XAPI names files "D:\dir\file" relative to the DOS devices directory (0x001455A3), which is "\??".
    if (attributes->RootDirectory == dos_devices_directory()) {
        out = "\\??\\" + name;
        return STATUS_SUCCESS;
    }
    FileRef root(k, attributes->RootDirectory);
    if (!root) {
        warn_once("OBJECT_ATTRIBUTES", attributes->RootDirectory,
                  "RootDirectory is not an open directory (object directories are not supported); failing the call");
        return root.status();
    }
    if (!root->directory) return STATUS_NOT_A_DIRECTORY;
    out = root->xbox_path + "\\" + name;
    return STATUS_SUCCESS;
}

NTSTATUS complete_io(KernelState& k, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                     xmem::GuestPtr<IO_STATUS_BLOCK> iosb, NTSTATUS status, ULONG_PTR information) {
    iosb->Status = status;
    iosb->Information = information;
    if (nt_success(status)) {
        // Not NtSetEvent: this runs under the file object's lock, where the run token must not change hands (plan
        // ruling R13).
        if (event) set_event_by_handle(k, event, nullptr);
        if (apc) k.dispatcher.queue_user_apc(current_thread(), UserApc{apc, apc_context, iosb});
    }
    return status;
}

}  // namespace detail

NTSTATUS XBOXAPI NtCreateFile(xmem::GuestPtr<HANDLE> FileHandle, ACCESS_MASK DesiredAccess,
                              xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                              xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                              xmem::GuestPtr<LARGE_INTEGER> /*AllocationSize*/, ULONG /*FileAttributes*/,
                              ULONG /*ShareAccess*/, ULONG CreateDisposition, ULONG CreateOptions) {
    return detail::create_file("NtCreateFile", FileHandle.get(), DesiredAccess, ObjectAttributes.get(),
                               IoStatusBlock.get(), CreateDisposition, CreateOptions);
}

NTSTATUS XBOXAPI NtOpenFile(xmem::GuestPtr<HANDLE> FileHandle, ACCESS_MASK DesiredAccess,
                            xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                            xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG /*ShareAccess*/, ULONG OpenOptions) {
    return detail::create_file("NtOpenFile", FileHandle.get(), DesiredAccess, ObjectAttributes.get(),
                               IoStatusBlock.get(), FILE_OPEN, OpenOptions);
}

NTSTATUS XBOXAPI NtReadFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                            xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, PVOID Buffer, ULONG Length,
                            xmem::GuestPtr<LARGE_INTEGER> ByteOffset) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (f->directory)
        return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_INVALID_DEVICE_REQUEST, 0);
    std::lock_guard<std::mutex> guard(f->lock);
    if (f->raw_volume)
        return detail::raw_read(k, *f, Event, ApcRoutine, ApcContext, IoStatusBlock, Buffer, Length, ByteOffset.get());
    if (!f->file) return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_FILE_CLOSED, 0);
    uint64_t offset = 0;
    NTSTATUS status = detail::choose_offset(*f, ByteOffset.get(), /*for_write=*/false, offset);
    if (!nt_success(status)) return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, 0);
    const int64_t n = xplat_file_read_at(f->file, offset, xmem::host<void>(Buffer), Length);
    ULONG_PTR information = 0;
    if (n < 0) {
        status = STATUS_UNSUCCESSFUL;
    } else if (n == 0 && Length > 0) {
        status = STATUS_END_OF_FILE;
    } else {
        information = ULONG_PTR(n);
        f->position = offset + uint64_t(n);
        detail::note_first_read(*f, n, offset);
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, information);
}

NTSTATUS XBOXAPI NtWriteFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                             xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, PVOID Buffer, ULONG Length,
                             xmem::GuestPtr<LARGE_INTEGER> ByteOffset) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (f->directory)
        return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_INVALID_DEVICE_REQUEST, 0);
    if (!f->writable) {
        const NTSTATUS refused = f->device->read_only ? STATUS_MEDIA_WRITE_PROTECTED : STATUS_ACCESS_DENIED;
        return detail::complete_io(k, 0, 0, 0, IoStatusBlock, refused, 0);
    }
    std::lock_guard<std::mutex> guard(f->lock);
    if (f->raw_volume)
        return detail::raw_write(k, *f, Event, ApcRoutine, ApcContext, IoStatusBlock, Buffer, Length, ByteOffset.get());
    if (!f->file) return detail::complete_io(k, 0, 0, 0, IoStatusBlock, STATUS_FILE_CLOSED, 0);
    uint64_t offset = 0;
    NTSTATUS status = detail::choose_offset(*f, ByteOffset.get(), /*for_write=*/true, offset);
    if (!nt_success(status)) return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, 0);
    const int64_t n = xplat_file_write_at(f->file, offset, xmem::host<const void>(Buffer), Length);
    ULONG_PTR information = 0;
    if (n < 0) {
        status = STATUS_UNSUCCESSFUL;
    } else {
        information = ULONG_PTR(n);
        f->position = offset + uint64_t(n);
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, information);
}

NTSTATUS XBOXAPI NtFlushBuffersFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    const NTSTATUS status = !f->file || xplat_file_flush(f->file) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    return detail::complete_io(k, 0, 0, 0, IoStatusBlock, status, 0);
}

}  // namespace xkrnl
