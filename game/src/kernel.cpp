#include "game/kernel.h"

#include <cstdio>
#include <cstdlib>

#include "split/split.h"

namespace game::kernel {
namespace {

const Services* g_services = nullptr;

// Stops the program: through the fatal service when there is one, which does not return (the tests' one throws).
[[noreturn]] void stop(const char* message) {
    if (g_services && g_services->fatal) g_services->fatal(message);
    std::fprintf(stderr, "game: %s\n", message);
    std::abort();
}

// The installed service `member`, or a stop naming it. The split worker never reaches the kernel (spec M25-D3: it has
// no Xbox identity, and a kernel call's order with the game thread's would not be the serial run's): a stop there too.
template <typename Member>
Member require(Member Services::*member, const char* name) {
    if (split::on_worker()) {
        char message[128];
        std::snprintf(message, sizeof message, "the kernel service %s", name);
        split::unsupported(message);
    }
    if (!g_services || !(g_services->*member)) {
        char message[128];   // fatal copies or logs it before it unwinds (the tests' fatal throws)
        std::snprintf(message, sizeof message, "kernel service %s is not installed (spec M11-D2)", name);
        stop(message);
    }
    return g_services->*member;
}

}  // namespace

void set_services(const Services* services) {
    g_services = services;
}

const Services* services() {
    return g_services;
}

NtStatus allocate_virtual_memory(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size, uint32_t allocation_type,
                                 uint32_t protect) {
    return require(&Services::allocate_virtual_memory, "allocate_virtual_memory")(base, zero_bits, size,
                                                                                  allocation_type, protect);
}

NtStatus free_virtual_memory(xmem::GuestAddr* base, uint32_t* size, uint32_t free_type) {
    return require(&Services::free_virtual_memory, "free_virtual_memory")(base, size, free_type);
}

void initialize_critical_section(xmem::GuestAddr section) {
    require(&Services::initialize_critical_section, "initialize_critical_section")(section);
}

void enter_critical_section(xmem::GuestAddr section) {
    require(&Services::enter_critical_section, "enter_critical_section")(section);
}

void leave_critical_section(xmem::GuestAddr section) {
    require(&Services::leave_critical_section, "leave_critical_section")(section);
}

void set_last_error(uint32_t error) {
    require(&Services::set_last_error, "set_last_error")(error);
}

uint32_t set_last_nt_error(NtStatus status) {
    return require(&Services::set_last_nt_error, "set_last_nt_error")(status);
}

}  // namespace game::kernel

namespace game {

void unreachable(const char* what) {
    char message[512];
    std::snprintf(message, sizeof message, "unreachable path reached: %s (spec M11-D4)", what);
    kernel::stop(message);
}

}  // namespace game
