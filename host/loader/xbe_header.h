#pragma once
// Puts the XBE header where native XAPI expects it (spec M2-D3, §3.2).
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace host::loader {

// The header page: jsrf.exe's PE header page at 0x10000, where the XBE header belongs.
constexpr uint32_t kHeaderPageSize = 0x1000;

// Turns `page` into a hybrid that is both the XBE header (what native XAPI reads at 0x10000) and a valid PE header
// for Windows. Windows keeps reading the in-memory PE header of the exe after loading it: exception dispatch (handler
// validation through RtlImageNtHeader and the load-config data), thread creation (SizeOfStackReserve and
// SizeOfStackCommit in the optional header) and per-thread TLS setup (the TLS data directory). That is why the whole
// original NT headers are kept, not just a stub. Layout:
//   0x000-0x001  "MZ" (IMAGE_DOS_HEADER.e_magic), instead of the XBE magic's first two bytes
//   0x002-0x03B  XBE header bytes (rest of the magic, then the RSA signature, which nothing in the running game reads)
//   0x03C-0x03F  e_lfanew: the offset of the NT headers copy below, instead of four signature bytes
//   0x040-size   XBE header bytes, unchanged (certificate pointer at 0x118, stack size at 0x130, ...)
//   align8(size) a copy of jsrf.exe's original NT headers ("PE\0\0", file header, optional header, section table)
//   the rest of the page is zero.
// The original page is saved in `saved_page`, and the page is left read-write. The page is written so that it holds a
// valid MZ, e_lfanew and NT headers at every moment (see the comment in the .cpp). The spike
// (tests/spike/header_overwrite.cpp) shows that exceptions, minidumps, TLS and module queries keep working.
//
// Everything is validated before anything is written, so on failure the page is untouched and `err` says why: the
// page is not a valid PE header; the XBE header is empty or does not fit; the XBE header plus the NT headers copy do
// not fit; the optional header is not PE32; a data directory points into the header page (it would then point at
// overwritten bytes); or the page cannot be made writable. A refusal never changes the page protection either.
bool install_xbe_header(uint8_t* page, std::span<const uint8_t> xbe_header, std::vector<uint8_t>& saved_page,
                        std::string& err);

}  // namespace host::loader
