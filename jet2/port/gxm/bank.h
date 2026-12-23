// The shader bank at run time: one file of compiled programs, looked up by the hash of the HLSL the game's device asks
// for, and the log of the lookups that found nothing. Pure C++17: no libgxm and nothing of Jet2's, so it is tested on
// the PC (jet2/port/tests/bank).
//
// The file is written by tools/jet2shaders/build_bank.py. It derives from the game and from Jet2 and is never committed.
// All numbers are little-endian. The builder writes format 2; format 1, the banks without outputs words, is read too,
// so that one build of the port draws with a bank of either kind.
//
//   header, 64 bytes
//     0  char[8]  "JET2GXMB"
//     8  u32      format, 1 or 2
//    12  u32      the size of the whole file
//    16  u32      number of entries
//    20  u32      offset of the entry table
//    24  u32      offset of the reflection area
//    28  u32      size of the reflection area
//    32  u8[32]   SHA-256 of the psp2cgc that compiled the programs (information only)
//   entry table, 32 bytes an entry, sorted ascending by (hash, stage, variant, attribute mask), no key twice; in
//   format 2 the entries of variant 7 are sorted by (.., outputs word) and only their word tells them apart
//     0  u64      FNV-1a 64 of the HLSL source bytes; for a fallback, its number below
//     8  u8       stage: 0 vertex, 1 pixel (gpu::Stage)
//     9  u8       variant: 0 full, 1 without the blur taps, 2 fallback, 3 and 4: 0 and 1 without the alpha test,
//                  5 and 6: 1 and 4 without the texture scale, 7 (format 2) a vertex program that writes only the
//                  outputs of its word
//    10  u16      attribute mask: bit n is set when the source declares ATTRn
//    12  u32      offset of the program (16-byte aligned)
//    16  u32      size of the program
//    20  u32      offset of the entry's attributes
//    24  u16      size of uniform buffer 0; 0: the program reads no uniform
//    26  u8       texture units sampled, bit n for unit n
//    27  u8       of those, the units sampled as a cube map
//    28  u8       number of attributes
//    29  u8       flags: 1 the program discards, 2 it writes depth
//    30  u16      format 1: the vertex stride for the mask, 16 bytes for every input the source declares
//                 format 2: the outputs word (below); the stride is computed from the mask
//   reflection area: per vertex entry, its attributes in ascending order, 4 bytes each
//     0  u8       n of ATTRn
//     1  u8       the attribute's regIndex (SceGxmVertexAttribute)
//     2  u16      its offset in the vertex: 16 bytes for every input of the mask below n
//   programs: GXP images, each 16-byte aligned
//
// The outputs word (tools/jet2shaders/translate.py): bits 0-1, 2-3, 4-5 and 6-7 are TEXCOORD0 to 3, 0 not there, 1 two
// components, 2 three, 3 four; bit 8 the fog coordinate, bit 9 COLOR0, bit 10 COLOR1; 0x07FF is everything. A pixel
// entry holds what its program reads, closed: the texture coordinates below the highest read are there too, all four
// when the fog coordinate (TEXCOORD4) is read, so that a vertex program's TEXCOORDs are one range from TEXCOORD0 (guide
// 848: fragment programs are created without a vertex program). A variant 7 entry holds the closed word it writes; a
// whole vertex program and a fallback hold 0x07FF. Only the builder derives a word; the reader compares words.
//
// The line "want <mask, 4 hex> <hash, 16 hex> <outputs, 3 hex>\n" asks for the variant 7 of the vertex program with that
// mask and hash for that closed word. The device appends such lines to its miss file; build_bank.py --wanted and
// --misses read them.
//
// An input the compiler removed has no attribute record, but it keeps its place in the vertex: the host's vertices
// hold every input of the mask, so the stride and the offsets come from the mask, not from the program.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <mutex>
#include <string>
#include <string_view>

namespace jet2::gxm {

enum class ShaderStage : uint8_t { kVertex = 0, kPixel = 1 };
enum class ShaderVariant : uint8_t {
    kFull = 0, kNoBlur = 1, kFallback = 2, kNoTest = 3, kNoBlurNoTest = 4, kNoBlurNoScale = 5,
    kNoBlurNoTestNoScale = 6,
    kOutputs = 7,   // a vertex program that writes only an outputs word (format 2)
};

constexpr unsigned kMaximumAttributes = 16;
constexpr uint32_t kVertexVectorBytes = 16;
constexpr uint32_t kProgramAlignment = 16;
constexpr uint8_t kProgramDiscards = 1, kProgramWritesDepth = 2;
constexpr uint16_t kAllOutputs = 0x07FF;   // the outputs word of a program that reads or writes everything

// The fallbacks' numbers (build_bank.py FALLBACKS). A vertex fallback's is the sum of its parts.
constexpr uint64_t kFallbackHasColour = 1;        // reads ATTR3
constexpr uint64_t kFallbackHasTexcoord = 2;      // reads ATTR9
constexpr uint64_t kFallbackUntransformed = 4;    // applies the world-view-projection matrix
constexpr uint64_t kFallbackPixel = 8;
constexpr uint64_t kFallbackQuadPixel = 9;   // the same without discard, for the renderer's clear and blit quads
constexpr unsigned kVertexFallbacks = 8;
constexpr uint16_t kFallbackPositionMask = 1u << 0, kFallbackColourMask = 1u << 3, kFallbackTexcoordMask = 1u << 9;

uint16_t fallback_vertex_mask(uint64_t number);

uint64_t fnv1a64(std::string_view bytes);
uint32_t vertex_stride(uint16_t mask);
uint32_t attribute_offset(uint16_t mask, unsigned attribute);

struct BankAttribute {
    uint8_t attribute;   // n of ATTRn
    uint8_t reg;         // SceGxmVertexAttribute::regIndex
    uint16_t offset;
};

// One entry of an open bank. `gxp` points into the image.
struct BankProgram {
    uint64_t hash;
    ShaderStage stage;
    ShaderVariant variant;
    uint16_t attribute_mask;
    const uint8_t* gxp;
    uint32_t gxp_size;
    uint16_t buffer_bytes;
    uint8_t samplers, cubes, flags;
    uint16_t stride;    // of a vertex, from the attribute mask
    uint16_t outputs;   // the outputs word; kAllOutputs for every entry of a format 1 bank
    uint8_t attribute_count;
    const uint8_t* attributes;   // attribute_count records

    BankAttribute attribute(unsigned index) const;
};

// A view of a bank file in memory. Nothing is copied and nothing is allocated; the image must outlive the Bank and every
// program registered from it. Everything is checked by open(), so a lookup checks nothing. Reading is thread-safe.
class Bank {
public:
    // `data` must be 16-byte aligned, as the programs are aligned within the file. On false, error() says why and the
    // bank is empty. A bank without all the fallbacks is refused, so that a lookup can always answer.
    bool open(const void* data, size_t size);
    const char* error() const { return error_; }

    uint32_t size() const { return count_; }
    BankProgram at(uint32_t index) const;
    // The index of the entry with that key, or -1. A variant 7 entry is found with its word. Every other entry is the
    // one for its four parts whatever its word, and the default finds it; another word finds it only if it holds
    // that word. A format 1 bank holds kAllOutputs entries only.
    int32_t find(uint64_t hash, ShaderStage stage, ShaderVariant variant, uint16_t mask,
                 uint16_t outputs = kAllOutputs) const;

private:
    bool fail(const char* why);

    const uint8_t* image_ = nullptr;
    const uint8_t* table_ = nullptr;
    uint32_t count_ = 0;
    uint32_t format_ = 0;
    const char* error_ = "no bank is open";
};

// Where the miss records go. append() returns false when the bytes could not all be written.
class MissWriter {
public:
    virtual ~MissWriter() = default;
    virtual bool append(const void* data, size_t size) = 0;
};

// Appends to a file, opening it for every call: misses are rare, and what was written survives a crash.
class FileMissWriter : public MissWriter {
public:
    explicit FileMissWriter(std::string path) : path_(std::move(path)) {}
    bool append(const void* data, size_t size) override;

private:
    std::string path_;
};

// Counts the lookups and records what was not in the bank, for build_bank.py --misses: the sources of missed programs as
// "miss <stage> <mask> <hash> <length>\n", the source, "\n", and the vertex programs a draw wanted for an outputs word
// as "want <mask> <hash> <outputs>\n". Every key is recorded once, up to kMaximumRecords keys of both kinds and
// `maximum_bytes` of output; after a failed write nothing more is written. Thread-safe: the game compiles shaders on
// several threads (gpu.h).
class LookupLog {
public:
    static constexpr uint32_t kMaximumRecords = 256;

    explicit LookupLog(MissWriter* writer, size_t maximum_bytes = 2u << 20)
        : writer_(writer), maximum_bytes_(maximum_bytes) {}

    void hit() { hits_.fetch_add(1, std::memory_order_relaxed); }
    void miss(ShaderStage stage, uint16_t mask, uint64_t hash, std::string_view source);
    // A draw had a pixel program that reads `outputs` and no vertex program written for that word.
    void want(uint16_t mask, uint64_t hash, uint16_t outputs);

    uint32_t hits() const { return hits_.load(std::memory_order_relaxed); }
    uint32_t misses() const { return misses_.load(std::memory_order_relaxed); }
    uint32_t wants() const { return wants_.load(std::memory_order_relaxed); }
    uint32_t recorded() const;
    uint32_t dropped() const;   // keys that did not fit, or came after a failed write

private:
    // A record's key: a missed source's stage, or (wanted) the vertex program's outputs word.
    struct Seen {
        uint64_t hash;
        uint16_t mask, outputs;
        ShaderStage stage;
        bool wanted;
    };

    // Both with the lock held. first_seen() is false for a key already recorded or one past kMaximumRecords; write()
    // appends the parts of one record, one write each.
    bool first_seen(const Seen& key);
    void write(std::initializer_list<std::string_view> parts);

    MissWriter* writer_;
    const size_t maximum_bytes_;
    std::atomic<uint32_t> hits_{0}, misses_{0}, wants_{0};
    mutable std::mutex mutex_;
    Seen seen_[kMaximumRecords];
    uint32_t seen_count_ = 0, recorded_ = 0, dropped_ = 0;
    size_t written_bytes_ = 0;
    bool failed_ = false;
};

}  // namespace jet2::gxm
