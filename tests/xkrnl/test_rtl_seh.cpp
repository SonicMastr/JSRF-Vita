// RtlRaiseException is forwarded to ntdll (spec M2 §4.6): an exception raised through it is caught by an ordinary
// __try/__except. This file includes <windows.h>, so it uses no xkrnl header that would clash with it.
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

}  // namespace

TEST_CASE("RtlRaiseException raises a real SEH exception") {
    CHECK(raise_and_catch());
}
