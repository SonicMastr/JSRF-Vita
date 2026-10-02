// RtlRaiseException and RtlUnwind are forwarded to ntdll (spec M2 §4.6): an exception raised through the first is
// caught by an ordinary __try/__except, and the second unwinds real SEH frames. This file includes <windows.h>, so it
// uses no xkrnl header that would clash with it.
#include <doctest/doctest.h>
#include <windows.h>

#include <xkrnl/functions.h>

namespace {

bool raise_and_catch() {
    EXCEPTION_RECORD record{};
    record.ExceptionCode = 0xE0000042;   // an application-defined code
    __try {
        xkrnl::RtlRaiseException(&record);
    } __except (GetExceptionCode() == 0xE0000042 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return true;
    }
    return false;
}

// What the termination handler of the inner frame saw. A guest's __global_unwind2 (0x0017C2F8) calls RtlUnwind to
// run the termination handlers of every frame below a catching frame, which is what this checks.
int g_termination_handler_runs = 0;
bool g_termination_was_abnormal = false;

// An inner SEH frame with a termination handler, which asks RtlUnwind to unwind down to `target_frame`.
__declspec(noinline) void unwind_inner_frame_to(void* target_frame) {
    __try {
        xkrnl::RtlUnwind(target_frame, nullptr, nullptr, nullptr);
    } __finally {
        ++g_termination_handler_runs;
        g_termination_was_abnormal = g_termination_was_abnormal || AbnormalTermination();
    }
}

// The outer frame is this function's own SEH registration, the head of the fs:[0] chain while its __try runs.
__declspec(noinline) bool unwind_to_outer_frame() {
    __try {
        void* outer_frame = reinterpret_cast<void*>(__readfsdword(0));
        unwind_inner_frame_to(outer_frame);
        // The unwind removed the inner frame from the chain, so the outer frame is the head again.
        return reinterpret_cast<void*>(__readfsdword(0)) == outer_frame;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

TEST_CASE("RtlRaiseException raises a real SEH exception") {
    CHECK(raise_and_catch());
}

TEST_CASE("RtlUnwind runs the termination handlers of the frames it unwinds and unlinks them") {
    g_termination_handler_runs = 0;
    g_termination_was_abnormal = false;
    CHECK(unwind_to_outer_frame());
    CHECK(g_termination_handler_runs >= 1);
    CHECK(g_termination_was_abnormal);
}
