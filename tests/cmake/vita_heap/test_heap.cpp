#include "budget.h"
#include "log.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <psp2/kernel/sysmem.h>
namespace {
bool diagnosed = false;
struct ProcessExit { int code; };
}
namespace host::log {
void write(Level, const char*, ...) {}
void write_crash(const char* format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    if (std::strstr(buffer, "Vita allocation failed:") && std::strstr(buffer, "heap")) diagnosed = true;
}
}
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo* info) {
    info->size_user = 32 << 20; info->size_cdram = 64 << 20; info->size_phycont = 16 << 20;
    return 0;
}
int sceKernelExitProcess(int code) { throw ProcessExit{code}; }
int main() {
    host::native_host::vita::install_allocation_failure_handler();
    // Exercise the real C++ allocation failure path rather than invoking the installed callback directly.
    volatile size_t bytes = SIZE_MAX;
    try {
        void* memory = ::operator new(bytes);
        ::operator delete(memory);
        return 1;
    } catch (const ProcessExit& exit) {
        if (exit.code != 1 || !diagnosed) return 2;
    } catch (const std::bad_alloc&) { return 3; }
    std::set_new_handler(nullptr);
    return 0;
}
