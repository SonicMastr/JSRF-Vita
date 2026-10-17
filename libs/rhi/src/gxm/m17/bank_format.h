#pragma once
// M17 native GXM renderer: the offline shader bank's file format, its checks and its lookup (spec M17-D10, D11; plan
// Task 14). Portable code: the renderer loads the file into a block, checks it here before sceGxmInitialize, and then
// looks programs up by key. The bank builder (plan Task 24, tools/gxmbank) writes the same layout from Python; the C++
// writer below exists for the tests and for tools that already link rhi_gxm.
//
// Layout, little-endian, every offset from the start of the file:
//
//   0    BankHeader, 128 bytes
//   128  the key table: entry_count entries of BankEntry (24 bytes), sorted by hash
//   ...  the key blob: each entry's canonical key bytes (encode_key), back to back
//   ...  the GXPs: every program starts at a multiple of 16 and is padded to one, the entries' and then the synthetic
//        programs'
//
// A program pointer is 16-byte aligned in memory when the whole file is loaded to a 16-byte aligned block (the CDRAM
// bank block, M17-D10); sceGxmProgramCheck and the patcher need that alignment.
//
// The header carries the build identity (the generated gxm_build_identity.h, namespace identity): a bank is usable only by the build whose
// emitters wrote its Cg, with the same fast-vertex-lowering setting and Cg options (M17-D10). Raise kBankFormat
// (libs/rhi/cmake/gxm_build_identity.cmake) with any change to this layout or to encode_key.
//
// Lookup hashes the key and confirms a match by comparing the stored key bytes with the key's encoding in full, so a
// hash collision between unequal keys finds nothing (spec M16's rule, M17-D10).
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "program_keys.h"

namespace rhi::gxm::m17 {

// The programs of repository source that no key names (M17-D10): present, clear, and the magenta miss fragment.
// Present and clear are vertex and fragment pairs; the magenta fragment runs on the draw's own vertex program (M17-D11).
enum class SyntheticProgram : uint8_t {
    PresentVertex,
    PresentFragment,
    ClearVertex,
    ClearFragment,
    MagentaFragment,
};
constexpr size_t kSyntheticProgramCount = 5;
const char* synthetic_name(SyntheticProgram program);

// Where a synthetic program comes from (plan Task 20): the Cg source in the repository and the psp2cgc profile it is
// compiled with. The bank builder (plan Task 24) looks each program up here by value, so it needs no list of its own;
// each path is also in the emitter list of the build identity (libs/rhi/cmake/gxm_build_identity.cmake).
struct SyntheticSource {
    const char* path;       // relative to the repository root, '/' separators
    const char* profile;    // psp2cgc -profile: "sce_vp_psp2" or "sce_fp_psp2"
};
SyntheticSource synthetic_source(SyntheticProgram program);

// A bank file or a part of one in memory.
struct ByteView {
    const uint8_t* data = nullptr;
    size_t size = 0;
};

// Everything that makes one build's bank unusable by another. The generated header of plan Task 21 holds the current
// build's values; current_build_identity() reads them.
struct BuildIdentity {
    std::array<uint8_t, 32> emitter_sha256{};   // the SHA-256 over every source that shapes emitted Cg
    uint32_t format = 0;                        // the bank layout and key encoding version
    uint32_t fast_vertex_lowering = 0;          // 0 or 1: JSRF_FAST_VERTEX_LOWERING
    uint32_t cg_options_mask = 0;               // build-time options that change emitted Cg
};
BuildIdentity current_build_identity();
// The 64 lower-case hex digits of a digest, as the generated header spells it.
std::string digest_hex(const std::array<uint8_t, 32>& digest);

constexpr char kBankMagic[8] = {'J', 'S', 'R', 'F', 'G', 'X', 'M', 'B'};
constexpr uint32_t kBankAlignment = 16;

// What BankView::open reads of a GXP before sceGxmProgramCheck sees it (M17-D11). A GXP starts with a 0x40-byte header
// (tools/gxmbank/gxmbank.py GXP_HEADER_MIN) whose dword at +8 is the program's size without the padding that rounds
// the file up to 4 bytes (GXP_SIZE_OFFSET); the slot in the bank is that size rounded up. sceGxmProgramCheck trusts
// the header and reads that many bytes, so a slot that cannot hold them is refused here, before libgxm starts.
constexpr uint32_t kGxpHeaderBytes = 0x40;
constexpr uint32_t kGxpSizeFieldOffset = 8;

struct BankProgramSlot {
    uint32_t offset = 0;    // 0: absent
    uint32_t size = 0;
};

struct BankHeader {
    char magic[8];                              // kBankMagic
    uint32_t format;
    uint8_t emitter_sha256[32];
    uint32_t fast_vertex_lowering;
    uint32_t cg_options_mask;
    uint32_t entry_count;
    uint32_t table_offset;
    BankProgramSlot synthetic[kSyntheticProgramCount];
    uint32_t file_size;                         // the whole file, which catches truncation and trailing bytes
    uint8_t reserved[24];                       // zero
};
static_assert(sizeof(BankHeader) == 128, "the bank header is 128 bytes");

struct BankEntry {
    uint64_t hash;                              // hash_bytes of the key bytes
    uint32_t key_offset, key_size;
    uint32_t gxp_offset, gxp_size;
};
static_assert(sizeof(BankEntry) == 24, "a bank table entry is 24 bytes");

// One program in the bank: its GXP and the GXP's size, null and 0 for none.
struct BankProgram {
    const uint8_t* gxp = nullptr;
    uint32_t size = 0;
};

// A checked bank. It does not own the bytes: they must outlive the view and stay 16-byte aligned.
class BankView {
public:
    // Checks the whole file: magic and identity against `expected` (each mismatch names the bank's value and the
    // build's), the promised file size, the table (in the file and sorted by hash), every entry's ranges and GXP
    // alignment, and that all five synthetic programs are present and aligned. On a refusal returns nothing and
    // writes one line to `why`.
    static std::optional<BankView> open(ByteView bytes, const BuildIdentity& expected, std::string& why);

    size_t entry_count() const { return entry_count_; }

    // The program with exactly this key, or none.
    BankProgram lookup(const VertexProgramKey& key) const;
    BankProgram lookup(const FragmentProgramKey& key) const;
    const uint8_t* find(const VertexProgramKey& key) const { return lookup(key).gxp; }
    const uint8_t* find(const FragmentProgramKey& key) const { return lookup(key).gxp; }

    BankProgram synthetic_program(SyntheticProgram program) const;

    // Calls `visit(what, program)` for every program in the file: the table's entries (what = "entry <index>"), then the
    // synthetic programs in enum order (what = "synthetic <name>"). The renderer runs sceGxmProgramCheck over each before
    // sceGxmInitialize (M17-D11).
    void for_each_program(const std::function<void(const std::string& what, const BankProgram& program)>& visit) const;
    const uint8_t* synthetic(SyntheticProgram program) const { return synthetic_program(program).gxp; }

private:
    BankView() = default;
    BankProgram lookup_bytes(const std::vector<uint8_t>& key_bytes) const;
    BankEntry entry(size_t index) const;

    ByteView bytes_;
    size_t entry_count_ = 0;
    size_t table_offset_ = 0;
    std::array<BankProgram, kSyntheticProgramCount> synthetic_{};
};

// Builds a bank file in memory. The tests use it, and so can a C++ tool; tools/gxmbank writes the same layout.
class BankWriter {
public:
    explicit BankWriter(const BuildIdentity& identity) : identity_(identity) {}

    void add(const VertexProgramKey& key, std::vector<uint8_t> gxp);
    void add(const FragmentProgramKey& key, std::vector<uint8_t> gxp);
    // An entry with a chosen hash, for tests that need a collision. Real entries take hash_bytes(key_bytes).
    void add_raw(uint64_t hash, std::vector<uint8_t> key_bytes, std::vector<uint8_t> gxp);
    void set_synthetic(SyntheticProgram program, std::vector<uint8_t> gxp);

    // The file. The table is sorted by hash, then by key bytes, so the same entries give the same bytes in any order.
    // A missing synthetic program is written as absent (open then refuses the bank).
    std::vector<uint8_t> finish() const;

private:
    struct Entry {
        uint64_t hash;
        std::vector<uint8_t> key;
        std::vector<uint8_t> gxp;
    };
    BuildIdentity identity_;
    std::vector<Entry> entries_;
    std::array<std::vector<uint8_t>, kSyntheticProgramCount> synthetic_;
};

}  // namespace rhi::gxm::m17
