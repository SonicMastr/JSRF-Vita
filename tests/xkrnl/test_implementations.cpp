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

TEST_CASE("implementation_entry reads the calling convention from the function's type, with its adapter") {
    const Implementation s = detail::implementation_entry<&stdcall_function>(187);    // NtClose: stdcall
    CHECK(s.ordinal == 187);
    CHECK(s.function == reinterpret_cast<const void*>(&stdcall_function));
    CHECK(s.conv == CallConv::Stdcall);
    CHECK(s.native == adapter<&stdcall_function, CallConv::Stdcall>());
    // On x86 the three function types differ, so the entry reads the convention from the type. On other targets there
    // is one convention and the entry takes the export table's. Either way the result is the table's value, and the
    // adapter is that convention's.
    const Implementation f = detail::implementation_entry<&fastcall_function>(160);   // KfRaiseIrql
    CHECK(f.conv == CallConv::Fastcall);
    CHECK(f.native == adapter<&fastcall_function, CallConv::Fastcall>());
    const Implementation c = detail::implementation_entry<&cdecl_function>(8);        // DbgPrint
    CHECK(c.conv == CallConv::Cdecl);
    CHECK(c.native == adapter<&cdecl_function, CallConv::Cdecl>());
}

TEST_CASE("every kernel implementation has an adapter for translated code (spec M14-D7)") {
    for (const Implementation& impl : implementations()) {
        INFO("ordinal " << impl.ordinal);
        CHECK(impl.native != nullptr);
    }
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
