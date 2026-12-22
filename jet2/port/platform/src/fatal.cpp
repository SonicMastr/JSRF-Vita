// Why the process ended, written to the log before it does: ExitProcess, abort, an exception nobody caught, operator
// new running out. The exit code of an error is 3, as Windows' abort().
#include <jet2_platform.h>
#include <windows.h>
#ifdef __vita__
#include <psp2/kernel/clib.h>
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include <exception>
#include <new>

#include "log.h"
#include "os.h"
#include "paths.h"

namespace jet2 {
namespace {

// Also to the debug console, which reaches the PC even when no file can be written.
void console(const char* what) {
#ifdef __vita__
    sceClibPrintf("jet2: %s\n", what);
#else
    (void)what;
#endif
}

[[noreturn]] void end(int code) {
    // The reason must not be lost when the program never opened the layer's log.
    if (!log_is_open()) log_open((roots().base + "/platform.log").c_str());
    log_flush();
    log_close();
    os::process_exit(code);
}

void on_abort(int) { fatal("abort() was called"); }

void on_terminate() {
    signal(SIGABRT, SIG_DFL);
#ifdef __cpp_exceptions
    if (const std::exception_ptr error = std::current_exception()) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& exception) {
            fatal("uncaught exception: %s", exception.what());
        } catch (...) {
            fatal("uncaught exception of an unknown type");
        }
    }
#endif
    fatal("std::terminate was called");
}

void on_new_failure() { fatal("out of memory (operator new)"); }

}  // namespace

void fatal(const char* format, ...) {
    char reason[900];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(reason, sizeof reason, format, arguments);
    va_end(arguments);
    console(reason);
    log_line("fatal: %s (thread %u)", reason, (unsigned)GetCurrentThreadId());
    end(3);
}

void install_fatal_handlers() {
    std::set_terminate(on_terminate);
    std::set_new_handler(on_new_failure);
    signal(SIGABRT, on_abort);
}

}  // namespace jet2

extern "C" {

void ExitProcess(UINT code) {
    char what[32];
    snprintf(what, sizeof what, "ExitProcess(%u)", (unsigned)code);
    jet2::console(what);
    jet2::log_line("ExitProcess(%u) (thread %u)", (unsigned)code, (unsigned)GetCurrentThreadId());
    jet2::end((int)code);
}

// Only of this process: there are no others.
BOOL TerminateProcess(HANDLE process, UINT code) {
    if (process != GetCurrentProcess()) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    jet2::log_line("TerminateProcess(%u) (thread %u)", (unsigned)code, (unsigned)GetCurrentThreadId());
    jet2::end((int)code);
}

}  // extern "C"
