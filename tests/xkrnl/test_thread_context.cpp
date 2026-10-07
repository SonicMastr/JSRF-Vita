#include <doctest/doctest.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>

#include <algorithm>
#include <cstring>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "thread_context.h"

using namespace xkrnl;
using namespace xkrnl::detail;

namespace {
uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}
// The host byte a guest address the kernel wrote names. The tests run at a non-zero base (above 4 GB on x64), so a
// field that held a host pointer instead of a guest address would not lead back to the object.
const uint8_t* at(uint32_t guest_address) {
    return xmem::host<const uint8_t>(guest_address);
}
}  // namespace

TEST_CASE("xapi_tls_size follows the XBE entry's formula (0x00148023)") {
    TlsTemplate jsrf;
    jsrf.zero_fill = 0x0C;                     // JSRF: no initialized data, 12 bytes of zero fill (spec §4)
    CHECK(xapi_tls_size(jsrf) == 0x14);        // so _tls_index = 0x14 / -4 = -5
    const uint8_t raw[17] = {};
    CHECK(xapi_tls_size(TlsTemplate{raw, 0}) == 36);   // align16(17) = 32, plus the 4-byte pointer slot
}

TEST_CASE("init_kpcr and init_tls_like_xapi lay out an Xbox thread with guest addresses") {
    KernelFixture f;
    KernelState& k = state();
    const uint8_t raw[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    const TlsTemplate tls{raw, 0x0C};
    ThreadContext* t = k.threads.create(xapi_tls_size(tls));   // 0x14 bytes
    REQUIRE(t != nullptr);
    init_tls_like_xapi(*t, tls);

    CHECK(at(rd(t->kpcr, kpcr_off::StackBase)) == t->tls_data + 0x14);
    CHECK(at(rd(t->kpcr, kpcr_off::Self)) == t->kpcr);
    CHECK(at(rd(t->kpcr, kpcr_off::SelfPcr)) == t->kpcr);
    CHECK(at(rd(t->kpcr, kpcr_off::Prcb)) == t->kpcr + kpcr_off::PrcbData);
    CHECK(t->kpcr[kpcr_off::Irql] == 0);
    CHECK(at(rd(t->kpcr, kpcr_off::CurrentThread)) == t->kthread);
    CHECK(at(rd(t->kthread, kthread_off::TlsData)) == t->tls_data);
    CHECK(rd(t->kthread, kthread_off::UniqueThread) == t->unique_id);
    CHECK(t->unique_id != 0);
    CHECK(t->unique_id % 4 == 0);

    // [StackBase + _tls_index*4] (index -5) is the first dword, which points at the template copy right after it.
    CHECK(at(rd(t->tls_data, 0)) == t->tls_data + 4);
    CHECK(std::memcmp(t->tls_data + 4, raw, 4) == 0);
    CHECK(std::all_of(t->tls_data + 8, t->tls_data + 0x14, [](uint8_t b) { return b == 0; }));
    CHECK((reinterpret_cast<uintptr_t>(t->tls_data) + 4) % 16 == 0);
    CHECK(rd(t->kpcr, kpcr_off::Self) < 0x80000000u);   // a guest address below 2 GB, like every one the kernel gives
    CHECK(rd(t->kpcr, kpcr_off::Self) % 16 == 0);

    ThreadContext* u = k.threads.create(0x14);
    REQUIRE(u != nullptr);
    CHECK(u->unique_id != t->unique_id);
    k.threads.destroy(u);
    k.threads.destroy(t);
}

TEST_CASE("thread contexts reject TLS sizes that would wrap the allocation size") {
    KernelFixture f;
    KernelState& k = state();
    const size_t pool_before = k.pool.bytes_in_use();   // the object manager's type objects are already there
    CHECK(k.threads.create(0xFFFFFFF8u) == nullptr);
    CHECK(k.threads.create(kMaxTlsSize + 1) == nullptr);
    CHECK(k.pool.bytes_in_use() == pool_before);   // the rejected requests allocated nothing
    ThreadContext* t = k.threads.create(kMaxTlsSize);
    CHECK(t != nullptr);
    k.threads.destroy(t);
    // A template too big for the 32-bit formula saturates instead of wrapping, so create() still rejects it.
    TlsTemplate huge;
    huge.zero_fill = 0xFFFFFFFFu;
    CHECK(xapi_tls_size(huge) == 0xFFFFFFFFu);
}
