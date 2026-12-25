// CreateFile and the synchronous calls on an open file.
#include <windows.h>

#include "file_object.h"
#include "overlapped.h"
#include "paths.h"
#include "text.h"
#include "trace.h"

namespace jet2 {

File::File(int descriptor, std::string where, unsigned open_flags, DWORD flags)
    : Object(Kind::File),
      data(descriptor, where, open_flags),
      path(std::move(where)),
      overlapped((flags & FILE_FLAG_OVERLAPPED) != 0),
      delete_on_close((flags & FILE_FLAG_DELETE_ON_CLOSE) != 0),
      position_mutex(os::mutex_create()) {}

File::~File() {
    data.close();
    if (delete_on_close) {
        os::FileError error;
        os::remove_file(path.c_str(), &error);
    }
    os::mutex_destroy(position_mutex);
}

uint64_t file_bytes(File& file) {
    os::FileInfo info;
    return file.data.info(info) ? info.bytes : 0;
}

DWORD win32_error(os::FileError error) {
    switch (error) {
        case os::FileError::None: return ERROR_SUCCESS;
        case os::FileError::NotFound: return ERROR_FILE_NOT_FOUND;
        case os::FileError::PathNotFound: return ERROR_PATH_NOT_FOUND;
        case os::FileError::Exists: return ERROR_ALREADY_EXISTS;
        case os::FileError::Access: return ERROR_ACCESS_DENIED;
        case os::FileError::NotEmpty: return ERROR_DIR_NOT_EMPTY;
        case os::FileError::NoSpace: return ERROR_DISK_FULL;
        case os::FileError::Other: return ERROR_GEN_FAILURE;
    }
    return ERROR_GEN_FAILURE;
}

}  // namespace jet2

using jet2::File;
using jet2::Kind;
namespace os = jet2::os;

namespace {

jet2::Ref<File> file_of(HANDLE handle) { return jet2::handle_as<File>(handle, Kind::File); }

// ERROR_PATH_NOT_FOUND rather than FILE_NOT_FOUND when the folder is missing.
DWORD not_found(const std::string& path) {
    const size_t slash = path.find_last_of("/:");
    if (slash == std::string::npos) return ERROR_FILE_NOT_FOUND;
    os::FileInfo info;
    const std::string folder = path.substr(0, path[slash] == ':' ? slash + 1 : slash);
    return os::path_info(folder.c_str(), info) && info.directory ? ERROR_FILE_NOT_FOUND : ERROR_PATH_NOT_FOUND;
}

// Reads or writes at the file pointer, or at an OVERLAPPED's offset on a handle that completes at once.
BOOL transfer(File& file, void* buffer, DWORD bytes, DWORD* done, OVERLAPPED* at, bool write) {
    if (done) *done = 0;
    os::mutex_lock(file.position_mutex);
    const uint64_t offset = at ? ((uint64_t)at->OffsetHigh << 32 | at->Offset) : file.position;
    const long long moved = write ? file.data.write(buffer, bytes, offset) : file.data.read(buffer, bytes, offset);
    if (moved >= 0) file.position = offset + (uint64_t)moved;
    os::mutex_unlock(file.position_mutex);

    if (moved < 0) {
        SetLastError(ERROR_GEN_FAILURE);
        return FALSE;
    }
    if (done) *done = (DWORD)moved;
    if (!at) return TRUE;
    const bool end = !write && moved == 0 && bytes > 0;
    jet2::complete_at_once(at, (DWORD)moved, end);
    if (end) {
        SetLastError(ERROR_HANDLE_EOF);
        return FALSE;
    }
    return TRUE;
}

// CreateFile of a file to read that should be there: opened at once, since a question about the path first goes through
// the same folders as the open. False for what is no file, which CreateFileW looks at in full.
bool open_to_read(const std::string& path, DWORD flags, HANDLE* handle) {
    os::FileError error = os::FileError::Other;
    const int descriptor = os::file_open(path.c_str(), os::kFileRead, &error);
    if (descriptor < 0) {
        if (error != os::FileError::NotFound) return false;
        jet2::trace_failed_open(path.c_str(), "not there");
        SetLastError(not_found(path));
        *handle = INVALID_HANDLE_VALUE;
        return true;
    }
    os::FileInfo info;
    if (os::file_info(descriptor, info) && info.directory) {
        os::file_close(descriptor);
        return false;
    }
    *handle = jet2::open_handle(new File(descriptor, path, os::kFileRead, flags));
    SetLastError(ERROR_SUCCESS);
    return true;
}

BOOL seek(HANDLE handle, long long distance, DWORD method, long long* now) {
    jet2::Ref<File> file = file_of(handle);
    if (!file) return FALSE;
    if (method > FILE_END) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    os::mutex_lock(file->position_mutex);
    const long long from = method == FILE_BEGIN ? 0
                           : method == FILE_CURRENT ? (long long)file->position
                                                    : (long long)jet2::file_bytes(*file);
    const long long target = from + distance;
    if (target >= 0) file->position = (uint64_t)target;
    os::mutex_unlock(file->position_mutex);
    if (target < 0) {
        SetLastError(ERROR_NEGATIVE_SEEK);
        return FALSE;
    }
    *now = target;
    return TRUE;
}

}  // namespace

extern "C" {

HANDLE CreateFileW(const wchar_t* name, DWORD access, DWORD, SECURITY_ATTRIBUTES*, DWORD creation, DWORD flags,
                   HANDLE) {
    const std::string path = jet2::native_path(jet2::to_utf8(name));
    os::FileInfo info;
    HANDLE there;
    if (creation == OPEN_EXISTING && !(access & (GENERIC_WRITE | GENERIC_ALL)) && open_to_read(path, flags, &there))
        return there;
    const bool exists = os::path_info(path.c_str(), info);
    if (exists && info.directory) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    const bool creates = creation == CREATE_NEW || creation == CREATE_ALWAYS || creation == OPEN_ALWAYS;
    if (creation == CREATE_NEW && exists) {
        SetLastError(ERROR_FILE_EXISTS);
        return INVALID_HANDLE_VALUE;
    }
    if (!exists && !creates) {
        jet2::trace_failed_open(path.c_str(), "not there");
        SetLastError(not_found(path));
        return INVALID_HANDLE_VALUE;
    }
    unsigned open = 0;
    if (access & (GENERIC_READ | GENERIC_ALL)) open |= os::kFileRead;
    if (access & (GENERIC_WRITE | GENERIC_ALL)) open |= os::kFileWrite;
    if (creates) open |= os::kFileCreate;
    if (creation == CREATE_ALWAYS || creation == TRUNCATE_EXISTING) open |= os::kFileTruncate | os::kFileWrite;
    if (creation == CREATE_NEW) open |= os::kFileExclusive | os::kFileWrite;
    if (creation == OPEN_ALWAYS) open |= os::kFileWrite;
    os::FileError error = os::FileError::Other;
    const int descriptor = os::file_open(path.c_str(), open, &error);
    if (descriptor < 0) {
        jet2::trace_failed_open(path.c_str(), "the system refused");
        SetLastError(error == os::FileError::NotFound ? not_found(path) : jet2::win32_error(error));
        return INVALID_HANDLE_VALUE;
    }
    const bool said_exists = exists && (creation == CREATE_ALWAYS || creation == OPEN_ALWAYS);
    HANDLE handle = jet2::open_handle(new File(descriptor, path, open, flags));
    SetLastError(said_exists ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS);
    return handle;
}

BOOL KernelReadFile(HANDLE handle, void* out, DWORD bytes, DWORD* read, OVERLAPPED* overlapped) {
    jet2::trace_call("ReadFile", __builtin_return_address(0));
    jet2::Ref<File> file = file_of(handle);
    if (!file) return FALSE;
    if (overlapped && file->overlapped) return jet2::read_later(*file, out, bytes, read, overlapped);
    return transfer(*file, out, bytes, read, overlapped, false);
}

BOOL KernelWriteFile(HANDLE handle, const void* in, DWORD bytes, DWORD* written, OVERLAPPED* overlapped) {
    jet2::Ref<File> file = file_of(handle);
    if (!file) return FALSE;
    if (overlapped && file->overlapped) return jet2::write_later(*file, in, bytes, written, overlapped);
    return transfer(*file, const_cast<void*>(in), bytes, written, overlapped, true);
}

BOOL SetFilePointerEx(HANDLE handle, LARGE_INTEGER distance, LARGE_INTEGER* position, DWORD method) {
    long long now = 0;
    if (!seek(handle, distance.QuadPart, method, &now)) return FALSE;
    if (position) position->QuadPart = now;
    return TRUE;
}

DWORD SetFilePointer(HANDLE handle, LONG low, LONG* high, DWORD method) {
    const long long distance = high ? (long long)((uint64_t)(uint32_t)*high << 32 | (uint32_t)low) : (long long)low;
    long long now = 0;
    if (!seek(handle, distance, method, &now)) return INVALID_SET_FILE_POINTER;
    if (high) *high = (LONG)(now >> 32);
    SetLastError(ERROR_SUCCESS);  // 0xFFFFFFFF can be a real position
    return (DWORD)now;
}

BOOL GetFileSizeEx(HANDLE handle, LARGE_INTEGER* size) {
    jet2::Ref<File> file = file_of(handle);
    if (!file) return FALSE;
    size->QuadPart = (LONGLONG)jet2::file_bytes(*file);
    return TRUE;
}

DWORD GetFileSize(HANDLE handle, DWORD* high) {
    LARGE_INTEGER size;
    if (!GetFileSizeEx(handle, &size)) return INVALID_FILE_SIZE;
    if (high) *high = (DWORD)(size.QuadPart >> 32);
    SetLastError(ERROR_SUCCESS);
    return (DWORD)size.QuadPart;
}

BOOL FlushFileBuffers(HANDLE handle) {
    jet2::Ref<File> file = file_of(handle);
    if (!file) return FALSE;
    file->data.sync();
    return TRUE;
}

}  // extern "C"
