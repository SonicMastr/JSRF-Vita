// Spec M2 §3.2 spike, kept as a permanent test (ctest "header_overwrite"). This executable is linked like
// jsrf.exe (base 0x10000, fixed, no SafeSEH table). It turns its own PE header page into the XBE/PE hybrid
// header (M2-D3: XBE header bytes, "MZ", e_lfanew and a copy of the NT headers), then checks that what Windows
// still reads from that page keeps working. Each check prints PASS or FAIL, and the exit code is the number of
// failures. A plain XBE-header overwrite crashed the first exception, which is why the page is a hybrid.
#include <windows.h>
#include <dbghelp.h>
#include <intrin.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "cli.h"
#include "loader/xbe_header.h"
#include "xbe_builder.h"

namespace {

int g_failures = 0;

void report(const char* what, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

// --- SEH through a frame registered by hand on the fs:[0] chain, the way the XBE's own code builds them.
struct SehRegistration {
    SehRegistration* next;
    void* handler;
};

constexpr DWORD kTestException = 0xE0001234;   // an application-defined, continuable exception code
volatile LONG g_handler_calls = 0;

EXCEPTION_DISPOSITION __cdecl raw_handler(EXCEPTION_RECORD* record, void*, CONTEXT*, void*) {
    if (record->ExceptionCode != kTestException) return ExceptionContinueSearch;
    InterlockedIncrement(&g_handler_calls);
    // RaiseException raises continuable exceptions, so execution resumes after the RaiseException call.
    return ExceptionContinueExecution;
}

// C4733 warns that the handler is not registered as a SafeSEH handler. This executable is linked /SAFESEH:NO on
// purpose, exactly like jsrf.exe, because the XBE's own exception handlers cannot be registered either.
#pragma warning(push)
#pragma warning(disable : 4733)
bool raw_seh_dispatches() {
    SehRegistration registration{reinterpret_cast<SehRegistration*>(uintptr_t(__readfsdword(0))),
                                 reinterpret_cast<void*>(&raw_handler)};
    __writefsdword(0, DWORD(uintptr_t(&registration)));       // push our frame onto the chain
    RaiseException(kTestException, 0, 0, nullptr);
    __writefsdword(0, DWORD(uintptr_t(registration.next)));   // and pop it again
    return g_handler_calls == 1;
}
#pragma warning(pop)

// --- C++ exceptions use the same SEH machinery, through the compiler's frame handler.
bool cxx_exceptions_work() {
    try {
        throw std::runtime_error("spike");
    } catch (const std::runtime_error& e) {
        return std::string(e.what()) == "spike";
    }
}

// --- MiniDumpWriteDump reads the module list, including our module's header.
bool minidump_is_readable() {
    const auto path = std::filesystem::temp_directory_path() /
                      ("jsrf_header_spike_" + std::to_string(GetCurrentProcessId()) + ".dmp");
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, nullptr, nullptr,
                                nullptr) != FALSE;
    // "Readable" means DbgHelp can parse the dump back: its module list must be present and non-empty.
    HANDLE mapping = ok ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    void* view = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    MINIDUMP_DIRECTORY* directory = nullptr;
    void* stream = nullptr;
    ULONG stream_size = 0;
    ok = view && MiniDumpReadDumpStream(view, ModuleListStream, &directory, &stream, &stream_size) &&
         stream_size >= sizeof(ULONG32) && static_cast<MINIDUMP_MODULE_LIST*>(stream)->NumberOfModules > 0;
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    CloseHandle(f);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return ok;
}

// --- Static TLS (thread_local) is set up for every new thread from data the loader read at load time.
thread_local int t_static_value = 1234;                             // from the image's TLS template
thread_local std::string t_dynamic_value = std::to_string(5678);    // from a TLS initializer at first use

bool tls_works_in_new_threads() {
    bool ok = false;
    const DWORD slot = TlsAlloc();
    std::thread worker([&] {
        const bool fresh = t_static_value == 1234 && t_dynamic_value == "5678";
        t_static_value = 1;
        t_dynamic_value = "changed";
        TlsSetValue(slot, reinterpret_cast<void*>(uintptr_t(0x1234)));
        bool caught = false;
        try {
            throw 7;   // a C++ exception on a thread created after the overwrite
        } catch (int) {
            caught = true;
        }
        ok = fresh && caught && TlsGetValue(slot) == reinterpret_cast<void*>(uintptr_t(0x1234));
    });
    worker.join();
    TlsFree(slot);
    // The other thread's writes stayed on that thread.
    return ok && t_static_value == 1234 && t_dynamic_value == "5678";
}

// --- Module queries that the host uses (exe_dir() for default paths).
bool module_queries_work() {
    wchar_t name[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, name, MAX_PATH);
    const std::filesystem::path exe(name);
    return GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(uintptr_t(0x10000)) && n > 0 &&
           exe.filename() == L"jsrf_header_spike.exe" && std::filesystem::is_directory(host::exe_dir());
}

}  // namespace

int main() {
    // Turn our own header page into the hybrid with a synthetic XBE header, exactly as boot() does in jsrf.exe. Only
    // the first 0x988 bytes are used, JSRF's size_of_headers (spec §4).
    const std::vector<uint8_t> xbe = XbeBuilder{}.build();
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    std::vector<uint8_t> saved;
    std::string err;
    if (!host::loader::install_xbe_header(base, std::span<const uint8_t>(xbe.data(), 0x988), saved, err)) {
        std::printf("FAIL: install_xbe_header: %s\n", err.c_str());
        return 100;
    }
    // The page holds the XBE header after the DOS fields ("MZ" at 0 and e_lfanew at 0x3C are Windows', see
    // install_xbe_header), and still looks like a PE header to DbgHelp.
    report("the header page holds the XBE header after the DOS fields",
           std::memcmp(base + 0x40, xbe.data() + 0x40, 0x988 - 0x40) == 0 && std::memcmp(base + 2, "EH", 2) == 0);
    const IMAGE_NT_HEADERS* nt_headers = ImageNtHeader(base);
    // The NT headers copy follows the 0x988-byte header (already 8-byte aligned).
    report("ImageNtHeader finds the copied NT headers at base + 0x988",
           nt_headers == reinterpret_cast<const IMAGE_NT_HEADERS*>(base + 0x988) &&
               nt_headers->Signature == IMAGE_NT_SIGNATURE);
    report("SEH through a hand-registered fs:[0] frame", raw_seh_dispatches());
    report("C++ exceptions", cxx_exceptions_work());
    report("MiniDumpWriteDump writes a dump DbgHelp can read back", minidump_is_readable());
    report("thread_local, TlsAlloc and C++ exceptions in a new thread", tls_works_in_new_threads());
    report("GetModuleHandle, GetModuleFileName and exe_dir", module_queries_work());
    return g_failures;
}
