#include <doctest/doctest.h>
#include <cstring>
#include <xkrnl/exports.h>

using namespace xkrnl;

TEST_CASE("kernel export table covers JSRF's 120 imports, sorted and unique") {
    const ExportTable t = kernel_exports();
    REQUIRE(t.size == 120);
    for (size_t i = 1; i < t.size; ++i) CHECK(t.data[i - 1].ordinal < t.data[i].ordinal);
}

TEST_CASE("find_kernel_export returns names, kinds and conventions") {
    const KernelExport* nt_close = find_kernel_export(187);
    REQUIRE(nt_close);
    CHECK(std::strcmp(nt_close->name, "NtClose") == 0);
    CHECK(nt_close->kind == ExportKind::Function);
    CHECK(nt_close->conv == CallConv::Stdcall);

    const KernelExport* tick = find_kernel_export(156);
    REQUIRE(tick);
    CHECK(std::strcmp(tick->name, "KeTickCount") == 0);
    CHECK(tick->kind == ExportKind::Data);
    CHECK(tick->data_size == 4);

    // Fastcall (args in ECX/EDX) for Kf*, cdecl for the varargs DbgPrint; 256 = 16 keys x 16 bytes.
    CHECK(find_kernel_export(160)->conv == CallConv::Fastcall);   // KfRaiseIrql
    CHECK(find_kernel_export(8)->conv == CallConv::Cdecl);        // DbgPrint
    CHECK(find_kernel_export(354)->data_size == 256);             // XboxAlternateSignatureKeys
    CHECK(find_kernel_export(5) == nullptr);                      // between imported ordinals 4 and 8, not imported
    CHECK(find_kernel_export(9999) == nullptr);
}
