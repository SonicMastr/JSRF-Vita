#include <doctest/doctest.h>
#include <xkrnl/xbox_types.h>

#include "guest_block.h"
#include "ke_dispatcher.h"

using namespace xkrnl;

TEST_CASE("Xbox structures have their XDK sizes on every host") {
    // The static_asserts in xbox_types.h are the real check (spec M14-D2: they hold on every host); these document the
    // sizes in test output.
    CHECK(sizeof(OBJECT_ATTRIBUTES) == 12);
    CHECK(sizeof(IO_STATUS_BLOCK) == 8);
    CHECK(sizeof(DISPATCHER_HEADER) == 16);
    CHECK(sizeof(KDPC) == 28);
    CHECK(sizeof(KTIMER) == 40);
    CHECK(sizeof(RTL_CRITICAL_SECTION) == 28);
    CHECK(sizeof(OBJECT_TYPE) == 0x1C);
    CHECK(sizeof(OBJECT_HEADER) == 0x10);
}

TEST_CASE("init_dispatcher_header makes an empty, self-linked wait list") {
    test_support::GuestBlock block;   // the links are guest addresses
    KEVENT& e = block.object<KEVENT>();
    detail::init_dispatcher_header(e.Header, EventSynchronizationObject, sizeof(KEVENT) / 4, 1);
    CHECK(e.Header.Type == EventSynchronizationObject);
    CHECK(e.Header.Size == 4);
    CHECK(e.Header.SignalState == 1);
    CHECK(e.Header.WaitListHead.Flink.get() == &e.Header.WaitListHead);
    CHECK(e.Header.WaitListHead.Blink.get() == &e.Header.WaitListHead);
    CHECK(detail::is_waitable(e.Header));
    DISPATCHER_HEADER mutant{};
    mutant.Type = 2;   // MutantObject: nothing in JSRF's imports creates one (spec M2 §4.1)
    CHECK_FALSE(detail::is_waitable(mutant));
}
