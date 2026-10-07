// Builds other than 32-bit Windows run no x86 code, so stacks are never switched (spec M4b-D13). A native host's guest
// code is translated C++ that keeps its x86 stack in guest memory: it still gets the hybrid host's stack block, so the
// arena lays out the same (spec M14-D8), and its translated code starts on the block's guest stack.
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "stack_blocks.h"
#include "stack_switch.h"
#include "thread_context.h"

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

void run_on_thread_stacks(ThreadContext& t, uint32_t guest_stack_bytes, void (*body)(ThreadContext&)) {
    allocate_thread_stack_block(t, guest_stack_bytes);
    start_native_guest_stack(t);   // fs:[0] starts where the hybrid host's does (spec M14-D8)
    body(t);
}

[[noreturn]] void leave_thread_stacks(ThreadContext&, void (*)(ThreadContext&)) {
    std::fprintf(stderr, "xkrnl: leave_thread_stacks without stack switching\n");
    std::abort();
}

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
