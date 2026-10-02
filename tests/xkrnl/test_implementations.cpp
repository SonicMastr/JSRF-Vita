#include <doctest/doctest.h>
#include <xkrnl/exports.h>
#include <xkrnl/kernel.h>

#include <set>

#include "implementation_entry.h"

using namespace xkrnl;

namespace {
long XBOXAPI stdcall_function(long a) { return a; }
long XFASTCALL fastcall_function(long a) { return a; }
long XCDECL cdecl_function(long a) { return a; }
}  // namespace

TEST_CASE("implementation_entry reads the calling convention from the function's type") {
    const Implementation s = detail::implementation_entry(187, &stdcall_function);    // NtClose: stdcall
    CHECK(s.ordinal == 187);
    CHECK(s.function == reinterpret_cast<const void*>(&stdcall_function));
    CHECK(s.conv == CallConv::Stdcall);
#if defined(_M_IX86)
    CHECK(detail::implementation_entry(160, &fastcall_function).conv == CallConv::Fastcall);
    CHECK(detail::implementation_entry(8, &cdecl_function).conv == CallConv::Cdecl);
#else
    // One calling convention on this target: the entry takes the export table's.
    CHECK(detail::implementation_entry(160, &fastcall_function).conv == CallConv::Fastcall);   // KfRaiseIrql
    CHECK(detail::implementation_entry(8, &cdecl_function).conv == CallConv::Cdecl);           // DbgPrint
#endif
}

TEST_CASE("every kernel implementation is a function JSRF imports, with the export table's convention") {
    std::set<uint16_t> seen;
    for (const Implementation& impl : implementations()) {
        INFO("ordinal ", impl.ordinal);
        const KernelExport* e = find_kernel_export(impl.ordinal);
        REQUIRE(e != nullptr);
        CHECK(e->kind == ExportKind::Function);
        CHECK(impl.function != nullptr);
        CHECK(impl.conv == e->conv);
        CHECK(seen.insert(impl.ordinal).second);   // each ordinal once
    }
}
