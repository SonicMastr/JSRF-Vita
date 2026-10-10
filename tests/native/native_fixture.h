#pragma once
// A kernel whose guest threads get stack blocks in every mode, as a native host's do, with the native hooks on (spec
// M14-D6, D8). The test's own thread is one the kernel adopts, so it gets a block on its first guest call. Its
// destructor takes the overrides, the externals and the hooks away again, so a failing check leaves nothing installed
// for the next test.
#include <guest_calls.h>
#include <overrides.h>

#include "../xkrnl/kernel_fixture.h"

struct NativeFixture : KernelFixture {
    NativeFixture() : KernelFixture({}, false, 0, test_support::GuestLayout::Block, /*guest_stack_blocks=*/true) {
        native::install(native::Options{});
    }
    ~NativeFixture() {
        native::clear_overrides();
        native::clear_externals();
        native::uninstall();
    }
};
