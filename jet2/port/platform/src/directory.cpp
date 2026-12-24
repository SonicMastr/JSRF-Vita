// Attributes, directories, delete, move, copy and find-first/next. FATX has no "." and ".." entries, so none are
// listed; names come in order whatever their case.
#include <windows.h>

#include <strings.h>

#include <algorithm>
#include <string>
#include <vector>

#include "file_object.h"
#include "paths.h"
#include "text.h"

namespace os = jet2::os;

namespace {

std::string resolve(const wchar_t* path) { return jet2::find_path(jet2::to_utf8(path)); }

FILETIME file_time(const os::CivilTime& time) {
    // Days since 1601-01-01 (H. Hinnant's days_from_civil), then 100 ns ticks.
    const int year = time.year - (time.month <= 2);
    const int era = year / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (153u * (unsigned)(time.month + (time.month > 2 ? -3 : 9)) + 2) / 5 + (unsigned)time.day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long long days = (long long)era * 146097 + doe - 719468 + 134774;  // 134774: 1601-01-01 to 1970-01-01
    const long long seconds = days * 86400 + time.hour * 3600 + time.minute * 60 + time.second;
    const unsigned long long ticks =
        (unsigned long long)seconds * 10000000ull + (unsigned long long)time.millisecond * 10000;
    return {(DWORD)ticks, (DWORD)(ticks >> 32)};
}

DWORD attributes_of(const os::FileInfo& info) {
    DWORD attributes = info.directory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (info.read_only) attributes |= FILE_ATTRIBUTE_READONLY;
    return attributes;
}

template <class Data>
void fill(Data& data, const os::FileInfo& info) {
    data.dwFileAttributes = attributes_of(info);
    data.ftCreationTime = file_time(info.created);
    data.ftLastAccessTime = file_time(info.accessed);
    data.ftLastWriteTime = file_time(info.modified);
    const uint64_t bytes = info.directory ? 0 : info.bytes;
    data.nFileSizeHigh = (DWORD)(bytes >> 32);
    data.nFileSizeLow = (DWORD)bytes;
}

// '*' and '?' against a name, whatever the case.
bool matches(const char* mask, const char* name) {
    if (!*mask) return !*name;
    if (*mask == '*') return matches(mask + 1, name) || (*name && matches(mask, name + 1));
    if (!*name) return false;
    if (*mask != '?' && tolower((unsigned char)*mask) != tolower((unsigned char)*name)) return false;
    return matches(mask + 1, name + 1);
}

struct Find : jet2::Object {
    Find() : Object(jet2::Kind::Find) {}
    bool waitable() const override { return false; }
    bool signaled_for(const jet2::ThreadObject&) const override { return false; }
    std::vector<WIN32_FIND_DATAW> entries;
    size_t next = 0;
};

BOOL report(os::FileError error) {
    SetLastError(jet2::win32_error(error));
    return FALSE;
}

void add_entry(Find& find, const std::string& name, const os::FileInfo& info) {
    WIN32_FIND_DATAW entry{};
    fill(entry, info);
    const std::wstring wide = jet2::to_wide(name.c_str());
    std::copy_n(wide.data(), std::min<size_t>(wide.size(), MAX_PATH - 1), entry.cFileName);
    find.entries.push_back(entry);
}

// What FindFirstFileW does for a name without wildcards: at most one entry, looked up and not searched for. CRI asks
// for the size of a sound this way while the game waits (Jet2 src/CRI/wxci.c, wxci_filesize_lower), and listing the
// folder of Professor K's 243 voices for it took 50 ms each time (Razor, 2026-12-23).
HANDLE find_one(const std::string& path, WIN32_FIND_DATAW* data) {
    const std::string where = jet2::find_path(path);
    os::FileInfo info;
    if (!os::path_info(where.c_str(), info)) {
        const size_t slash = where.find_last_of('/');
        const bool folder_there = slash == std::string::npos || os::path_info(where.substr(0, slash).c_str(), info);
        SetLastError(folder_there ? ERROR_FILE_NOT_FOUND : ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    Find* find = new Find;
    add_entry(*find, where.substr(where.find_last_of("/:") + 1), info);
    *data = find->entries[find->next++];
    return jet2::open_handle(find);
}

BOOL changed() {
    jet2::forget_listings();
    return TRUE;
}

}  // namespace

extern "C" {

BOOL GetFileAttributesExW(const wchar_t* path, GET_FILEEX_INFO_LEVELS, void* data) {
    os::FileInfo info;
    if (!os::path_info(resolve(path).c_str(), info)) return report(os::FileError::NotFound);
    fill(*static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(data), info);
    return TRUE;
}

DWORD GetFileAttributesW(const wchar_t* path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    return GetFileAttributesExW(path, GetFileExInfoStandard, &data) ? data.dwFileAttributes : INVALID_FILE_ATTRIBUTES;
}

// Nothing on the Vita's file systems corresponds to the Windows attributes the host sets.
BOOL SetFileAttributesW(const wchar_t* path, DWORD) {
    os::FileInfo info;
    return os::path_info(resolve(path).c_str(), info) ? TRUE : report(os::FileError::NotFound);
}

BOOL CreateDirectoryW(const wchar_t* path, SECURITY_ATTRIBUTES*) {
    const std::string where = resolve(path);
    os::FileInfo info;
    if (os::path_info(where.c_str(), info)) return report(os::FileError::Exists);
    os::FileError error = os::FileError::Other;
    if (os::make_directory(where.c_str(), &error)) return changed();
    return report(error == os::FileError::NotFound ? os::FileError::PathNotFound : error);
}

BOOL RemoveDirectoryW(const wchar_t* path) {
    os::FileError error = os::FileError::Other;
    return os::remove_directory(resolve(path).c_str(), &error) ? changed() : report(error);
}

BOOL DeleteFileW(const wchar_t* path) {
    const std::string where = resolve(path);
    os::FileInfo info;
    if (os::path_info(where.c_str(), info) && info.directory) return report(os::FileError::Access);
    os::FileError error = os::FileError::Other;
    return os::remove_file(where.c_str(), &error) ? changed() : report(error);
}

BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD flags) {
    const std::string source = resolve(from);
    std::string target = resolve(to);
    os::FileInfo info;
    if (!os::path_info(source.c_str(), info)) return report(os::FileError::NotFound);
    // A change of case only: the two names find the same file.
    const bool same = strcasecmp(source.c_str(), target.c_str()) == 0;
    if (same) target = jet2::native_path(jet2::to_utf8(to));
    if (!same && os::path_info(target.c_str(), info)) {
        if (!(flags & MOVEFILE_REPLACE_EXISTING)) return report(os::FileError::Exists);
        os::FileError error;
        os::remove_file(target.c_str(), &error);  // sceIoRename does not replace
    }
    os::FileError error = os::FileError::Other;
    return os::rename_path(source.c_str(), target.c_str(), &error) ? changed() : report(error);
}

BOOL CopyFileW(const wchar_t* from, const wchar_t* to, BOOL fail_if_exists) {
    os::FileError error = os::FileError::Other;
    const int in = os::file_open(resolve(from).c_str(), os::kFileRead, &error);
    if (in < 0) return report(error);
    const std::string target = resolve(to);
    os::FileInfo info;
    if (fail_if_exists && os::path_info(target.c_str(), info)) {
        os::file_close(in);
        SetLastError(ERROR_FILE_EXISTS);
        return FALSE;
    }
    const int out = os::file_open(target.c_str(), os::kFileWrite | os::kFileCreate | os::kFileTruncate, &error);
    if (out < 0) {
        os::file_close(in);
        return report(error);
    }
    std::vector<char> buffer(64 * 1024);
    uint64_t offset = 0;
    long long got;
    bool ok = true;
    while (ok && (got = os::file_read(in, buffer.data(), buffer.size(), offset)) != 0) {
        ok = got > 0 && os::file_write(out, buffer.data(), (size_t)got, offset) == got;
        if (ok) offset += (uint64_t)got;
    }
    os::file_close(in);
    os::file_close(out);
    jet2::forget_listings();
    if (!ok) return report(os::FileError::Other);
    return TRUE;
}

HANDLE FindFirstFileW(const wchar_t* pattern, WIN32_FIND_DATAW* data) {
    std::string text = jet2::to_utf8(pattern);
    std::replace(text.begin(), text.end(), '\\', '/');
    const size_t slash = text.find_last_of("/:");
    std::string mask = slash == std::string::npos ? text : text.substr(slash + 1);
    if (!mask.empty() && mask.find_first_of("*?") == std::string::npos) return find_one(text, data);
    if (mask == "*.*") mask = "*";
    const std::string folder =
        jet2::find_path(slash == std::string::npos ? std::string() : text.substr(0, slash + (text[slash] == ':')));
    std::vector<std::string> names;
    if (!os::list_directory(folder.c_str(), names)) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    std::sort(names.begin(), names.end(),
              [](const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    Find* find = new Find;
    for (const std::string& name : names) {
        os::FileInfo info;
        if (!matches(mask.c_str(), name.c_str())) continue;
        const std::string where = folder.back() == ':' ? folder + name : folder + "/" + name;
        if (!os::path_info(where.c_str(), info)) continue;
        add_entry(*find, name, info);
    }
    if (find->entries.empty()) {
        jet2::release(find);
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    *data = find->entries[find->next++];
    return jet2::open_handle(find);
}

BOOL FindNextFileW(HANDLE handle, WIN32_FIND_DATAW* data) {
    jet2::Ref<Find> find = jet2::handle_as<Find>(handle, jet2::Kind::Find);
    if (!find) return FALSE;
    if (find->next >= find->entries.size()) {
        SetLastError(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    *data = find->entries[find->next++];
    return TRUE;
}

BOOL FindClose(HANDLE handle) { return CloseHandle(handle); }

}  // extern "C"
