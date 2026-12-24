#include "fake_console.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>

#include "shim/xtl.h"

namespace fake {
namespace {

constexpr int64_t kRate = 44100;

struct Buffer {
    std::vector<uint8_t> data;
    std::vector<uint8_t> fresh;  // per 4-byte frame: written since the cursor last passed it
    uint64_t cursor = 0;         // frames played since the last SetCurrentPosition
    int64_t owed = 0;            // frames * 1000000 not yet played
    bool playing = false;
};

struct File {
    std::string name;
    std::vector<uint8_t> bytes;
};

constexpr int kServerThread = 1, kGameThread = 2;
constexpr int64_t kVblank = 16683;  // 59.94 Hz

struct Read {
    int thread;
    int64_t done_at;
    File *file;
    uint8_t *out;
    DWORD bytes;
    OVERLAPPED *overlapped;
    LPOVERLAPPED_COMPLETION_ROUTINE routine;
};

int64_t g_now;
int g_thread = kGameThread;
void (*g_server)();
int64_t g_next_vblank = kVblank;
bool g_server_waits;       // a vblank passed while the game held a critical section
int g_game_holds;          // the critical sections the game holds, counted with their recursion
int64_t g_open_latency;
int g_priority[3];
int64_t g_mixer_stalled_until;
int64_t g_latency_least = 2000, g_latency_most = 10000;
uint32_t g_random = 1;
SoundCounts g_counts;
uint64_t g_reads_done;
std::vector<LogLine> g_log;
std::map<std::string, File> g_files;
std::vector<Buffer *> g_buffers;
std::deque<Read> g_reads;

void run_server() {
    g_server_waits = false;
    g_thread = kServerThread;
    g_server();
    g_thread = kGameThread;
}

void play_for(int64_t microseconds) {
    for (Buffer *b : g_buffers) {
        if (!b->playing) continue;
        b->owed += microseconds * kRate;
        const size_t frames = b->data.size() / 4;
        while (b->owed >= 1000000) {
            b->owed -= 1000000;
            uint8_t &fresh = b->fresh[b->cursor % frames];
            if (!fresh) g_counts.stale++;
            fresh = 0;
            g_counts.played++;
            b->cursor++;
        }
    }
}

}  // namespace

void add_file(const std::string &name, std::vector<uint8_t> bytes) { g_files[name] = File{name, std::move(bytes)}; }
int64_t now_us() { return g_now; }

static void pass_time(int64_t us) {
    if (us <= g_now) return;
    const int64_t mixing_from = g_now > g_mixer_stalled_until ? g_now : g_mixer_stalled_until;
    if (us > mixing_from) play_for(us - mixing_from);
    g_now = us;
}

void advance_to(int64_t us) {
    while (g_thread == kGameThread && g_server && g_next_vblank <= us) {
        pass_time(g_next_vblank);
        g_next_vblank += kVblank;
        if (g_game_holds)
            g_server_waits = true;
        else
            run_server();
    }
    pass_time(us);
}

void set_server(void (*server)()) {
    g_server = server;
    g_next_vblank = g_now + kVblank;
}
void set_open_latency(int64_t most_us) { g_open_latency = most_us; }

static void open_takes_time() {
    if (g_open_latency) advance_to(g_now + random_below((uint32_t)g_open_latency));
}

void set_read_latency(int64_t least_us, int64_t most_us) {
    g_latency_least = least_us;
    g_latency_most = most_us;
}

void stall_mixer_until(int64_t us) { g_mixer_stalled_until = us; }
SoundCounts sound_counts() { return g_counts; }
uint64_t reads_done() { return g_reads_done; }
const std::vector<LogLine> &log_lines() { return g_log; }
void seed(uint32_t value) { g_random = value ? value : 1; }

uint32_t random_below(uint32_t n) {
    g_random ^= g_random << 13;
    g_random ^= g_random >> 17;
    g_random ^= g_random << 5;
    return g_random % n;
}

}  // namespace fake

using fake::g_now;

extern "C" {

// --- the clock ---

BOOL QueryPerformanceCounter(LARGE_INTEGER *out) {
    fake::advance_to(g_now + 1);  // CRI busy-waits on it
    out->QuadPart = g_now;
    return 1;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER *out) {
    out->QuadPart = 1000000;
    return 1;
}

void Sleep(DWORD milliseconds) { fake::advance_to(g_now + (int64_t)milliseconds * 1000); }

DWORD SleepEx(DWORD milliseconds, BOOL alertable) {
    auto mine = fake::g_reads.begin();
    while (mine != fake::g_reads.end() && mine->thread != fake::g_thread) ++mine;
    if (alertable && mine != fake::g_reads.end()) {
        const int64_t until = g_now + (milliseconds ? (int64_t)milliseconds * 1000 : 1000);
        if (mine->done_at <= until) {
            const fake::Read read = *mine;
            fake::g_reads.erase(mine);
            fake::advance_to(read.done_at);
            const size_t offset = read.overlapped->Offset;
            const size_t size = read.file->bytes.size();
            const DWORD moved =
                offset >= size ? 0 : (DWORD)(size - offset < read.bytes ? size - offset : read.bytes);
            memcpy(read.out, read.file->bytes.data() + offset, moved);
            fake::g_reads_done++;
            read.routine(0, moved, read.overlapped);
            return 0xC0;  // WAIT_IO_COMPLETION
        }
        fake::advance_to(until);
        return 0;
    }
    Sleep(milliseconds);
    return 0;
}

// --- files ---

HANDLE CreateFile(const char *name, DWORD, DWORD, void *, DWORD, DWORD, HANDLE) {
    fake::open_takes_time();
    auto found = fake::g_files.find(name);
    return found == fake::g_files.end() ? (HANDLE)0 : (HANDLE)&found->second;
}

HANDLE FindFirstFile(const char *name, WIN32_FIND_DATA *data) {
    fake::open_takes_time();
    auto found = fake::g_files.find(name);
    if (found == fake::g_files.end()) return (HANDLE)-1;
    memset(data, 0, sizeof *data);
    data->nFileSizeLow = (DWORD)found->second.bytes.size();
    return (HANDLE)&found->second;
}

BOOL CloseHandle(HANDLE) { return 1; }

BOOL ReadFileEx(HANDLE handle, void *out, DWORD bytes, OVERLAPPED *overlapped,
                LPOVERLAPPED_COMPLETION_ROUTINE routine) {
    fake::File *file = (fake::File *)handle;
    if (!file || overlapped->Offset >= file->bytes.size()) return 0;
    const int64_t latency =
        fake::g_latency_least +
        fake::random_below((uint32_t)(fake::g_latency_most - fake::g_latency_least + 1));
    fake::g_reads.push_back({fake::g_thread, g_now + latency, file, (uint8_t *)out, bytes, overlapped, routine});
    return 1;
}

BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *) { abort(); }
DWORD SetFilePointer(HANDLE, LONG, LONG *, DWORD) { abort(); }

char *lstrcpyA(char *to, const char *from) { return strcpy(to, from); }
char *lstrcatA(char *to, const char *from) { return strcat(to, from); }
int lstrlenA(const char *s) { return (int)strlen(s); }
int lstrcmpiA(const char *a, const char *b) { return strcasecmp(a, b); }

int wsprintf(char *out, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const int n = vsprintf(out, format, args);
    va_end(args);
    return n;
}

// --- threads and locks ---

HANDLE CreateThread(void *, DWORD, void *, void *, DWORD, DWORD *id) {
    static DWORD next = 100;
    *id = next;
    return (HANDLE)(uintptr_t)next++;
}
void ExitThread(DWORD) { abort(); }
DWORD GetCurrentThreadId() { return (DWORD)fake::g_thread; }
int GetThreadPriority(HANDLE) { return fake::g_priority[fake::g_thread]; }
BOOL SetThreadPriority(HANDLE handle, int priority) {
    if (handle == (HANDLE)-2) fake::g_priority[fake::g_thread] = priority;  // GetCurrentThread
    return 1;
}
BOOL SetThreadPriorityBoost(HANDLE, BOOL) { return 1; }
DWORD ResumeThread(HANDLE) { return 0; }
DWORD SuspendThread(HANDLE) { return 0; }
void InitializeCriticalSection(CRITICAL_SECTION *) {}
// The server runs only nested inside the game's waits, and never while the game holds one: nothing to block on.
void EnterCriticalSection(CRITICAL_SECTION *) {
    if (fake::g_thread == fake::kGameThread) fake::g_game_holds++;
}
void LeaveCriticalSection(CRITICAL_SECTION *) {
    if (fake::g_thread != fake::kGameThread) return;
    if (--fake::g_game_holds == 0 && fake::g_server_waits) fake::run_server();
}
void D3DDevice_BlockUntilVerticalBlank() {}
void HostLogLine(const char *line) {
    printf("[%9.3f] %s\n", g_now / 1e6, line);
    fake::g_log.push_back({g_now, line});
}
unsigned long long jet2_stream_now_us(void) { return (unsigned long long)g_now; }
void NoOp() {}
int HeapDestroy(HANDLE) { return 1; }
int HeapFree(HANDLE, DWORD, void *) { return 1; }

// --- DirectSound ---

HRESULT IDirectSound_CreateSoundBuffer(void *, DSBUFFERDESC *desc, void **out, void *) {
    fake::Buffer *b = new fake::Buffer;
    b->data.assign(desc->dwBufferBytes, 0);
    b->fresh.assign(desc->dwBufferBytes / 4, 0);
    fake::g_buffers.push_back(b);
    *out = b;
    return 0;
}

HRESULT IDirectSoundBuffer_Lock(void *handle, DWORD offset, DWORD bytes, void **first, DWORD *first_bytes,
                                void **second, DWORD *second_bytes, DWORD) {
    fake::Buffer &b = *(fake::Buffer *)handle;
    const DWORD size = (DWORD)b.data.size();
    offset %= size;
    if (bytes > size) bytes = size;
    const DWORD head = bytes < size - offset ? bytes : size - offset;
    *first = b.data.data() + offset;
    *first_bytes = head;
    if (second) *second = bytes > head ? b.data.data() : nullptr;
    if (second_bytes) *second_bytes = bytes - head;
    return 0;
}

HRESULT IDirectSoundBuffer_Unlock(void *handle, void *first, DWORD first_bytes, void *, DWORD) {
    fake::Buffer &b = *(fake::Buffer *)handle;
    const size_t from = ((uint8_t *)first - b.data.data()) / 4;
    for (size_t i = 0; i < first_bytes / 4; i++) b.fresh[(from + i) % b.fresh.size()] = 1;
    return 0;
}

HRESULT IDirectSoundBuffer_Play(void *handle, DWORD, DWORD, DWORD) {
    ((fake::Buffer *)handle)->playing = true;
    return 0;
}
HRESULT IDirectSoundBuffer_Stop(void *handle) {
    ((fake::Buffer *)handle)->playing = false;
    return 0;
}
HRESULT IDirectSoundBuffer_GetStatus(void *handle, DWORD *status) {
    *status = ((fake::Buffer *)handle)->playing ? 5 : 0;
    return 0;
}
HRESULT IDirectSoundBuffer_GetCurrentPosition(void *handle, DWORD *play, DWORD *write) {
    fake::Buffer &b = *(fake::Buffer *)handle;
    const DWORD at = (DWORD)(b.cursor % (b.data.size() / 4)) * 4;
    if (play) *play = at;
    if (write) *write = at;
    return 0;
}
HRESULT IDirectSoundBuffer_SetCurrentPosition(void *handle, DWORD bytes) {
    ((fake::Buffer *)handle)->cursor = bytes / 4;
    return 0;
}
HRESULT IDirectSoundBuffer_SetFrequency(void *, DWORD) { return 0; }
HRESULT IDirectSoundBuffer_SetVolume(void *, LONG) { return 0; }
HRESULT IDirectSoundBuffer_SetHeadroom(void *, DWORD) { return 0; }
DWORD IDirectSoundBuffer_Release(void *) { return 0; }

}  // extern "C"
