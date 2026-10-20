// Spec M19 stage 1, the serial draw thread (host_native/runtime/draw_thread.h): a job runs on the worker as the calling
// guest thread, and leaves the caller's Cpu and guest stack exactly as the function left them, as an inline call
// would. The jobs here are hand-written Cpu functions standing in for translations; the guest callback runs the
// recompiler's fixture translation (tests/recomp/fixtures.py).
#include <doctest/doctest.h>
#include <draw_thread.h>
#include <game/recomp/runtime.h>
#include <recomp_generated.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "native_fixture.h"

namespace {

constexpr uint32_t kHostStack = 1u << 20;   // the native desktop's guest host stack (host_native/boot.cpp)
constexpr uint32_t kAddArgs = 0x00011000;   // fixture: cdecl int(int a, int b)

struct DrawFixture : NativeFixture {
    DrawFixture(const native::DrawJobHooks& hooks = {}) {
        game::recomp::fixtures::register_translation();
        native::thread_cpu();   // the test's thread becomes the kernel's (adopted) before it hands a job over
        std::string error;
        REQUIRE(native::start_draw_worker(kHostStack, hooks, error));
    }
    ~DrawFixture() { native::stop_draw_worker(); }
};

// What the last job saw.
uint64_t g_job_thread = 0;
uint32_t g_job_kpcr = 0;
game::recomp::Cpu g_job_entry;
std::vector<int> g_order;

// Like a translation of `void f()` reached by CALL: reads its registers, writes a dword below its return address and
// changes every kind of state the Cpu carries, then returns as RET 4 would (pops the return address and one argument).
void sample_job(game::recomp::Cpu& c) {
    g_job_thread = xplat_thread_current_id();
    g_job_kpcr = xkrnl::current_kpcr();
    g_job_entry = c;
    game::recomp::store32(c.esp - 4, 0xC0FFEE01);
    c.eax = 0x11111111;
    c.ecx = 0x22222222;
    c.edx = 0x33333333;
    c.ebx ^= 0x44444444;
    c.esi += 5;
    c.edi = c.esp;
    c.ebp = 0x55555555;
    c.st0 = 2.5;
    c.returns_float = 1;
    c.x87_status = 0x0041;
    c.mxcsr = 0x1FA0;
    c.xmm[3].lane[2] = 0xABCDEF01;
    c.eflags = 0x0846;
    c.esp += 8;   // RET 4
}

void first_job(game::recomp::Cpu&) { g_order.push_back(1); }
void second_job(game::recomp::Cpu&) { g_order.push_back(2); }

// A job that calls back into guest code, as D3D's vblank callback or an APC would: on the worker's own Cpu.
uint32_t g_callback_result = 0;
bool g_callback_esp_back = false;
void callback_job(game::recomp::Cpu& c) {
    const uint32_t esp = c.esp;
    const uint32_t args[2] = {40, 2};
    g_callback_result = native::call_guest(kAddArgs, args, 2);
    g_callback_esp_back = native::thread_cpu().esp == esp && &native::thread_cpu() == &c;
}

int g_begins = 0, g_ends = 0;
uint64_t g_begin_thread = 0;
void count_begin() {
    ++g_begins;
    g_begin_thread = xplat_thread_current_id();
}
void count_end() { ++g_ends; }

}  // namespace

TEST_CASE("M19-D2: a job runs on the worker as the calling guest thread and leaves the Cpu as the function left it") {
    DrawFixture f;
    game::recomp::Cpu& c = native::thread_cpu();
    c.esp -= 0x40;   // room above for the "arguments"
    const uint32_t esp = c.esp;
    c.eax = 1;
    c.ecx = 0x00264C00;   // a this pointer
    c.ebx = 0x10203040;
    c.esi = 7;
    c.x87_control = 0x027F;
    const game::recomp::Cpu before = c;
    const uint64_t jobs = native::draw_jobs();

    native::run_on_draw_worker(c, &sample_job);

    CHECK(g_job_thread != xplat_thread_current_id());   // the worker ran it
    CHECK(g_job_kpcr == xkrnl::current_kpcr());          // as this Xbox thread
    CHECK(std::memcmp(&g_job_entry, &before, sizeof before) == 0);   // with this thread's whole Cpu
    CHECK(c.esp == esp + 8);
    CHECK(game::recomp::load32(esp - 4) == 0xC0FFEE01);   // on this thread's guest stack
    CHECK(c.eax == 0x11111111);
    CHECK(c.ecx == 0x22222222);
    CHECK(c.edx == 0x33333333);
    CHECK(c.ebx == (0x10203040u ^ 0x44444444u));
    CHECK(c.esi == 12);
    CHECK(c.edi == esp);
    CHECK(c.ebp == 0x55555555);
    CHECK(c.st0 == 2.5);
    CHECK(c.returns_float == 1);
    CHECK(c.x87_status == 0x0041);
    CHECK(c.x87_control == 0x027F);
    CHECK(c.mxcsr == 0x1FA0);
    CHECK(c.xmm[3].lane[2] == 0xABCDEF01);
    CHECK(c.eflags == 0x0846);
    CHECK(c.fs_base == before.fs_base);
    CHECK(native::draw_jobs() == jobs + 1);
    CHECK(xkrnl::current_thread_identity() != nullptr);   // the caller is still its Xbox thread
}

TEST_CASE("M19-D2: jobs run one at a time, in the order they are handed over, with the hooks around each") {
    DrawFixture f({&count_begin, &count_end});
    game::recomp::Cpu& c = native::thread_cpu();
    g_order.clear();
    g_begins = g_ends = 0;
    native::run_on_draw_worker(c, &first_job);
    native::run_on_draw_worker(c, &second_job);
    CHECK(g_order == std::vector<int>{1, 2});
    CHECK(g_begins == 2);
    CHECK(g_ends == 2);
    CHECK(g_begin_thread != xplat_thread_current_id());   // the hooks run on the worker
}

TEST_CASE("M19-D2: a guest callback inside a job runs on the worker's Cpu, the job's own") {
    DrawFixture f;
    game::recomp::Cpu& c = native::thread_cpu();
    native::run_on_draw_worker(c, &callback_job);
    CHECK(g_callback_result == 42);
    CHECK(g_callback_esp_back);
}

TEST_CASE("M19-D2: the draw thread installs only over the turn's tail, a translation in its own slot popping nothing") {
    DrawFixture f;
    bool installed = true;
    std::string error;
    CHECK(native::install_draw_thread(native::DrawThreadMode::Off, installed, error));
    CHECK_FALSE(installed);
    // The fixture translation has no 0x00013B24 (the split entry of spec M19-D2's amendment).
    CHECK_FALSE(native::install_draw_thread(native::DrawThreadMode::Serial, installed, error));
    CHECK_FALSE(installed);
    CHECK(error == "native draw thread requires the translation of 0x00013B24 in its own slot, popping no arguments");
}

TEST_CASE("M19-D2: the draw thread refuses to install without its worker") {
    NativeFixture f;
    game::recomp::fixtures::register_translation();
    bool installed = true;
    std::string error;
    CHECK_FALSE(native::install_draw_thread(native::DrawThreadMode::Serial, installed, error));
    CHECK(error == "native draw thread: the worker is not started");
}
