// The kernel services table (spec M11-D2) and game::unreachable (M11-D4): the calls reach the installed services with
// their arguments, a missing service stops the program by naming itself, and an unreachable path stops it with its
// evidence.
#include <doctest/doctest.h>

#include <cstdint>
#include <stdexcept>
#include <string>

#include "game/kernel.h"
#include "kernel_fake.h"

namespace k = game::kernel;

namespace {

struct Recorded {
    std::string last;
    xmem::GuestAddr section = 0;
    uint32_t error = 0;
};
Recorded g_recorded;

k::NtStatus allocate(xmem::GuestAddr* base, uint32_t zero_bits, uint32_t* size, uint32_t type, uint32_t protect) {
    g_recorded.last = "allocate " + std::to_string(zero_bits) + " " + std::to_string(type) + " " + std::to_string(protect);
    *base = 0x00400000;
    *size = (*size + 0xFFF) & ~0xFFFu;
    return k::kStatusSuccess;
}

void enter(xmem::GuestAddr section) {
    g_recorded.last = "enter";
    g_recorded.section = section;
}

void set_error(uint32_t error) {
    g_recorded.error = error;
}

void throw_fatal(const char* message) {
    throw std::runtime_error(message);
}

// The services a test installs, restored to none afterwards.
struct Installed {
    explicit Installed(const k::Services& s) : services(s) { k::set_services(&services); }
    ~Installed() { k::set_services(nullptr); }
    k::Services services;
};

// The message the fatal service was called with, from running `f`.
template <typename F>
std::string fatal_message(F f) {
    try {
        f();
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    return "(no fatal)";
}

}  // namespace

TEST_CASE("kernel: the calls reach the installed services with their arguments") {
    k::Services s;
    s.allocate_virtual_memory = allocate;
    s.enter_critical_section = enter;
    s.set_last_error = set_error;
    s.fatal = throw_fatal;
    Installed installed(s);
    CHECK(k::services() == &installed.services);

    xmem::GuestAddr base = 0;
    uint32_t size = 0x1234;
    CHECK(k::allocate_virtual_memory(&base, 0, &size, 0x2000, 4) == k::kStatusSuccess);
    CHECK(g_recorded.last == "allocate 0 8192 4");
    CHECK(base == 0x00400000u);
    CHECK(size == 0x2000u);   // the size the service wrote back

    k::enter_critical_section(0x0027E610);
    CHECK(g_recorded.last == "enter");
    CHECK(g_recorded.section == 0x0027E610u);
    k::set_last_error(87);
    CHECK(g_recorded.error == 87u);
}

TEST_CASE("kernel: a missing service stops the program and names itself") {
    k::Services s;
    s.fatal = throw_fatal;
    Installed installed(s);
    const std::string message = fatal_message([] { k::leave_critical_section(0x0027E610); });
    CHECK(message.find("leave_critical_section") != std::string::npos);
    CHECK(message.find("M11-D2") != std::string::npos);
}

TEST_CASE("unreachable: stops the program with the path and its evidence") {
    k::Services s;
    s.fatal = throw_fatal;
    Installed installed(s);
    const std::string message = fatal_message([] { game::unreachable("RtlAllocateHeap: HEAP_GENERATE_EXCEPTIONS"); });
    CHECK(message.find("RtlAllocateHeap: HEAP_GENERATE_EXCEPTIONS") != std::string::npos);
    CHECK(message.find("M11-D4") != std::string::npos);
}

// The fake kernel the heap tests run on (tests/game/kernel_fake.h) follows xkrnl's rules (libs/xkrnl/src/mm.cpp,
// rtl_critical_section.cpp), which the tests' hand-worked layouts depend on.
TEST_CASE("kernel fake: reservations at 64 KB, page commits, decommits that read as zero, whole releases") {
    test_support::GuestMemory memory(0x00400000, 0x00800000);
    test_support::FakeKernel fake(memory, 0x00400000, 0x00800000);
    using F = test_support::FakeKernel;

    xmem::GuestAddr base = 0;
    uint32_t size = 0x100000;
    REQUIRE(k::allocate_virtual_memory(&base, 0, &size, F::kMemReserve, 4) == k::kStatusSuccess);
    CHECK(base == 0x00400000u);
    CHECK(size == 0x100000u);
    CHECK_FALSE(fake.committed(base));

    xmem::GuestAddr commit = base + 0x10;   // MEM_COMMIT alone: the whole pages it touches
    uint32_t commit_size = 0x1000;
    REQUIRE(k::allocate_virtual_memory(&commit, 0, &commit_size, F::kMemCommit, 4) == k::kStatusSuccess);
    CHECK(commit == base);
    CHECK(commit_size == 0x2000u);
    CHECK(fake.committed(base + 0x1FFF));
    CHECK_FALSE(fake.committed(base + 0x2000));
    memory.at<uint32_t>(base + 0x1000) = 0xDEADBEEF;

    // Base 0 with MEM_COMMIT | MEM_NOZERO: reserve and commit in one go, at the next 64 KB boundary.
    xmem::GuestAddr large = 0;
    uint32_t large_size = 0x10010;
    REQUIRE(k::allocate_virtual_memory(&large, 0, &large_size, F::kMemCommit | F::kMemNoZero, 4) == k::kStatusSuccess);
    CHECK(large == 0x00500000u);
    CHECK(large_size == 0x11000u);
    CHECK(fake.committed(large + 0x10FFF));

    // A MEM_RELEASE with a size decommits (xkrnl cannot hand back part of a reservation); the page reads zero.
    xmem::GuestAddr tail = base + 0x1000;
    uint32_t tail_size = 0x800;
    REQUIRE(k::free_virtual_memory(&tail, &tail_size, F::kMemRelease) == k::kStatusSuccess);
    CHECK(tail == base + 0x1000);
    CHECK(tail_size == 0x1000u);
    CHECK_FALSE(fake.committed(base + 0x1000));
    CHECK(memory.at<uint32_t>(base + 0x1000) == 0u);

    // A whole release must start at the reservation's base.
    xmem::GuestAddr inside = base + 0x1000;
    uint32_t zero_size = 0;
    CHECK(k::free_virtual_memory(&inside, &zero_size, F::kMemRelease) == F::kFreeVmNotAtBase);
    REQUIRE(k::free_virtual_memory(&base, &zero_size, F::kMemRelease) == k::kStatusSuccess);
    CHECK(zero_size == 0x100000u);
    CHECK(fake.reservations().size() == 1);
    CHECK(fake.calls.front() == "allocate 0x00000000 0x00100000 0x00002000 0x00000004");

    fake.fail_next_allocate = F::kNoMemory;
    xmem::GuestAddr failed = 0;
    uint32_t failed_size = 0x1000;
    CHECK(k::allocate_virtual_memory(&failed, 0, &failed_size, F::kMemCommit, 4) == F::kNoMemory);
    CHECK(k::set_last_nt_error(F::kNoMemory) == 8u);   // ERROR_NOT_ENOUGH_MEMORY
    CHECK(fake.last_error == 8u);
}

TEST_CASE("kernel fake: critical sections as xkrnl lays them out, with nested enters") {
    test_support::GuestMemory memory(0x00400000, 0x00401000);
    test_support::FakeKernel fake(memory, 0x00400000, 0x00401000);
    const xmem::GuestAddr cs = 0x00400610;
    k::initialize_critical_section(cs);
    CHECK(memory.at<uint8_t>(cs) == 1);            // a synchronization event
    CHECK(memory.at<uint8_t>(cs + 2) == 4);        // of 4 dwords
    CHECK(memory.at<uint32_t>(cs + 8) == cs + 8);  // an empty wait list
    CHECK(memory.at<int32_t>(cs + 0x10) == -1);
    k::enter_critical_section(cs);
    k::enter_critical_section(cs);
    CHECK(memory.at<int32_t>(cs + 0x10) == 1);
    CHECK(memory.at<int32_t>(cs + 0x14) == 2);
    CHECK(memory.at<uint32_t>(cs + 0x18) == test_support::FakeKernel::kThread);
    k::leave_critical_section(cs);
    k::leave_critical_section(cs);
    CHECK(memory.at<int32_t>(cs + 0x10) == -1);
    CHECK(memory.at<int32_t>(cs + 0x14) == 0);
    CHECK(memory.at<uint32_t>(cs + 0x18) == 0u);
}
