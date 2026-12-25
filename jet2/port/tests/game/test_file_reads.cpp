// The game's read of a disc file (FileManager::BeginReadFromPath) and the start of its cache builder, run on the PC
// against a small world of Windows calls that notes each one: a file of the disc is opened where it is, and nothing asks
// for, makes or removes a copy of it on Z:.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

typedef int BOOL;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef void* HANDLE;
#define __ptr32   // the shadow tree's mark on a pointer kept in a 32-bit word
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
enum { GENERIC_READ = 1, OPEN_EXISTING = 3, MEM_COMMIT = 1, MEM_RESERVE = 2, PAGE_READWRITE = 4 };
struct LARGE_INTEGER { long long QuadPart; };
struct OVERLAPPED { DWORD Internal; };
struct WIN32_FIND_DATA { char name[4]; };

static std::vector<std::string> calls;
static char block[4096];

HANDLE CreateFile(const char* name, DWORD, DWORD, void*, DWORD, DWORD, HANDLE) {
    calls.push_back(std::string("open ") + name);
    return std::strstr(name, "missing") ? INVALID_HANDLE_VALUE : (HANDLE)1;
}
HANDLE FindFirstFile(const char* name, WIN32_FIND_DATA*) { calls.push_back(std::string("find ") + name); return INVALID_HANDLE_VALUE; }
BOOL DeleteFile(const char* name) { calls.push_back(std::string("delete ") + name); return TRUE; }
BOOL FileExists(const char* name) { calls.push_back(std::string("exists ") + name); return FALSE; }
BOOL CloseHandle(HANDLE) { return TRUE; }
DWORD GetFileSize(HANDLE, DWORD*) { return 1000; }
DWORD XGetDiskSectorSize(const char*) { return 2048; }
void* VirtualAlloc(void*, size_t bytes, DWORD, DWORD) { return bytes <= sizeof block ? block : nullptr; }
void virtualFree(void*) {}
static DWORD bytes_read;
BOOL ReadFile(HANDLE, void*, DWORD bytes, DWORD*, OVERLAPPED*) { bytes_read = bytes; return FALSE; }
DWORD GetLastError() { return 0x3E5; }   // ERROR_IO_PENDING
BOOL QueryPerformanceCounter(LARGE_INTEGER*) { return TRUE; }

struct FileManager {
    BOOL pathFilePending = 0, pathFileShouldBeCached = 0;
    void** pathFileBuf = nullptr;
    HANDLE file = nullptr;
    OVERLAPPED pathFileOverlapped{};
    char pathFileName[260] = {};
    DWORD fileSize = 0;
    UINT readAttempts = 0;
    LARGE_INTEGER pathFilePerfCount{};
    BOOL BeginReadFromPath(char* filePath, void** buf);
};

// the cache builder's start
struct CActSequence {};
enum { eACTID_CACHEBUILDER = 1 };
typedef int eACTFLAG;
struct ActMan { void* GetAction(int) { return nullptr; } };
static ActMan act_man;
static ActMan* g_lpActMan = &act_man;
static int builders;
struct CCacheBuilder { CCacheBuilder(CActSequence*, int, eACTFLAG) { ++builders; } };

#include "file_reads.inc"

static int failures;
static void check(bool holds, const char* what) {
    if (holds) return;
    ++failures;
    std::printf("file reads: not so: %s\n", what);
    for (const std::string& call : calls) std::printf("    %s\n", call.c_str());
}

int main() {
    {
        FileManager files;
        void* read = nullptr;
        char path[] = "D:\\Media\\Event\\Event\\e023.dat";
        check(files.BeginReadFromPath(path, &read) == TRUE && read == block && files.pathFilePending, "a disc file is read");
        check(calls == std::vector<std::string>{"open D:\\Media\\Event\\Event\\e023.dat"}, "by one open, on the disc");
        check(bytes_read == 2048 && files.fileSize == 1000, "in whole sectors");
        check(!files.pathFileShouldBeCached, "and is not copied to Z:");
    }
    calls.clear();
    {
        FileManager files;
        void* read = nullptr;
        char path[] = "Z:\\Media\\Mark\\DEFAULT\\JSRF_TEXS0.JTX";
        check(files.BeginReadFromPath(path, &read) == TRUE, "a picture the game itself made on Z: is read");
        check(calls == std::vector<std::string>{"open Z:\\Media\\Mark\\DEFAULT\\JSRF_TEXS0.JTX"}, "from there");
    }
    calls.clear();
    {
        FileManager files;
        void* read = nullptr;
        char path[] = "D:\\Media\\missing.dat";
        check(files.BeginReadFromPath(path, &read) == FALSE && files.readAttempts == 1 && !files.pathFilePending,
              "a file that is not there is an attempt more");
    }
    calls.clear();
    CActSequence sequence;
    StartBuildCacheIfNeeded(&sequence);
    check(builders == 0 && calls.empty(), "nothing copies the disc to Z: during the opening");
    if (failures == 0) std::printf("file reads: the disc's files are read where they are\n");
    return failures != 0;
}
