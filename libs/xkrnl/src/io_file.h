#pragma once
#include <xplat/xplat.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "io_namespace.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// The host side of an open file or directory (spec M2 §4.5), living in the body of a File object. One I/O call at a
// time per object (`lock`).
struct FileObject {
    std::string xbox_path;       // canonical, e.g. "\Device\CdRom0\Media\x.afs" (Namespace::xbox_path)
    std::string host_path;
    const Device* device = nullptr;
    bool directory = false;
    bool writable = false;       // the host file is open for writing
    bool delete_on_close = false;
    bool first_read_logged = false;
    xplat_file* file = nullptr;  // null for directories
    uint64_t position = 0;       // FilePositionInformation, used when a call gives no offset
    // NtQueryDirectoryFile state: the matching names of the current scan, in order, and the next one to return.
    bool scanned = false;
    std::vector<std::string> entries;
    size_t next_entry = 0;
    std::mutex lock;
};

// The File object type's destroy procedure: closes the host file, deletes it if asked to, runs the destructor.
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
    FileObject& operator*() const { return *static_cast<FileObject*>(body_); }
    FileObject* operator->() const { return static_cast<FileObject*>(body_); }

private:
    KernelState& k_;
    void* body_ = nullptr;
    NTSTATUS status_;
};

// The full Xbox path named by OBJECT_ATTRIBUTES: ObjectName alone, or appended to RootDirectory's path when that is
// set to an open directory or to the DOS devices directory (the pseudo handle XAPI uses, io_constants.h).
NTSTATUS object_path(KernelState& k, const OBJECT_ATTRIBUTES* attributes, std::string& out);

// M2-D4: every request finishes before the call returns. Like a completed Xbox request this fills the status block
// and, on success, signals the event and queues the completion routine for the calling thread (it runs during the
// thread's next alertable wait). Returns `status`.
NTSTATUS complete_io(KernelState& k, HANDLE event, PIO_APC_ROUTINE apc, PVOID apc_context, IO_STATUS_BLOCK* iosb,
                     NTSTATUS status, ULONG_PTR information);

// FATX limits a name to 42 characters. Longer host names cannot be shown to the guest: XAPI's FindFirstFile copy
// (xapi__FUN_00145E12, 0x00145E12) fits only a FATX-sized name into WIN32_FIND_DATA.cFileName.
constexpr size_t kMaxFatxNameLength = 42;

// Helpers for turning what the host knows about a file into Xbox values, shared by the information classes and
// directory listings.
LARGE_INTEGER xbox_time(int64_t unix_ns);                          // 100 ns since 1601-01-01 UTC
int64_t allocation_size(uint64_t size);                            // files occupy whole FATX clusters
ULONG file_attributes(const Device& device, bool directory);       // never 0: FILE_ATTRIBUTE_NORMAL stands for none

// '*' matches any run of characters, '?' any one character, and letters match without regard to case (FATX).
bool wildcard_match(std::string_view pattern, std::string_view name);

}  // namespace xkrnl::detail
