// NtQueryDirectoryFile (spec M2 §4.5): one FILE_DIRECTORY_INFORMATION entry per call, names matching the mask from
// the first call of a scan (or a restart), in case-insensitive name order so every run sees the same order.
#include <algorithm>
#include <cctype>
#include <cstddef>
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

bool same_letter(char a, char b) {
    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
}

int list_into(void* user, const char* name) {
    static_cast<std::vector<std::string>*>(user)->push_back(name);
    return 1;
}

// Lists the directory and keeps the names matching `mask`, sorted without regard to case.
std::vector<std::string> scan(const std::string& host_dir, const std::string& mask) {
    std::vector<std::string> names;
    xplat_list_dir(host_dir.c_str(), &list_into, &names);
    names.erase(std::remove_if(names.begin(), names.end(),
                               [&](const std::string& n) { return !wildcard_match(mask, n); }),
                names.end());
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return lower_case(a) < lower_case(b);
    });
    return names;
}

void fill_entry(const FileObject& dir, const std::string& name, FILE_DIRECTORY_INFORMATION& e) {
    xplat_path_info info{};
    xplat_stat((dir.host_path + "/" + name).c_str(), &info);
    const LARGE_INTEGER written{info.modify_ns / 100 + kUnixEpochIn100ns};
    e.NextEntryOffset = 0;   // one entry per call
    e.FileIndex = 0;
    e.CreationTime = LARGE_INTEGER{info.create_ns / 100 + kUnixEpochIn100ns};
    e.LastAccessTime = LARGE_INTEGER{info.access_ns / 100 + kUnixEpochIn100ns};
    e.LastWriteTime = written;
    e.ChangeTime = written;
    e.EndOfFile.QuadPart = int64_t(info.size);
    e.AllocationSize.QuadPart = int64_t((info.size + kClusterSize - 1) / kClusterSize * kClusterSize);
    ULONG attributes = info.type == XPLAT_PATH_DIRECTORY ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (dir.device->read_only) attributes |= FILE_ATTRIBUTE_READONLY;
    e.FileAttributes = attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
    e.FileNameLength = ULONG(name.size());
    std::memcpy(e.FileName, name.data(), name.size());
}

}  // namespace

bool wildcard_match(std::string_view pattern, std::string_view name) {
    // Iterative matching with one backtrack point: the last '*' and where the name stood when it was seen.
    size_t p = 0, n = 0, star = std::string_view::npos, star_n = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || same_letter(pattern[p], name[n]))) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            star_n = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;   // let the '*' swallow one more character
            n = ++star_n;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

}  // namespace detail

NTSTATUS XBOXAPI NtQueryDirectoryFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                      IO_STATUS_BLOCK* IoStatusBlock, PVOID FileInformation, ULONG Length,
                                      ULONG FileInformationClass, OBJECT_STRING* FileMask, BOOLEAN RestartScan) {
    detail::KernelState& k = detail::state();
    detail::FileRef f(k, FileHandle);
    if (!f) return f.status();
    if (!f->directory) return STATUS_INVALID_PARAMETER;
    if (FileInformationClass != FileDirectoryInformation) {
        detail::warn_once("NtQueryDirectoryFile", FileInformationClass,
                          "unsupported information class; returning STATUS_NOT_IMPLEMENTED");
        return STATUS_NOT_IMPLEMENTED;
    }
    std::lock_guard<std::mutex> guard(f->lock);
    const bool new_scan = !f->scanned || RestartScan;
    if (new_scan) {
        // The mask counts only when a scan starts; later calls continue the same scan.
        const std::string mask = FileMask && FileMask->Buffer && FileMask->Length
                                     ? std::string(FileMask->Buffer, FileMask->Length)
                                     : std::string("*");
        f->entries = detail::scan(f->host_path, mask);
        f->next_entry = 0;
        f->scanned = true;
    }
    NTSTATUS status = STATUS_SUCCESS;
    ULONG_PTR written = 0;
    if (f->next_entry >= f->entries.size()) {
        status = new_scan ? STATUS_NO_SUCH_FILE : STATUS_NO_MORE_FILES;   // nothing matched / nothing left
    } else {
        const std::string& name = f->entries[f->next_entry];
        const size_t needed = offsetof(FILE_DIRECTORY_INFORMATION, FileName) + name.size();
        if (Length < needed) {
            status = STATUS_BUFFER_OVERFLOW;   // the entry stays for the next call
        } else {
            detail::fill_entry(*f, name, *static_cast<FILE_DIRECTORY_INFORMATION*>(FileInformation));
            ++f->next_entry;
            written = needed;
        }
    }
    return detail::complete_io(k, Event, ApcRoutine, ApcContext, IoStatusBlock, status, written);
}

}  // namespace xkrnl
