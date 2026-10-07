// Builds other than 32-bit Windows have no guest code to run, so stacks are never switched (spec M4b-D13).
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "stack_switch.h"

namespace xkrnl::detail {

bool stack_switch_supported() {
    return false;
}

uint32_t stack_switch_tls_offset() {
    return 0;
}

const void* guest_entry_common_address() {
    return nullptr;
}

bool write_guest_entry_stub(uint8_t*, const void*) {
    return false;
}

void run_on_thread_stacks(ThreadContext& t, uint32_t, void (*body)(ThreadContext&)) {
    body(t);
}

[[noreturn]] void leave_thread_stacks(ThreadContext&, void (*)(ThreadContext&)) {
    std::fprintf(stderr, "xkrnl: leave_thread_stacks without stack switching\n");
    std::abort();
}

void release_thread_stacks(ThreadContext&) {}

bool on_thread_stacks() {
    return false;
}

bool guest_stack_below_entry(uint32_t*, uint32_t*) {
    return false;
}

uint32_t call_guest(const void*, const uint32_t*, uint32_t) {
    std::fprintf(stderr, "xkrnl: call_guest without stack switching\n");
    std::abort();
}

uint32_t default_guest_caller(xmem::GuestAddr fn, const uint32_t*, uint32_t) {
    std::fprintf(stderr, "xkrnl: guest code at 0x%08X called, but no guest caller is installed (set_guest_caller)\n",
                 unsigned(fn));
    std::abort();
}

GuestRegs call_guest_regs(const void*, const uint32_t*, uint32_t, GuestRegs) {
    std::fprintf(stderr, "xkrnl: call_guest_regs without stack switching\n");
    std::abort();
}

}  // namespace xkrnl::detail
