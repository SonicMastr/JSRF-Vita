#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>

#include <atomic>
#include <cstring>
#include <string>

#include "kernel_fixture.h"

using namespace xkrnl;

namespace {

uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}

// The install hook remembers each thread's KPCR, standing in for the host's TLS slot.
thread_local uint8_t* t_installed_kpcr = nullptr;
void remember_kpcr(void* kpcr) {
    t_installed_kpcr = static_cast<uint8_t*>(kpcr);
}

// The entry function checks the layout on its own thread; its context is gone once it returns.
std::atomic<bool> g_entry_ran{false};
std::atomic<bool> g_layout_ok{false};

void XCDECL entry() {
    g_entry_ran = true;
    const uint8_t* kpcr = t_installed_kpcr;
    if (!kpcr) return;
    const auto* kthread = xmem::host<const uint8_t>(rd(kpcr, kpcr_off::CurrentThread));
    const uint32_t tls_data = rd(kthread, kthread_off::TlsData);
    const auto* tls = xmem::host<const uint8_t>(tls_data);
    const uint8_t expected_template[4] = {1, 2, 3, 4};
    g_layout_ok = rd(kpcr, kpcr_off::StackBase) == tls_data + 0x14 &&   // align16(4 + 12) + 4
                  rd(tls, 0) == tls_data + 4 && std::memcmp(tls + 4, expected_template, 4) == 0;
}

}  // namespace

TEST_CASE("Kernel runs the XBE entry on an Xbox thread and reports when every guest thread has exited") {
    static const uint8_t raw[4] = {1, 2, 3, 4};
    test_support::GuestBlock block;   // a non-zero base: the layout check follows guest addresses
    Config config;
    config.tls = TlsTemplate{raw, 0x0C};
    config.arena = block.arena();
    Kernel kernel(config, HostHooks{&remember_kpcr, nullptr});
    kernel.make_current();
    std::string err;
    REQUIRE_MESSAGE(kernel.start_entry_thread(test_support::routine<&entry>(), 0x10000, err), err);
    CHECK(kernel.wait_for_exit() == ExitReason::AllThreadsExited);
    CHECK(g_entry_ran);
    CHECK(g_layout_ok);
    CHECK(std::string(describe(ExitReason::AllThreadsExited)) == "every guest thread exited");
}

TEST_CASE("Kernel::wait_for_exit_for times out without a request and reports one once made") {
    KernelFixture f;
    CHECK_FALSE(f.kernel->wait_for_exit_for(0).has_value());
    CHECK_FALSE(f.kernel->wait_for_exit_for(5'000'000).has_value());   // 5 ms
    xkrnl::HalInitiateShutdown();
    const auto reason = f.kernel->wait_for_exit_for(0);
    REQUIRE(reason.has_value());
    CHECK(*reason == xkrnl::ExitReason::Shutdown);
}
