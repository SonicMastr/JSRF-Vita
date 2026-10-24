#pragma once
// The few operating-system services the shared host code (the log, the command line's defaults, the hash log's build
// id) needs that neither the C++ library nor xplat provides. One implementation per OS, each in its own directory
// (win32/platform.cpp), so no shared source includes an OS header.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>

namespace host::platform {

// The running executable's file (jsrf.exe, or a test program); empty if the OS cannot say.
std::filesystem::path executable_path();

// A host file path as an OS file path. Desktop paths are unchanged; Vita relative paths use ux0:data/jsrf/ (M15-D3).
std::filesystem::path file_path(const std::filesystem::path& file);
// Identity for input/output collision checks. Desktop resolves filesystem aliases;
// Vita normalizes device-rooted FAT names without unsupported newlib realpath.
std::filesystem::path comparison_path(const std::filesystem::path& file);

// The OS's id of the calling thread, as the log prints it.
uint32_t current_thread_id();

// Ends the process at once with `code`: no static destructors, no atexit handlers, no waiting for other threads. On Windows
// that is TerminateProcess: std::_Exit there is ExitProcess, which runs the loader's shutdown (heap and critical-section
// teardown) while the game's threads still run, and one of them could fault in ntdll's RtlpWaitOnCriticalSection (about 1
// run in 100 under load, and 11 of 12 under a debugger, on the commit before the recorder trim as on after it).
[[noreturn]] void exit_process_now(int code);

// Peak bytes allocated through the host C/C++ heap, when the runtime exposes them (M15-D4).
std::optional<size_t> heap_high_water();

// Opens `file` with an fopen `mode` ("wb", "rb", ...): on Windows through the wide-character path, so a path outside
// the ANSI code page works. nullptr on failure.
FILE* open_file(const std::filesystem::path& file, const char* mode);

// Opens (creates or truncates) the log file for binary writing, so that other processes may read it while the host
// runs (tail it) but none may write it. nullptr on failure.
FILE* open_log_file(const std::filesystem::path& file);

// Crash-path writes (log::write_crash): `size` bytes to the file descriptor, past stdio's buffers and stream locks.
// write_to_file writes to the OS file under `file`, which must be open.
void write_to_stderr(const char* bytes, size_t size);
void write_to_file(FILE* file, const char* bytes, size_t size);

}  // namespace host::platform
