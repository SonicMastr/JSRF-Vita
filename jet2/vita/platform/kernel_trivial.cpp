// Kernel functions small enough to write here: our kernel library has no export of these names (JSRF's XBE imports
// none of them). Signatures as the decompiled XAPI declares them (XDK/Xapi/*.c); ULONG is 32 bits, USHORT 16.
#include <cstddef>
#include <cstdint>

#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

namespace {

// UNICODE_STRING (XDK ntdef.h): lengths are in bytes, the characters 16-bit.
struct UnicodeString {
    uint16_t length;
    uint16_t maximum_length;
    char16_t *buffer;
};
static_assert(sizeof(UnicodeString) == 8, "UNICODE_STRING");

}  // namespace

// XDK/Xapi/kthunks.c DebugBreak. No debugger is attached to a shipped title, so there is nothing to break into.
extern "C" void DbgBreakPoint(void) {}

// XDK/Xapi/thread.c SwitchToThread. A zero-length delay is the run token's yield in deterministic mode and does not
// sleep in normal mode (ke_dispatcher.cpp), so the host thread yields too. Returns STATUS_SUCCESS: the library does
// not say whether another thread ran, and SwitchToThread only tests for STATUS_NO_YIELD_PERFORMED.
extern "C" int32_t NtYieldExecution(void) {
    xkrnl::delay_execution(1 /* UserMode */, false, 0);
    xplat_yield();
    return 0;
}

// XDK/Xapi/heap.c RtlZeroHeap: fills Length bytes (whole dwords) with Pattern.
extern "C" void RtlFillMemoryUlong(void *destination, uint32_t length, uint32_t pattern) {
    auto *words = static_cast<uint32_t *>(destination);
    for (uint32_t i = 0; i < length / 4; ++i) words[i] = pattern;
}

// XDK/Xapi/bitmapa.asm (0x0014B6C0) is one BSF: the index of the lowest set bit. BSF leaves its result undefined for
// 0; 0 is returned here. format.c passes a sector size, never 0.
extern "C" uint8_t RtlFindFirstSetRightMember(uint32_t set) {
    return set == 0 ? 0 : static_cast<uint8_t>(__builtin_ctz(set));
}

// XDK/Xapi/debug.c OutputDebugStringW. The string is not copied: Buffer points at the source. A null source gives
// an empty string.
extern "C" void RtlInitUnicodeString(UnicodeString *destination, const char16_t *source) {
    size_t characters = 0;
    while (source != nullptr && source[characters] != u'\0') ++characters;
    destination->length = static_cast<uint16_t>(characters * sizeof(char16_t));
    destination->maximum_length = source != nullptr
        ? static_cast<uint16_t>(destination->length + sizeof(char16_t))
        : 0;
    destination->buffer = const_cast<char16_t *>(source);
}
