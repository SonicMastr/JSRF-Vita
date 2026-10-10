#pragma once
// implementation_entry<&Function>(ordinal) builds a table row: the function, its calling convention, and its adapter
// for translated code (spec M14-D7). The registry checks the convention against the export table (spec M2 §3.3). On
// 32-bit x86, __stdcall, __fastcall and __cdecl function pointers are different types, so the convention comes from
// the type. Other targets have one function type; there the row takes the export table's convention, and the adapter
// for it. (No implemented export takes a variable argument list: DbgPrint, the one the XDK has, stays a trap.)
#include "xkrnl/adapter.h"
#include "xkrnl/exports.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

template <auto F>
Implementation implementation_entry(uint16_t ordinal) {
#if defined(_M_IX86)
    constexpr CallConv conv = ConventionOf<decltype(F)>::value;
    return {ordinal, reinterpret_cast<const void*>(F), conv, adapter<F, conv>()};
#else
    const KernelExport* e = find_kernel_export(ordinal);
    const CallConv conv = e ? e->conv : CallConv::None;
    return {ordinal, reinterpret_cast<const void*>(F), conv, adapter_for<F>(conv)};
#endif
}

}  // namespace xkrnl::detail
