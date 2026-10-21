// The guest-call service (spec M20-D2): decompiled code's calls to guest functions it cannot name at compile time (a
// virtual call, a callback, a function not yet decompiled) reach the installed service with the target, the
// convention, ECX, EDX and the stack dwords in order, and give back what the service returns; virtual_target reads
// the vtable from guest memory as the original's MOV reg,[ECX]; CALL [reg+slot] does; a missing service stops the
// program by naming itself.
#include <doctest/doctest.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "game/guest.h"
#include "guest_memory.h"
#include "kernel_fake.h"

namespace g = game::guest;

namespace {

struct Recorded {
    g::Call call;
    std::vector<uint32_t> args;
    int calls = 0;
};
Recorded g_recorded;

g::Returned record(const g::Call& call) {
    g_recorded.call = call;
    g_recorded.args.assign(call.args, call.args + call.count);
    ++g_recorded.calls;
    g::Returned r;
    r.eax = 0x11223344;
    r.edx = 0x55667788;
    r.st0 = 2.5;
    return r;
}

const g::Services kRecording{&record};

// Installs the recording service for one test and clears it afterwards.
struct ServiceScope {
    ServiceScope() {
        g_recorded = Recorded{};
        g::set_services(&kRecording);
    }
    ~ServiceScope() { g::set_services(nullptr); }
};

}  // namespace

TEST_CASE("guest calls: a thiscall passes this in ECX and the stack dwords in order") {
    ServiceScope scope;
    const uint32_t result = g::thiscall(0x0005C840, 0x02001000, {7, 8, 9});
    CHECK(result == 0x11223344);
    REQUIRE(g_recorded.calls == 1);
    CHECK(g_recorded.call.target == 0x0005C840);
    CHECK(g_recorded.call.convention == g::Convention::Thiscall);
    CHECK(g_recorded.call.ecx == 0x02001000);
    CHECK(g_recorded.call.result == g::ResultKind::Eax);
    CHECK(g_recorded.args == std::vector<uint32_t>{7, 8, 9});
}

TEST_CASE("guest calls: stdcall, cdecl and fastcall name their conventions and registers") {
    ServiceScope scope;
    g::call_stdcall(0x00100000, {1, 2});
    CHECK(g_recorded.call.convention == g::Convention::Stdcall);
    CHECK(g_recorded.args == std::vector<uint32_t>{1, 2});
    g::call_cdecl(0x00100010, {3});
    CHECK(g_recorded.call.convention == g::Convention::Cdecl);
    CHECK(g_recorded.args == std::vector<uint32_t>{3});
    g::call_fastcall(0x00100020, 0xAAAA, 0xBBBB, {4});
    CHECK(g_recorded.call.convention == g::Convention::Fastcall);
    CHECK(g_recorded.call.ecx == 0xAAAA);
    CHECK(g_recorded.call.edx == 0xBBBB);
    CHECK(g_recorded.args == std::vector<uint32_t>{4});
    CHECK(g_recorded.calls == 3);
}

TEST_CASE("guest calls: a float result comes back from ST0, a 64-bit one from EDX:EAX") {
    ServiceScope scope;
    g::Call call;
    call.target = 0x00100030;
    call.convention = g::Convention::Thiscall;
    call.result = g::ResultKind::Float;
    call.ecx = 0x02000000;
    const g::Returned r = g::call(call);
    CHECK(g_recorded.call.result == g::ResultKind::Float);
    CHECK(r.st0 == 2.5);
    CHECK(r.eax == 0x11223344);
    CHECK(r.edx == 0x55667788);
}

TEST_CASE("guest calls: virtual_target reads the vtable at [self], then the slot") {
    test_support::GuestMemory memory(0x02000000, 0x02001000);
    memory.at<uint32_t>(0x02000100) = 0x02000800;   // the object's vtable pointer
    memory.at<uint32_t>(0x02000800 + 0x14) = 0x000AD040;
    CHECK(g::virtual_target(0x02000100, 0x14) == 0x000AD040);
}

TEST_CASE("guest calls: a call with no service installed stops the program, naming the service") {
    // The kernel table's fatal service is how the core stops (spec M11-D4); this one throws.
    game::kernel::Services kernel;
    kernel.fatal = [](const char* message) { throw std::runtime_error(message); };
    game::kernel::set_services(&kernel);
    g::set_services(nullptr);
    const std::string message = test_support::stop_message([] { g::thiscall(0x0005C840, 0x02001000); });
    game::kernel::set_services(nullptr);
    CHECK(message.find("guest call service") != std::string::npos);
    CHECK(message.find("M20-D2") != std::string::npos);
}
