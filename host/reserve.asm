; Reserves the guest (Xbox) address range for the XBE sections (spec 6.1, 12.2).
;
; jsrf.exe is linked at /BASE:0x10000 and its .text section starts at RVA 0x1000, so the first byte
; of .text is VA 0x11000 = the first XBE section. If this array is the very first thing in .text it
; sits at exactly VA 0x11000 and covers 0x11000..0x289000, so the Windows loader owns that range
; before anything else can take it. map_sections() later copies the XBE sections into it.
;
; Why MASM and not C++: `#pragma section` always emits CNT_INITIALIZED_DATA (flags 60100040), never
; CNT_CODE. The linker only folds `.text$xxx` groups into .text when their attributes match the
; compiler's code sections, so the C++ version landed in its own PE section after .bss (observed at
; VA 0x193000). A MASM segment of class 'CODE' gets CNT_CODE and so joins the .text group.
;
; Why it sorts first: the linker orders `.text$...` groups by their suffix, and "00xbe" sorts before
; "mn" (normal compiler code), "di", "x" and "yd".
;
; Only the jsrf executable links this file; tests must not.
.686
.model flat

; The leading underscore on both symbols is the x86 cdecl decoration that the C++ side
; (`extern "C" unsigned char jsrf_xbe_reservation[]`) expects. MASM's `.model flat` without a
; language type does not add it, so it is written by hand.
;
; _jsrf_xbe_reservation_end marks the byte just past the array. main.cpp passes both symbols to
; check_layout(), which verifies the array really is kReservationSize bytes long, because the
; 0x278000 here and the C++ constant are written independently.
_XBERES SEGMENT PARA PUBLIC 'CODE' ALIAS(".text$00xbe")
PUBLIC _jsrf_xbe_reservation
PUBLIC _jsrf_xbe_reservation_end
_jsrf_xbe_reservation DB 278000h DUP(0)   ; 0x278000 = kReservationSize (host/loader/address_space.h)
_jsrf_xbe_reservation_end LABEL BYTE
_XBERES ENDS

; The guest block (spec M14-D1): uninitialized image memory for the guest arena (0x02000000, 128 MB) and the
; kernel-state slot after it (0x0A000000, 1 MB). The Windows loader puts the main thread's stack, the process heap and
; the NLS mappings right after the image before main() runs (measured 2026-10-07: 0x01F10000-0x0395B000), so that
; range cannot be reserved at run time; as part of the image it is jsrf.exe's before anything else is mapped.
;
; The linker places this section right after .text (VA 0x01145000 in the release build of 2026-10-07). Its size makes
; it reach 0x0A100000 from any start at or after the XBE's end: 0x0A100000 - 0x00290000 = 0x09E70000
; (kImageBlockBytes in host/guest_arena.h, written independently; `jsrf --check-layout` verifies both and that the
; section covers the arena and the slot). Class 'BSS' with DUP(?) makes it uninitialized data, so it adds nothing to
; the file; /SECTION:.arena,ERW lets the kernel make its pages executable (the Xbox has no no-execute bit).
_ARENARES SEGMENT PAGE PUBLIC 'BSS' ALIAS(".arena")
PUBLIC _jsrf_guest_block
PUBLIC _jsrf_guest_block_end
_jsrf_guest_block DB 9E70000h DUP(?)   ; 0x09E70000 = kImageBlockBytes (host/guest_arena.h)
_jsrf_guest_block_end LABEL BYTE
_ARENARES ENDS

END
