// The kernel thunk table on a native host (spec M14-D7): each import slot becomes what translated code calls through
// it, an id the externals table maps to the implementation's adapter, or the guest address of a data export.
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <guest_calls.h>
#include <kernel_imports.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/status.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "../xkrnl/kernel_fixture.h"

using namespace xkrnl;

namespace {

constexpr uint32_t kOrdinalImport = 0x80000000u;   // the XBE's "import by ordinal" flag (spec §4)
constexpr uint16_t kNtClose = 187;
constexpr uint16_t kKeTickCount = 156;               // a data export
constexpr uint16_t kDbgPrint = 8;                    // a function xkrnl does not implement

}  // namespace

TEST_CASE("a native host's kernel thunk table holds import ids and data export addresses") {
    KernelFixture f({}, false, 0, test_support::GuestLayout::Block, /*guest_stack_blocks=*/true);
    native::install(native::Options{});
    auto* table = static_cast<uint32_t*>(f.block.bytes(16));
    table[0] = kOrdinalImport | kNtClose;
    table[1] = kOrdinalImport | kKeTickCount;
    table[2] = kOrdinalImport | kDbgPrint;
    table[3] = 0;   // the terminator

    const native::DataExportStorage storage = [&f](const KernelExport& e) {
        return xmem::guest(f.kernel->data_export(e.ordinal));
    };
    native::KernelImportCounts counts;
    std::string err;
    REQUIRE_MESSAGE(native::install_kernel_imports(test_support::GuestBlock::addr(table), implementations(), storage,
                                                   counts, err),
                    err);
    CHECK(counts.implemented == 1);
    CHECK(counts.data == 1);
    CHECK(counts.trapped == 1);
    CHECK(table[0] == native::kKernelImportBase + kNtClose);
    CHECK(table[1] == xmem::guest(f.kernel->data_export(kKeTickCount)));
    CHECK(table[2] == native::kKernelImportBase + kDbgPrint);   // unimplemented: calling it stops with its name

    // Translated code calls through the slot: `call [table]` pushes the return address, then the adapter runs
    // NtClose(0x1234), a handle nobody opened.
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.esp -= 8;
    game::recomp::store32(cpu.esp, 0x00012345);   // the return address
    game::recomp::store32(cpu.esp + 4, 0x1234);   // Handle
    game::recomp::call_indirect(cpu, table[0]);
    CHECK(cpu.eax == uint32_t(STATUS_INVALID_HANDLE));
    CHECK(cpu.esp == esp);   // stdcall: RET 4 popped the argument with the return address

    native::clear_externals();
    native::uninstall();
}

TEST_CASE("install_kernel_imports refuses a slot that is not an ordinal import and an unknown ordinal") {
    KernelFixture f;
    auto* table = static_cast<uint32_t*>(f.block.bytes(8));
    const native::DataExportStorage storage = [](const KernelExport&) { return xmem::GuestAddr(0); };
    native::KernelImportCounts counts;
    std::string err;
    table[0] = 0x00123456;   // already patched, or not a thunk table
    table[1] = 0;
    CHECK_FALSE(native::install_kernel_imports(test_support::GuestBlock::addr(table), implementations(), storage,
                                               counts, err));
    CHECK(err.find("not an ordinal import") != std::string::npos);
    table[0] = kOrdinalImport | 999;
    CHECK_FALSE(native::install_kernel_imports(test_support::GuestBlock::addr(table), implementations(), storage,
                                               counts, err));
    CHECK(err.find("unknown kernel ordinal 999") != std::string::npos);
    native::clear_externals();
}
