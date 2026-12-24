// The I/O worker. A request's OVERLAPPED says STATUS_PENDING in Internal until the worker is done with it (the game
// polls that word, FileTypeReaders.cpp); then the event is set, or the completion routine is queued to the thread that
// asked (an APC, run in its alertable waits: CAsyncFile, CRI's wxci.c).
#include "overlapped.h"

#include <windows.h>

#include <deque>

#include "parking.h"
#include "thread_object.h"
#include "thread_object.h"
#include "threads.h"
#include "wait.h"

namespace jet2 {
namespace {

constexpr ULONG_PTR kStatusOk = 0;
constexpr ULONG_PTR kStatusEndOfFile = 0xC0000011;  // STATUS_END_OF_FILE
constexpr ULONG_PTR kStatusFailed = 0xC0000001;     // STATUS_UNSUCCESSFUL

struct Request {
    Ref<File> file;
    void* buffer;
    DWORD bytes;
    uint64_t offset;
    bool write;
    OVERLAPPED* overlapped;
    LPOVERLAPPED_COMPLETION_ROUTINE routine;  // nullptr: an event (or nothing)
    ThreadObject* requester;                  // retained while a routine is owed
};

struct Queue {
    os::Mutex* mutex = os::mutex_create();
    os::Signal* work = os::signal_create();
    std::deque<Request*> requests;
    bool started = false;
};

Queue& queue() {
    static Queue* q = new Queue;
    return *q;
}

DWORD error_of(ULONG_PTR status) {
    return status == kStatusOk ? ERROR_SUCCESS : status == kStatusEndOfFile ? ERROR_HANDLE_EOF : ERROR_GEN_FAILURE;
}

void store_status(OVERLAPPED* overlapped, ULONG_PTR status) {
    __atomic_store_n((jet2_atomic_ulong_ptr*)(uintptr_t)&overlapped->Internal, status, __ATOMIC_RELEASE);
}

ULONG_PTR load_status(const OVERLAPPED* overlapped) {
    return __atomic_load_n((const jet2_atomic_ulong_ptr*)(uintptr_t)&overlapped->Internal, __ATOMIC_ACQUIRE);
}

bool still_pending(const void* overlapped) {
    return load_status(static_cast<const OVERLAPPED*>(overlapped)) == STATUS_PENDING;
}

void finish(Request& request, DWORD moved, bool failed) {
    OVERLAPPED* const overlapped = request.overlapped;
    const HANDLE event = request.routine ? nullptr : overlapped->hEvent;
    const ULONG_PTR status = failed                                              ? kStatusFailed
                             : (!request.write && moved == 0 && request.bytes > 0) ? kStatusEndOfFile
                                                                                   : kStatusOk;
    overlapped->InternalHigh = moved;
    // From here the caller may free or reuse the OVERLAPPED (with an event or a poll).
    store_status(overlapped, status);
    unpark_all(&overlapped->Internal);
    if (event) SetEvent(event);
    if (!request.routine) return;
    ThreadObject* requester = request.requester;
    const LPOVERLAPPED_COMPLETION_ROUTINE routine = request.routine;
    const DWORD error = error_of(status);
    queue_apc(*requester, [routine, error, moved, overlapped] { routine(error, moved, overlapped); });
    {
        SyncGuard guard;
        --requester->pending_io;
    }
    release(requester);
}

void run(Request& request) {
    DWORD moved = 0;
    bool failed = false;
    char* at = static_cast<char*>(request.buffer);
    while (moved < request.bytes) {
        const long long step =
            request.write
                ? os::file_write(request.file->descriptor, at + moved, request.bytes - moved, request.offset + moved)
                : os::file_read(request.file->descriptor, at + moved, request.bytes - moved, request.offset + moved);
        if (step < 0) failed = true;
        if (step <= 0) break;
        moved += (DWORD)step;
    }
    finish(request, moved, failed);
}

DWORD worker(void*) {
    Queue& q = queue();
    for (;;) {
        os::signal_wait(q.work, os::kForever);
        os::mutex_lock(q.mutex);
        Request* request = q.requests.front();
        q.requests.pop_front();
        os::mutex_unlock(q.mutex);
        run(*request);
        delete request;
    }
}

void submit(Request* request) {
    Queue& q = queue();
    os::mutex_lock(q.mutex);
    const bool start = !q.started;
    q.started = true;
    q.requests.push_back(request);
    os::mutex_unlock(q.mutex);
    if (start) CloseHandle(start_thread(Role::IoWorker, worker, nullptr));
    os::signal_post(q.work);
}

Request* make_request(File& file, void* buffer, DWORD bytes, OVERLAPPED* overlapped, bool write) {
    retain(&file);
    Request* request = new Request{Ref<File>(&file), buffer, bytes,
                                   (uint64_t)overlapped->OffsetHigh << 32 | overlapped->Offset, write, overlapped,
                                   nullptr, nullptr};
    overlapped->InternalHigh = 0;
    store_status(overlapped, STATUS_PENDING);
    return request;
}

// A read starting past the end fails at once, as Windows fails it.
bool past_end(File& file, DWORD bytes, OVERLAPPED* overlapped) {
    const uint64_t offset = (uint64_t)overlapped->OffsetHigh << 32 | overlapped->Offset;
    if (bytes == 0 || offset < file_bytes(file)) return false;
    overlapped->InternalHigh = 0;
    store_status(overlapped, kStatusEndOfFile);
    SetLastError(ERROR_HANDLE_EOF);
    return true;
}

BOOL submit_evented(File& file, void* buffer, DWORD bytes, DWORD* done, OVERLAPPED* overlapped, bool write) {
    if (done) *done = 0;
    if (!write && past_end(file, bytes, overlapped)) return FALSE;
    if (overlapped->hEvent) ResetEvent(overlapped->hEvent);
    submit(make_request(file, buffer, bytes, overlapped, write));
    SetLastError(ERROR_IO_PENDING);
    return FALSE;
}

}  // namespace

BOOL read_later(File& file, void* out, DWORD bytes, DWORD* done, OVERLAPPED* overlapped) {
    return submit_evented(file, out, bytes, done, overlapped, false);
}

BOOL write_later(File& file, const void* in, DWORD bytes, DWORD* done, OVERLAPPED* overlapped) {
    return submit_evented(file, const_cast<void*>(in), bytes, done, overlapped, true);
}

void complete_at_once(OVERLAPPED* overlapped, DWORD bytes, bool end_of_file) {
    const HANDLE event = overlapped->hEvent;
    overlapped->InternalHigh = bytes;
    store_status(overlapped, end_of_file ? kStatusEndOfFile : kStatusOk);
    if (event) SetEvent(event);
}

}  // namespace jet2

extern "C" {

BOOL ReadFileEx(HANDLE handle, void* out, DWORD bytes, OVERLAPPED* overlapped, LPOVERLAPPED_COMPLETION_ROUTINE done) {
    jet2::Ref<jet2::File> file = jet2::handle_as<jet2::File>(handle, jet2::Kind::File);
    if (!file) return FALSE;
    if (!file->overlapped || !overlapped || !done) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (jet2::past_end(*file, bytes, overlapped)) return FALSE;
    jet2::ThreadObject& self = jet2::current_thread();
    jet2::Request* request = jet2::make_request(*file, out, bytes, overlapped, false);
    request->routine = done;
    request->requester = &self;
    jet2::retain(&self);
    {
        jet2::SyncGuard guard;
        ++self.pending_io;
    }
    jet2::submit(request);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

BOOL GetOverlappedResult(HANDLE, OVERLAPPED* overlapped, DWORD* bytes, BOOL wait) {
    while (jet2::load_status(overlapped) == STATUS_PENDING) {
        if (!wait) {
            SetLastError(ERROR_IO_INCOMPLETE);
            return FALSE;
        }
        jet2::park(&overlapped->Internal, jet2::still_pending, overlapped, jet2::os::kForever);
    }
    if (bytes) *bytes = (DWORD)overlapped->InternalHigh;
    const DWORD error = jet2::error_of(jet2::load_status(overlapped));
    if (error == ERROR_SUCCESS) return TRUE;
    SetLastError(error);
    return FALSE;
}

}  // extern "C"
