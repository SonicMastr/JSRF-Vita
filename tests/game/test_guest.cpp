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

namespace {

// A service with scratch blocks over a test buffer: block addresses count down from the top of the buffer, and the
// "callee" doubles the dwords it finds at the block the first argument names.
test_support::GuestMemory* g_scratch_memory = nullptr;
uint32_t g_scratch_top = 0;
std::vector<uint32_t> g_scratch_trace;   // the order of reserves (+bytes) and releases (-cookie index)

g::Returned scratch_call(const g::Call& call) {
    g_recorded.call = call;
    g_recorded.args.assign(call.args, call.args + call.count);
    ++g_recorded.calls;
    uint32_t* block = xmem::host<uint32_t>(call.args[1]);
    block[0] = block[0] * 2;
    block[1] = block[1] * 2;
    return g::Returned{7, 0, 0};
}

xmem::GuestAddr scratch_reserve(uint32_t bytes, uint32_t* cookie) {
    *cookie = g_scratch_top;
    g_scratch_top = (g_scratch_top - bytes) & ~15u;
    g_scratch_trace.push_back(bytes);
    return g_scratch_top;
}

void scratch_release(uint32_t cookie) {
    g_scratch_top = cookie;
    g_scratch_trace.push_back(0xFFFF0000u | cookie);
}

const g::Services kScratchServices{&scratch_call, &scratch_reserve, &scratch_release};

}  // namespace

TEST_CASE("guest calls: a scratch buffer is copied into guest memory, named by its argument and copied back") {
    test_support::GuestMemory memory(0x02000000, 0x02002000);
    g_scratch_memory = &memory;
    g_scratch_top = 0x02002000;
    g_scratch_trace.clear();
    g_recorded = Recorded{};
    g::set_services(&kScratchServices);

    uint32_t local[2] = {21, 400};
    const uint32_t result = g::call_stdcall(0x00100040, {0x1234, 0, 0x5678}, {g::Scratch{1, local, 8}});
    g::set_services(nullptr);

    CHECK(result == 7);
    CHECK(local[0] == 42);    // the callee wrote its doubled values into the block, which came back
    CHECK(local[1] == 800);
    REQUIRE(g_recorded.args.size() == 3);
    CHECK(g_recorded.args[0] == 0x1234);                      // the other arguments are untouched
    CHECK(g_recorded.args[1] == 0x02002000u - 16);            // the scratch argument is the block's guest address
    CHECK(g_recorded.args[2] == 0x5678);
    CHECK(g_recorded.call.scratch_count == 0);                // the service never sees the Scratch itself
    CHECK(g_scratch_top == 0x02002000);                        // released
    REQUIRE(g_scratch_trace.size() == 2);
    CHECK(g_scratch_trace[0] == 8);
    CHECK(g_scratch_trace[1] == (0xFFFF0000u | 0x02002000u));
}

TEST_CASE("guest calls: a service without scratch blocks stops a call that needs one") {
    game::kernel::Services kernel;
    kernel.fatal = [](const char* message) { throw std::runtime_error(message); };
    game::kernel::set_services(&kernel);
    g::set_services(&kRecording);
    uint32_t local = 0;
    const std::string message =
        test_support::stop_message([&] { g::call_cdecl(0x00100050, {0}, {g::Scratch{0, &local, 4}}); });
    g::set_services(nullptr);
    game::kernel::set_services(nullptr);
    CHECK(message.find("scratch") != std::string::npos);
}

// The fast path (guest.h call()): a service that resolves a shape is asked once; later calls of that target, convention
// and stack-dword count run what it resolved, until the generation it gave changes or another service is installed.
namespace {
uint32_t g_resolves = 0, g_runs = 0, g_slow_calls = 0, g_generation = 1;
g::Returned counted_run(const void* context, const g::Call& call) {
    ++g_runs;
    return g::Returned{uint32_t(reinterpret_cast<uintptr_t>(context)) + call.count, 0, 0};
}
bool counted_resolve(const g::Call&, g::Resolved& out) {
    ++g_resolves;
    out.run = &counted_run;
    out.context = reinterpret_cast<const void*>(uintptr_t(0x100));
    return true;
}
g::Returned counted_call(const g::Call&) {
    ++g_slow_calls;
    return g::Returned{7, 0, 0};
}
xmem::GuestAddr counted_reserve(uint32_t, uint32_t* cookie) {
    *cookie = 0;
    return 0x02000000;
}
void counted_release(uint32_t) {}
}  // namespace

TEST_CASE("guest calls: a resolved shape is asked once, then run directly until the generation changes") {
    test_support::GuestMemory memory(0x02000000, 0x02001000);
    g_resolves = g_runs = g_slow_calls = 0;
    g_generation = 1;
    g::Services s;
    s.call = &counted_call;
    s.scratch_reserve = &counted_reserve;
    s.scratch_release = &counted_release;
    s.resolve = &counted_resolve;
    s.generation = &g_generation;
    g::set_services(&s);
    CHECK(g::call_stdcall(0x00100000, {1, 2}) == 0x102);
    CHECK(g::call_stdcall(0x00100000, {3, 4}) == 0x102);
    CHECK(g_resolves == 1);
    CHECK(g_runs == 2);
    // Another shape of the same target (one dword), and another convention, are resolved on their own.
    CHECK(g::call_stdcall(0x00100000, {5}) == 0x101);
    CHECK(g::call_cdecl(0x00100000, {5}) == 0x101);
    CHECK(g_resolves == 3);
    // A new generation: asked again.
    g_generation = 2;
    g::call_cdecl(0x00100000, {5});
    CHECK(g_resolves == 4);
    // A call with scratch buffers always takes the slow path.
    uint32_t local = 0;
    g::call_stdcall(0x00100000, {0}, {g::Scratch{0, &local, 4}});
    CHECK(g_slow_calls == 1);
    // Installing a service forgets what the last one resolved.
    g::set_services(&s);
    g::call_cdecl(0x00100000, {5});
    CHECK(g_resolves == 5);
    g::set_services(nullptr);
}
