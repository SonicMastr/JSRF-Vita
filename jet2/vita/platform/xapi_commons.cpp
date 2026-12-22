// The commons of the decompiled XAPI (and NtGlobalFlag, which the retail title links as one rather than importing
// it), zero-filled at the sizes of Jet2Decomp src/XDK/Usb/data_0027DBC0.asm (its COMM lines). The units declare them
// with their own types (xapiheap.c, xapi0.c, thread.c, powerdwn.c, heap.c).
#include <cstdint>

extern "C" {
alignas(8) uint8_t XapiProcessHeap[4];
alignas(8) uint8_t XapiTlsSize[8];
alignas(8) uint8_t XapiCurrentTopLevelFilter[4];
alignas(8) uint8_t XapiAutoPowerDownGlobals[84];
alignas(8) uint8_t NtGlobalFlag[4];
}
