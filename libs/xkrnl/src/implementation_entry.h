#pragma once
// implementation_entry(ordinal, &Function) builds a table row and records the function's calling convention from
// its type, so the registry can check it against the export table (spec M2 §3.3). On 32-bit x86, __stdcall,
// __fastcall and __cdecl function pointers are different types, so overloading tells them apart. Other targets have
// one convention; there the row takes the export table's value.
#include "xkrnl/exports.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

#if defined(_M_IX86)
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__stdcall* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Stdcall};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__fastcall* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Fastcall};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__cdecl* f)(A...)) {
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Cdecl};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R(__cdecl* f)(A..., ...)) {   // varargs (DbgPrint)
    return {ordinal, reinterpret_cast<const void*>(f), CallConv::Cdecl};
}
#else
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R (*f)(A...)) {
    const KernelExport* e = find_kernel_export(ordinal);
    return {ordinal, reinterpret_cast<const void*>(f), e ? e->conv : CallConv::None};
}
template <typename R, typename... A>
Implementation implementation_entry(uint16_t ordinal, R (*f)(A..., ...)) {
    const KernelExport* e = find_kernel_export(ordinal);
    return {ordinal, reinterpret_cast<const void*>(f), e ? e->conv : CallConv::None};
}
#endif

}  // namespace xkrnl::detail
