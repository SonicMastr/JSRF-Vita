#pragma once
#include <xplat/xplat.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "io_namespace.h"
#include "xkrnl/host_table.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// The host side of an open file or directory (spec M2 §4.5). The File object's body in the pool is a fixed record
// of kFileBodySize bytes, and this is its host state, kept in file_objects() under the body's guest address (spec
// M14-D4).
// One I/O call at a time per object (`lock`).
struct FileObject {
    std::string xbox_path;       // canonical, e.g. "\Device\CdRom0\Media\x.afs" (Namespace::xbox_path)
    std::string host_path;
    const Device* device = nullptr;
    bool directory = false;
    bool writable = false;       // the host file is open for writing
    bool delete_on_close = false;
    bool first_read_logged = false;
    xplat_file* file = nullptr;  // null for directories and for raw volumes without a host file (see io_raw.h)
    // The device itself rather than a file or directory (ResolvedPath::raw_volume): reads and writes are disk
    // accesses, and the disk IOCTLs and FSCTL_DISMOUNT_VOLUME apply (io_raw.cpp).
    bool raw_volume = false;
    uint64_t raw_bytes_written = 0;   // written through this handle since the open or the last dismount
    uint64_t position = 0;       // FilePositionInformation, used when a call gives no offset
    // NtQueryDirectoryFile state: the matching names of the current scan, in order, and the next one to return.
    bool scanned = false;
    std::vector<std::string> entries;
    size_t next_entry = 0;
    std::mutex lock;

    FileObject() = default;
    FileObject(const FileObject&) = delete;
    FileObject& operator=(const FileObject&) = delete;
    // A host file still open is closed however the object goes: by its destroy procedure, or by a table entry replaced
    // or cleared after its kernel went away with the object still referenced.
    ~FileObject() {
        if (file) xplat_file_close(file);
    }
};

// The size of a File object's body in the pool. Nothing reads it (the guest holds only handles), so it is a
// placeholder record, the same size on every host (spec M14-D4).
constexpr size_t kFileBodySize = 4;

// The host state of every File object, by body.
HostTable<FileObject>& file_objects();

// The File object type's destroy procedure: closes the host file, deletes it if asked to, and frees the host state.
void destroy_file_object(void* body);

// A reference to the File object behind a handle, dropped when it goes out of scope.
class FileRef {
public:
    FileRef(KernelState& k, HANDLE handle);
    ~FileRef();
    FileRef(const FileRef&) = delete;
    FileRef& operator=(const FileRef&) = delete;
    explicit operator bool() const { return body_ != nullptr; }
    NTSTATUS status() const { return status_; }
    FileObject& operator*() const { return *object_; }
    FileObject* operator->() const { return object_; }

private:
    KernelState& k_;
    void* body_ = nullptr;
    FileObject* object_ = nullptr;   // file_objects()'s entry for body_
    NTSTATUS status_;
};

// The full Xbox path named by OBJECT_ATTRIBUTES: ObjectName alone, or appended to RootDirectory's path when that is
// set to an open directory or to the DOS devices directory (the pseudo handle XAPI uses, io_constants.h).
NTSTATUS object_path(KernelState& k, const OBJECT_ATTRIBUTES* attributes, std::string& out);

// M2-D4: every request finishes before the call returns. Like a completed Xbox request this fills the status block
// and, on success, signals the event and queues the completion routine for the calling thread (it runs during the
// thread's next alertable wait). Returns `status`.
//
// The status block rule for every I/O function (M2-D4): once the handle has been resolved to a
// File object, the request exists, so every outcome, success or failure, goes through here and fills the status block
// (Information 0 on failure). A call that cannot resolve its handle (STATUS_INVALID_HANDLE, a handle of another type)
// returns that status and leaves the block alone, because on NT no request was ever started. NtCreateFile and
// NtOpenFile have no handle to resolve, so they fill the block for every outcome, including a bad name.
NTSTATUS complete_io(KernelState& k, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context,
                     xmem::GuestPtr<IO_STATUS_BLOCK> iosb,
                     NTSTATUS status, ULONG_PTR information);

// FATX limits a name to 42 characters, so a longer host name cannot be the name of anything on the Xbox's disk and
// is not listed.
constexpr size_t kMaxFatxNameLength = 42;

// Access rights, split by what they need from the host. wants_data_write: the contents change, so the host file must
// be opened for writing (which on Windows excludes every other opener). wants_any_write: anything about the file or
// its directory entry changes; a read-only device refuses all of these.
bool wants_data_write(ACCESS_MASK access);
bool wants_any_write(ACCESS_MASK access);

// Where a read or write starts: the explicit ByteOffset, the file position (no offset, or the "use the file
// position" value), or for a write to a host file the end of the file. Any other negative offset is invalid.
NTSTATUS choose_offset(const FileObject& f, const LARGE_INTEGER* given, bool for_write, uint64_t& offset);

// Logs the first successful read of a file object (spec M2 §4.5), once.
void note_first_read(FileObject& f, int64_t bytes, uint64_t offset);

// Helpers for turning what the host knows about a file into Xbox values, shared by the information classes and
// directory listings.
LARGE_INTEGER xbox_time(int64_t unix_ns);                          // 100 ns since 1601-01-01 UTC
// A host file time for the guest: xbox_time(unix_ns), or in deterministic mode the epoch for every file (spec M4b-D4,
// amendment A3), so a run does not depend on when the files were written.
LARGE_INTEGER file_time(const KernelState& k, int64_t unix_ns);
int64_t allocation_size(uint64_t size);                            // files occupy whole FATX clusters
ULONG file_attributes(const Device& device, bool directory);       // never 0: FILE_ATTRIBUTE_NORMAL stands for none

// '*' matches any run of characters, '?' any one character, and letters match without regard to case (FATX).
bool wildcard_match(std::string_view pattern, std::string_view name);

}  // namespace xkrnl::detail
