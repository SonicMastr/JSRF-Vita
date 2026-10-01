#include <doctest/doctest.h>
#include <windows.h>

#include <cstring>
#include <memory>
#include <vector>

#include "patch/exec_arena.h"
#include "patch/fs_rewrite.h"
#include "runtime/fs_tls.h"
#include "runtime/xthread.h"

using namespace host::runtime;

static uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}

static uint32_t addr(const void* p) {
    return uint32_t(uintptr_t(p));
}

TEST_CASE("init_xbox_thread fills the fake KPCR/KTHREAD the way JSRF's CRT reads them") {
    auto t = std::make_unique<XboxThread>();
    const host::xbe::Tls tls{0, 0, 0x00264850, 0, 0x0C, 0};
    const uint8_t no_template[1] = {0};
    std::string err;
    REQUIRE_MESSAGE(init_xbox_thread(*t, &tls, std::span<const uint8_t>(no_template, 0), err), err);

    REQUIRE(t->tls_block.size() == 0x14);
    CHECK(rd(t->kpcr, kpcr_off::StackBase) == addr(&t->slots[64]));
    CHECK(rd(t->kpcr, kpcr_off::StackLimit) == addr(&t->slots[0]));
    CHECK(rd(t->kpcr, kpcr_off::Self) == addr(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::SelfPcr) == addr(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::Prcb) == addr(t->kpcr + kpcr_off::PrcbData));
    CHECK(t->kpcr[kpcr_off::Irql] == 0);
    CHECK(rd(t->kpcr, kpcr_off::CurrentThread) == addr(t->kthread));
    CHECK(rd(t->kthread, kthread_off::TlsData) == addr(t->tls_block.data()));
    CHECK(rd(t->kthread, kthread_off::UniqueThread) == GetCurrentThreadId());
    CHECK(t->slots[64 - 5] == addr(t->tls_block.data()));   // [StackBase + tls_index*4], tls_index = -5

    // The CRT's sequence: mov eax, fs:[0x28]; mov eax, [eax+0x28]; ret  ->  TLS block.
    host::patch::ExecArena arena;
    uint8_t* code = arena.alloc(16);
    const uint8_t crt[] = {0x64, 0xA1, 0x28, 0, 0, 0, 0x8B, 0x40, 0x28, 0xC3};
    std::memcpy(code, crt, sizeof crt);
    REQUIRE(host::patch::rewrite_fs_site(code, 6, arena, fake_kpcr_tls_slot(), err));
    CHECK(reinterpret_cast<uint32_t(__cdecl*)()>(code)() == addr(t->tls_block.data()));

    set_current_fake_kpcr(nullptr);  // `t` is about to be destroyed; do not leave the TLS slot dangling
}

TEST_CASE("init_xbox_thread copies the TLS template and rejects out-of-range indexes") {
    auto t = std::make_unique<XboxThread>();
    const host::xbe::Tls tls{0x1000, 0x1004, 0, 0, 0x0C, 0};
    const uint8_t tmpl[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    std::string err;
    REQUIRE(init_xbox_thread(*t, &tls, tmpl, err));
    CHECK(std::memcmp(t->tls_block.data(), tmpl, 4) == 0);
    CHECK(t->tls_block[4] == 0);

    const host::xbe::Tls huge{0, 0x1000, 0, 0, 0, 0};   // index -1025: outside the 64-slot array
    const uint32_t stack_base_before = rd(t->kpcr, kpcr_off::StackBase);
    const uint32_t tls_data_before = rd(t->kthread, kthread_off::TlsData);
    REQUIRE(stack_base_before != 0);
    CHECK_FALSE(init_xbox_thread(*t, &huge, {}, err));
    CHECK(err.find("TLS index") != std::string::npos);

    // A rejected re-init must not disturb the already-installed thread.
    CHECK(rd(t->kpcr, kpcr_off::StackBase) == stack_base_before);
    CHECK(rd(t->kthread, kthread_off::TlsData) == tls_data_before);
    CHECK(std::memcmp(t->tls_block.data(), tmpl, 4) == 0);

    set_current_fake_kpcr(nullptr);
}
