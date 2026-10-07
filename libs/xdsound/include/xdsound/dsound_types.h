#pragma once
// Xbox DirectSound structures and constants (XDK 4134) as the game passes them (spec M3a §4.4; notes §F).
#include <xkrnl/callconv.h>
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace xdsound {

using DWORD = uint32_t;
using LONG = int32_t;
using WORD = uint16_t;
using HRESULT = int32_t;

constexpr HRESULT kDS_OK = 0;
constexpr HRESULT kDSErrInvalidCall = int32_t(0x88780032);   // DSERR_INVALIDCALL
constexpr HRESULT kDSErrOutOfMemory = int32_t(0x8007000E);

constexpr DWORD kPlayLooping = 1;          // DSBPLAY_LOOPING (Play's dwFlags at 0x001415A6)
constexpr DWORD kStatusPlaying = 1;        // DSBSTATUS_PLAYING (tested & 1 at 0x00170AD2)
constexpr DWORD kStatusLooping = 4;        // DSBSTATUS_LOOPING
// DSBLOCK_* as CDirectSoundBuffer_Lock (0x0019ECF8, behind IDirectSoundBuffer_Lock 0x0019F230) tests its flag byte:
// bit 0 re-reads the play cursor and uses it as the offset, bit 1 replaces the length with the buffer's size.
constexpr DWORD kLockFromWriteCursor = 1;  // DSBLOCK_FROMWRITECURSOR
constexpr DWORD kLockEntireBuffer = 2;     // DSBLOCK_ENTIREBUFFER (0x0016C8A9 passes 2)

#pragma pack(push, 2)
// 18 bytes (mmreg.h packs it). CRI fills it at 0x00141434 as {1, ch, 44100, ch*2*44100, ch*2, 16, 0}.
struct WAVEFORMATEX {
    WORD wFormatTag;
    WORD nChannels;
    DWORD nSamplesPerSec;
    DWORD nAvgBytesPerSec;
    WORD nBlockAlign;
    WORD wBitsPerSample;
    WORD cbSize;
};
#pragma pack(pop)
static_assert(sizeof(WAVEFORMATEX) == 18 && offsetof(WAVEFORMATEX, nBlockAlign) == 12);

struct DSBUFFERDESC {   // 6 dwords (notes §F; CRI fills it at 0x00141434)
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwBufferBytes;
    xmem::GuestAddr lpwfxFormat;   // a const WAVEFORMATEX* in guest memory (spec M14-D3: 32 bits on every host)
    xmem::GuestAddr lpMixBins;     // a const DSMIXBINS* in guest memory, or 0
    DWORD dwInputMixBin;
};
static_assert(sizeof(DSBUFFERDESC) == 0x18 && offsetof(DSBUFFERDESC, lpwfxFormat) == 0xC &&
              offsetof(DSBUFFERDESC, dwInputMixBin) == 0x14);

struct DSCAPS {   // GetCaps fills 4 dwords (the game zeroes them first at 0x00168517)
    DWORD dwFree2DBuffers;
    DWORD dwFree3DBuffers;
    DWORD dwFreeBufferSGEs;
    DWORD dwMemoryAllocated;
};
static_assert(sizeof(DSCAPS) == 16);

}  // namespace xdsound
