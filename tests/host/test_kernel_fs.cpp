#include <doctest/doctest.h>
#include <xkrnl/kernel.h>

#include <atomic>
#include <cstring>
#include <string>

#include "patch/exec_arena.h"
#include "patch/fs_rewrite.h"
#include "runtime/fs_tls.h"
#include "guest_block.h"

namespace {

// Two guest-style snippets, rewritten at run time exactly like the XBE's fs: sites (spec §6.2 step 5):
//   data reader: mov eax, fs:[0x28] ; mov eax, [eax+0x28] ; ret   -> KTHREAD.TlsData (as the CRT at 0x17E3F8 reads it)
//   slot reader: mov ecx, fs:[0x04] ; mov eax, [ecx-0x14] ; ret   -> [StackBase + _tls_index*4] with index -5
uint8_t* g_data_reader = nullptr;
uint8_t* g_slot_reader = nullptr;
std::atomic<uint32_t> g_tls_data{0};
std::atomic<uint32_t> g_first_dword{0};

void XCDECL entry() {
    g_tls_data = reinterpret_cast<uint32_t(__cdecl*)()>(g_data_reader)();
    g_first_dword = reinterpret_cast<uint32_t(__cdecl*)()>(g_slot_reader)();
}

uint8_t* copy_code(host::patch::ExecArena& arena, const uint8_t* bytes, size_t n) {
    uint8_t* p = arena.alloc(n);
    std::memcpy(p, bytes, n);
    return p;
}

}  // namespace

TEST_CASE("rewritten fs: code on a kernel entry thread reads the Xbox TLS layout") {
    host::patch::ExecArena arena;
    std::string err;
    const uint8_t data_reader[] = {0x64, 0xA1, 0x28, 0, 0, 0, 0x8B, 0x40, 0x28, 0xC3};
    const uint8_t slot_reader[] = {0x64, 0x8B, 0x0D, 0x04, 0, 0, 0, 0x8B, 0x41, 0xEC, 0xC3};
    g_data_reader = copy_code(arena, data_reader, sizeof data_reader);
    g_slot_reader = copy_code(arena, slot_reader, sizeof slot_reader);
    REQUIRE(host::patch::rewrite_fs_site(g_data_reader, 6, arena, host::runtime::fake_kpcr_tls_slot(), err));
    REQUIRE(host::patch::rewrite_fs_site(g_slot_reader, 7, arena, host::runtime::fake_kpcr_tls_slot(), err));

    xkrnl::Config config;
    config.tls.zero_fill = 0x0C;   // JSRF's template (spec §4): a 0x14-byte TLS area, index -5
    xkrnl::Kernel kernel(config, xkrnl::HostHooks{&host::runtime::set_current_fake_kpcr, nullptr});
    kernel.make_current();
    REQUIRE_MESSAGE(kernel.start_entry_thread(test_support::routine<&entry>(), 0x10000, err), err);
    CHECK(kernel.wait_for_exit() == xkrnl::ExitReason::AllThreadsExited);
    CHECK(g_tls_data != 0);
    CHECK(g_first_dword == g_tls_data + 4);
}
