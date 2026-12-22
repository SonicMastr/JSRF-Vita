// How the kernel calls a game routine (xkrnl::set_guest_caller, spec M14-D6): the "guest address" is a native
// function pointer. Every routine the kernel calls takes dword arguments that are integers or pointers, never a float
// (start and system routines, APCs, DPCs, I/O completions, the vblank callback and SetLastError), and on ARM __stdcall
// is empty, so a plain call of the right arity is the whole job. A routine that returns nothing leaves junk in the
// result, which the kernel ignores for it.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <xmem/guest.h>

#include "host.h"

namespace jet2::host {
namespace {

using U = uint32_t;

template <typename Function>
Function as(xmem::GuestAddr address) {
    return reinterpret_cast<Function>(static_cast<uintptr_t>(address));
}

U call_native(xmem::GuestAddr fn, const U* a, U count) {
    switch (count) {
        case 0: return as<U (*)()>(fn)();
        case 1: return as<U (*)(U)>(fn)(a[0]);
        case 2: return as<U (*)(U, U)>(fn)(a[0], a[1]);
        case 3: return as<U (*)(U, U, U)>(fn)(a[0], a[1], a[2]);
        case 4: return as<U (*)(U, U, U, U)>(fn)(a[0], a[1], a[2], a[3]);
        case 5: return as<U (*)(U, U, U, U, U)>(fn)(a[0], a[1], a[2], a[3], a[4]);
        case 6: return as<U (*)(U, U, U, U, U, U)>(fn)(a[0], a[1], a[2], a[3], a[4], a[5]);
        case 7: return as<U (*)(U, U, U, U, U, U, U)>(fn)(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
        case 8: return as<U (*)(U, U, U, U, U, U, U, U)>(fn)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
        default:
            std::fprintf(stderr, "jet2: the kernel called a routine with %u arguments\n", unsigned(count));
            std::abort();
    }
}

}  // namespace

void install_native_guest_caller() {
    xkrnl::set_guest_caller(&call_native);
}

}  // namespace jet2::host
