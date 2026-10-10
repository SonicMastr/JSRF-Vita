// XcSHAInit / XcSHAUpdate / XcSHAFinal (spec M2 §4.6): SHA-1 (FIPS 180-4), used by XAPI to sign saves. The state
// lives in the guest's context buffer, which is the XDK's A_SHA_CTX: 116 bytes. Ghidra confirms XAPI reserves exactly
// that: XCalculateSignatureBegin (xapi__FUN_00146B52, 0x00146B52) allocates a 0x7C-byte block and passes block + 8
// as the context, leaving 0x74 = 116 bytes.
// The state is copied in and out with memcpy, because the guest buffer is not guaranteed to be aligned for our
// fields.
#include <algorithm>
#include <cstdint>
#include <cstring>

#include "xkrnl/functions.h"
#include "xkrnl/sha1.h"

namespace xkrnl {
namespace {

static_assert(sizeof(Sha1State) <= 116, "the SHA-1 state must fit the guest's A_SHA_CTX");

uint32_t rotl(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

void compress(uint32_t h[5], const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = uint32_t(block[4 * i]) << 24 | uint32_t(block[4 * i + 1]) << 16 | uint32_t(block[4 * i + 2]) << 8 |
               uint32_t(block[4 * i + 3]);
    }
    for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f = 0, k = 0;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        const uint32_t t = rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void update(Sha1State& s, const uint8_t* data, size_t length) {
    s.total_bytes += length;
    while (length > 0) {
        const size_t n = std::min<size_t>(64 - s.block_used, length);
        std::memcpy(s.block + s.block_used, data, n);
        s.block_used += uint32_t(n);
        data += n;
        length -= n;
        if (s.block_used == 64) {
            compress(s.h, s.block);
            s.block_used = 0;
        }
    }
}

Sha1State load(const UCHAR* context) {
    Sha1State s;
    std::memcpy(&s, context, sizeof s);
    // The context is guest memory: if the guest skipped XcSHAInit, block_used can be anything, and update() uses it as
    // an index into `block`. Keep it inside the block (0..63) so a bad context gives a wrong digest, not a host
    // buffer overrun. XAPI always calls XcSHAInit first (Ghidra: the calls to the stub at 0x0014B782 are at
    // 0x00146A8E and 0x00146AF7).
    s.block_used &= 63;
    return s;
}

void store(UCHAR* context, const Sha1State& s) {
    std::memcpy(context, &s, sizeof s);
}

Sha1State initial_state() {
    Sha1State s{};
    s.h[0] = 0x67452301;   // FIPS 180-4 initial hash value
    s.h[1] = 0xEFCDAB89;
    s.h[2] = 0x98BADCFE;
    s.h[3] = 0x10325476;
    s.h[4] = 0xC3D2E1F0;
    return s;
}

// Pads the message and writes the 20-byte digest.
void finish(Sha1State& s, uint8_t* digest) {
    // Padding: one 0x80 byte, zeros up to 56 bytes into a block, then the message length in bits, big-endian.
    const uint64_t bit_length = s.total_bytes * 8;
    const uint8_t one = 0x80;
    update(s, &one, 1);
    const uint8_t zero = 0;
    while (s.block_used != 56) update(s, &zero, 1);
    uint8_t length_bytes[8];
    for (int i = 0; i < 8; ++i) length_bytes[i] = uint8_t(bit_length >> (56 - 8 * i));
    update(s, length_bytes, 8);
    for (int i = 0; i < 5; ++i) {
        digest[4 * i] = uint8_t(s.h[i] >> 24);
        digest[4 * i + 1] = uint8_t(s.h[i] >> 16);
        digest[4 * i + 2] = uint8_t(s.h[i] >> 8);
        digest[4 * i + 3] = uint8_t(s.h[i]);
    }
}

}  // namespace

Sha1State sha1_initial_state() { return initial_state(); }
void sha1_update(Sha1State& state, const void* data, size_t bytes) {
    update(state, static_cast<const uint8_t*>(data), bytes);
}
void sha1_finish(Sha1State& state, uint8_t digest[20]) { finish(state, digest); }

void sha1(const void* data, size_t length, uint8_t digest[20]) {
    Sha1State s = initial_state();
    update(s, static_cast<const uint8_t*>(data), length);
    finish(s, digest);
}

void XBOXAPI XcSHAInit(xmem::GuestPtr<UCHAR> Context) {
    store(Context.get(), initial_state());
}

void XBOXAPI XcSHAUpdate(xmem::GuestPtr<UCHAR> Context, xmem::GuestPtr<UCHAR> Input, ULONG Length) {
    Sha1State s = load(Context.get());
    update(s, Input.get(), Length);
    store(Context.get(), s);
}

void XBOXAPI XcSHAFinal(xmem::GuestPtr<UCHAR> Context, xmem::GuestPtr<UCHAR> Digest) {
    Sha1State s = load(Context.get());
    finish(s, Digest.get());
    store(Context.get(), s);
}

}  // namespace xkrnl
