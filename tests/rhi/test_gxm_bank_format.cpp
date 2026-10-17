#include <doctest/doctest.h>
#include "gxm/m17/bank_format.h"
#include "gxm_build_identity.h"
#include <cstring>
#include <string>

// M17-D10 and D11: the bank file's layout, its header checks and its lookup (plan Task 14).
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {

BuildIdentity test_identity() {
    BuildIdentity id;
    for (size_t i = 0; i < id.emitter_sha256.size(); ++i) id.emitter_sha256[i] = uint8_t(0xA0 + i);
    id.format = 1;
    id.fast_vertex_lowering = 0;
    id.cg_options_mask = 0;
    return id;
}

// The bank looks at a GXP's header and nothing else (BankView::open, M17-D11): at least the 0x40-byte header, whose size
// field at +8 agrees with the slot. The body is opaque, and its first byte tells programs apart. `field` overrides the
// size field, for the cases that corrupt it.
std::vector<uint8_t> gxp(uint8_t tag, size_t size = 72, int64_t field = -1) {
    std::vector<uint8_t> bytes(size, tag);
    if (size >= kGxpSizeFieldOffset + 4) {
        const uint32_t declared = field < 0 ? uint32_t(size) : uint32_t(field);
        std::memcpy(bytes.data() + kGxpSizeFieldOffset, &declared, 4);
    }
    return bytes;
}

VertexProgramKey vertex_key(uint32_t tag) {
    VertexProgramKey key;
    key.family = Family::Nv2aVertex;
    key.xvs = {0x2078u | (1u << 16), tag, 2, 3, 4};
    return key;
}

FragmentProgramKey fragment_key(uint32_t tag) {
    FragmentProgramKey key;
    key.family = Family::Combiner;
    key.combiner.words[0] = tag;
    return key;
}

constexpr SyntheticProgram kAllSynthetic[] = {SyntheticProgram::PresentVertex, SyntheticProgram::PresentFragment,
                                              SyntheticProgram::ClearVertex, SyntheticProgram::ClearFragment,
                                              SyntheticProgram::MagentaFragment};

// A writer holding all five synthetic programs, which a bank needs.
BankWriter writer_with_synthetics(const BuildIdentity& id = test_identity()) {
    BankWriter writer(id);
    size_t index = 0;
    for (const SyntheticProgram program : kAllSynthetic) {
        writer.set_synthetic(program, gxp(uint8_t(0xE0 + index), 64 + index));
        ++index;
    }
    return writer;
}

ByteView view(const std::vector<uint8_t>& bytes) { return {bytes.data(), bytes.size()}; }

uint32_t get_u32(const std::vector<uint8_t>& bytes, size_t at) {
    uint32_t value = 0;
    std::memcpy(&value, bytes.data() + at, 4);
    return value;
}
void put_u32(std::vector<uint8_t>& bytes, size_t at, uint32_t value) { std::memcpy(bytes.data() + at, &value, 4); }

// Opens `bytes`, expecting `test_identity()`; returns the reason for a refusal and an empty string for success.
std::string refusal(const std::vector<uint8_t>& bytes, const BuildIdentity& expected = test_identity()) {
    std::string why;
    const auto bank = BankView::open(view(bytes), expected, why);
    if (bank) return "";
    CHECK_FALSE(why.empty());
    return why;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("GXM bank format: the header is a fixed layout") {
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11));
    const auto bytes = writer.finish();
    REQUIRE(bytes.size() > sizeof(BankHeader));
    CHECK(sizeof(BankHeader) == 128);
    CHECK(std::memcmp(bytes.data(), "JSRFGXMB", 8) == 0);
    CHECK(get_u32(bytes, 8) == 1);                    // format
    CHECK(bytes[12] == 0xA0);                         // emitter digest, 32 bytes
    CHECK(bytes[43] == 0xA0 + 31);
    CHECK(get_u32(bytes, 44) == 0);                   // fast vertex lowering
    CHECK(get_u32(bytes, 48) == 0);                   // Cg options mask
    CHECK(get_u32(bytes, 52) == 1);                   // entry count
    CHECK(get_u32(bytes, 56) == 128);                 // the key table follows the header
    CHECK(get_u32(bytes, 100) == bytes.size());       // file size
}

TEST_CASE("GXM bank format: a well-formed bank opens and finds its programs") {
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11));
    writer.add(fragment_key(2), gxp(0x22, 100));
    const auto bytes = writer.finish();
    std::string why;
    const auto bank = BankView::open(view(bytes), test_identity(), why);
    REQUIRE_MESSAGE(bank.has_value(), why);
    CHECK(bank->entry_count() == 2);
    const uint8_t* vertex = bank->find(vertex_key(1));
    REQUIRE(vertex != nullptr);
    CHECK(vertex[0] == 0x11);
    const uint8_t* fragment = bank->find(fragment_key(2));
    REQUIRE(fragment != nullptr);
    CHECK(fragment[0] == 0x22);
    const auto sized = bank->lookup(fragment_key(2));
    CHECK(sized.gxp == fragment);
    CHECK(sized.size == 100);
    for (size_t i = 0; i < 5; ++i) {
        const uint8_t* program = bank->synthetic(kAllSynthetic[i]);
        REQUIRE(program != nullptr);
        CHECK(program[0] == 0xE0 + i);
        CHECK(bank->synthetic_program(kAllSynthetic[i]).size == 64 + i);
    }
}

TEST_CASE("GXM bank format: lookup returns null for an absent key") {
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11));
    writer.add(fragment_key(2), gxp(0x22));
    const auto bytes = writer.finish();
    std::string why;
    const auto bank = BankView::open(view(bytes), test_identity(), why);
    REQUIRE_MESSAGE(bank.has_value(), why);
    CHECK(bank->find(vertex_key(99)) == nullptr);
    CHECK(bank->find(fragment_key(99)) == nullptr);
    // A vertex key never finds a fragment entry or the reverse, whatever the words.
    auto strict_vs_bounded = vertex_key(1);
    strict_vs_bounded.lowering = Lowering::Bounded;
    CHECK(bank->find(strict_vs_bounded) == nullptr);
    auto points = vertex_key(1);
    points.points = true;
    CHECK(bank->find(points) == nullptr);
    auto stage = fragment_key(2);
    stage.family = Family::Stage;
    CHECK(bank->find(stage) == nullptr);
    // An empty bank (only the synthetic programs) opens and finds nothing.
    const auto empty_bytes = writer_with_synthetics().finish();
    const auto empty = BankView::open(view(empty_bytes), test_identity(), why);
    REQUIRE_MESSAGE(empty.has_value(), why);
    CHECK(empty->entry_count() == 0);
    CHECK(empty->find(vertex_key(1)) == nullptr);
}

TEST_CASE("GXM bank format: every entry of a large bank is found and nothing else is") {
    auto writer = writer_with_synthetics();
    for (uint32_t i = 0; i < 300; ++i) {
        writer.add(vertex_key(i), gxp(uint8_t(i), 64 + i % 7));
        writer.add(fragment_key(i), gxp(uint8_t(i + 1), 64));
    }
    const auto bytes = writer.finish();
    std::string why;
    const auto bank = BankView::open(view(bytes), test_identity(), why);
    REQUIRE_MESSAGE(bank.has_value(), why);
    CHECK(bank->entry_count() == 600);
    for (uint32_t i = 0; i < 300; ++i) {
        const auto vertex = bank->lookup(vertex_key(i));
        REQUIRE(vertex.gxp != nullptr);
        CHECK(vertex.gxp[0] == uint8_t(i));
        CHECK(vertex.size == 64 + i % 7);
        const uint8_t* fragment = bank->find(fragment_key(i));
        REQUIRE(fragment != nullptr);
        CHECK(fragment[0] == uint8_t(i + 1));
    }
    CHECK(bank->find(vertex_key(300)) == nullptr);
    CHECK(bank->find(fragment_key(300)) == nullptr);
}

TEST_CASE("GXM bank format: a hash collision with unequal keys returns null (full-key equality)") {
    const VertexProgramKey wanted = vertex_key(1);
    const VertexProgramKey impostor = vertex_key(2);
    const uint64_t shared_hash = hash_key(wanted);
    {
        auto writer = writer_with_synthetics();
        // The table claims `wanted`'s hash for a different key's bytes.
        writer.add_raw(shared_hash, encode_key(impostor), gxp(0x33));
        const auto bytes = writer.finish();
        std::string why;
        const auto bank = BankView::open(view(bytes), test_identity(), why);
        REQUIRE_MESSAGE(bank.has_value(), why);
        CHECK(bank->find(wanted) == nullptr);
    }
    {
        // Among entries with one hash, the one whose key bytes match is returned, whichever sorts first.
        auto writer = writer_with_synthetics();
        writer.add_raw(shared_hash, encode_key(impostor), gxp(0x33));
        writer.add_raw(shared_hash, encode_key(wanted), gxp(0x44));
        writer.add_raw(shared_hash, encode_key(vertex_key(3)), gxp(0x55));
        const auto bytes = writer.finish();
        std::string why;
        const auto bank = BankView::open(view(bytes), test_identity(), why);
        REQUIRE_MESSAGE(bank.has_value(), why);
        const uint8_t* found = bank->find(wanted);
        REQUIRE(found != nullptr);
        CHECK(found[0] == 0x44);
    }
    {
        // Keys of different lengths with the same hash: the length is part of the comparison.
        auto longer = wanted;
        longer.xvs.push_back(7);
        auto writer = writer_with_synthetics();
        writer.add_raw(shared_hash, encode_key(longer), gxp(0x66));
        const auto bytes = writer.finish();
        std::string why;
        const auto bank = BankView::open(view(bytes), test_identity(), why);
        REQUIRE_MESSAGE(bank.has_value(), why);
        CHECK(bank->find(wanted) == nullptr);
    }
}

TEST_CASE("GXM bank format: GXP offsets are 16-byte aligned") {
    auto writer = writer_with_synthetics();
    for (uint32_t i = 0; i < 20; ++i) writer.add(vertex_key(i), gxp(uint8_t(i), 65 + i));   // odd sizes
    const auto bytes = writer.finish();
    std::string why;
    const auto bank = BankView::open(view(bytes), test_identity(), why);
    REQUIRE_MESSAGE(bank.has_value(), why);
    for (uint32_t i = 0; i < 20; ++i) {
        const uint8_t* program = bank->find(vertex_key(i));
        REQUIRE(program != nullptr);
        CHECK((program - bytes.data()) % 16 == 0);
    }
    for (const SyntheticProgram program : kAllSynthetic) CHECK((bank->synthetic(program) - bytes.data()) % 16 == 0);

    // A bank whose first entry's GXP offset is off by one is refused, naming the entry and the offset.
    auto corrupt = bytes;
    const size_t first_entry = get_u32(corrupt, 56);
    const size_t gxp_offset_field = first_entry + 8 + 4 + 4;
    const uint32_t good = get_u32(corrupt, gxp_offset_field);
    put_u32(corrupt, gxp_offset_field, good + 1);
    const std::string why_misaligned = refusal(corrupt);
    CHECK(contains(why_misaligned, "16-byte"));
    CHECK(contains(why_misaligned, std::to_string(good + 1)));
    // And so is a synthetic program at an odd offset.
    corrupt = bytes;
    const uint32_t synthetic_offset = get_u32(corrupt, 60);
    put_u32(corrupt, 60, synthetic_offset + 4);
    const std::string why_synthetic = refusal(corrupt);
    CHECK(contains(why_synthetic, "16-byte"));
    CHECK(contains(why_synthetic, "PresentVertex"));
}

TEST_CASE("GXM bank format: header digest mismatch refuses the bank") {
    const auto bytes = writer_with_synthetics().finish();
    CHECK(refusal(bytes).empty());
    auto other = test_identity();
    other.emitter_sha256[5] ^= 1;
    const std::string why = refusal(bytes, other);
    // Both values: the bank's digest and this build's.
    CHECK(contains(why, "digest"));
    CHECK(contains(why, "a0a1a2a3a4a5a6a7"));         // the bank's, as lower-case hex
    CHECK(contains(why, "a0a1a2a3a4a4a6a7"));         // this build's
}

TEST_CASE("GXM bank format: a format mismatch refuses") {
    const auto bytes = writer_with_synthetics().finish();
    auto other = test_identity();
    other.format = 2;
    const std::string why = refusal(bytes, other);
    CHECK(contains(why, "format"));
    CHECK(contains(why, "1"));
    CHECK(contains(why, "2"));
    // A bank written by a different format version is refused whatever its other fields say.
    auto future = writer_with_synthetics([] { auto id = test_identity(); id.format = 7; return id; }()).finish();
    const std::string future_why = refusal(future);
    CHECK(contains(future_why, "7"));
    CHECK(contains(future_why, "1"));
}

TEST_CASE("GXM bank format: a fast-vertex-lowering mismatch refuses") {
    const auto bytes = writer_with_synthetics().finish();
    auto other = test_identity();
    other.fast_vertex_lowering = 1;
    const std::string why = refusal(bytes, other);
    CHECK(contains(why, "fast-vertex-lowering"));
    CHECK(contains(why, "bank 0"));
    CHECK(contains(why, "build 1"));
}

TEST_CASE("GXM bank format: a Cg options mask mismatch refuses") {
    const auto bytes = writer_with_synthetics().finish();
    auto other = test_identity();
    other.cg_options_mask = 0x5;
    const std::string why = refusal(bytes, other);
    CHECK(contains(why, "Cg options"));
    CHECK(contains(why, "bank 0x0"));
    CHECK(contains(why, "build 0x5"));
}

TEST_CASE("GXM bank format: a missing synthetic program refuses") {
    for (const SyntheticProgram missing : kAllSynthetic) {
        BankWriter writer(test_identity());
        for (const SyntheticProgram program : kAllSynthetic)
            if (program != missing) writer.set_synthetic(program, gxp(1));
        writer.add(vertex_key(1), gxp(0x11));
        const std::string why = refusal(writer.finish());
        CHECK(contains(why, "synthetic"));
        CHECK(contains(why, synthetic_name(missing)));
    }
}

TEST_CASE("GXM bank format: a bad magic refuses and names what it found") {
    auto bytes = writer_with_synthetics().finish();
    std::memcpy(bytes.data(), "NOTABANK", 8);
    const std::string why = refusal(bytes);
    CHECK(contains(why, "NOTABANK"));
    CHECK(contains(why, "JSRFGXMB"));
}

TEST_CASE("GXM bank format: a truncated file refuses") {
    auto writer = writer_with_synthetics();
    for (uint32_t i = 0; i < 10; ++i) writer.add(vertex_key(i), gxp(uint8_t(i)));
    const auto bytes = writer.finish();
    REQUIRE(refusal(bytes).empty());
    // One byte short of the size the header promises: the last program is cut off.
    auto cut = bytes;
    cut.pop_back();
    const std::string why = refusal(cut);
    CHECK(contains(why, "truncated"));
    CHECK(contains(why, std::to_string(bytes.size())));
    CHECK(contains(why, std::to_string(bytes.size() - 1)));
    // Inside the key table, inside the header, and empty.
    for (const size_t size : {size_t(140), size_t(60), size_t(1), size_t(0)}) {
        auto stub = std::vector<uint8_t>(bytes.begin(), bytes.begin() + long(size));
        const std::string reason = refusal(stub);
        CHECK(contains(reason, "truncated"));
        CHECK(contains(reason, std::to_string(size)));
    }
    // Trailing bytes after the promised size are refused too: the file is not the one the builder wrote.
    auto padded = bytes;
    padded.push_back(0);
    CHECK(contains(refusal(padded), std::to_string(bytes.size() + 1)));
}

TEST_CASE("GXM bank format: a table or entry outside the file refuses") {
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11));
    const auto bytes = writer.finish();

    auto bad_table = bytes;
    put_u32(bad_table, 56, uint32_t(bytes.size() - 8));
    CHECK(contains(refusal(bad_table), std::to_string(bytes.size() - 8)));

    auto bad_gxp = bytes;
    const size_t first_entry = get_u32(bad_gxp, 56);
    put_u32(bad_gxp, first_entry + 8 + 4 + 4 + 4, 0x7FFFFFF0u);   // gxp_size
    const std::string gxp_why = refusal(bad_gxp);
    CHECK(contains(gxp_why, "entry 0"));
    CHECK(contains(gxp_why, std::to_string(0x7FFFFFF0u)));

    auto bad_key = bytes;
    put_u32(bad_key, first_entry + 8, uint32_t(bytes.size() - 1));   // key_offset
    CHECK(contains(refusal(bad_key), "entry 0"));
}

// A slot sceGxmProgramCheck would read past is refused before libgxm starts (M17-D11): it reads the 0x40-byte header and
// the size the GXP declares at +8 (tools/gxmbank GXP_HEADER_MIN, GXP_SIZE_OFFSET; the file is that size rounded up to 4).
TEST_CASE("GXM bank format: a table GXP too small for its header refuses") {
    for (const size_t size : {size_t(0), size_t(16), size_t(63)}) {
        auto writer = writer_with_synthetics();
        writer.add(vertex_key(1), gxp(0x11, size));
        const std::string why = refusal(writer.finish());
        CHECK(contains(why, "entry 0"));
        CHECK(contains(why, "GXP header"));
        CHECK(contains(why, std::to_string(size)));
    }
}

TEST_CASE("GXM bank format: a table GXP whose size field disagrees with its slot refuses") {
    // The slot is the declared size rounded up to 4: 69 declares 69, 70 and 72 bytes fit it, 68 and 73 do not.
    for (const int64_t declared : {int64_t(0), int64_t(60), int64_t(68), int64_t(73), int64_t(0x7FFFFFF0)}) {
        auto writer = writer_with_synthetics();
        writer.add(vertex_key(1), gxp(0x11, 72, declared));
        const std::string why = refusal(writer.finish());
        CHECK(contains(why, "entry 0"));
        CHECK(contains(why, "size field"));
        CHECK(contains(why, std::to_string(declared)));
    }
    for (const int64_t declared : {int64_t(69), int64_t(70), int64_t(71), int64_t(72)}) {
        auto writer = writer_with_synthetics();
        writer.add(vertex_key(1), gxp(0x11, 72, declared));
        CHECK(refusal(writer.finish()).empty());
    }
}

TEST_CASE("GXM bank format: a synthetic GXP is held to the same header rules") {
    for (const SyntheticProgram broken : kAllSynthetic) {
        for (const int small : {0, 1}) {
            BankWriter writer(test_identity());
            for (const SyntheticProgram program : kAllSynthetic)
                writer.set_synthetic(program, program != broken ? gxp(1) : small ? gxp(1, 63) : gxp(1, 72, 40));
            const std::string why = refusal(writer.finish());
            CHECK(contains(why, synthetic_name(broken)));
            CHECK(contains(why, small ? "GXP header" : "size field"));
        }
    }
}

TEST_CASE("GXM bank format: an unsorted table refuses") {
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11));
    writer.add(vertex_key(2), gxp(0x22));
    auto bytes = writer.finish();
    const size_t table = get_u32(bytes, 56);
    // Swap the two 24-byte entries.
    std::vector<uint8_t> first(bytes.begin() + long(table), bytes.begin() + long(table) + 24);
    std::memcpy(bytes.data() + table, bytes.data() + table + 24, 24);
    std::memcpy(bytes.data() + table + 24, first.data(), 24);
    const std::string why = refusal(bytes);
    CHECK(contains(why, "sorted"));
    CHECK(contains(why, "entry 1"));
}

TEST_CASE("GXM bank format: the build identity of the generated header opens its own bank") {
    const BuildIdentity current = current_build_identity();
    CHECK(current.format == rhi::gxm::m17::identity::kBankFormat);
    CHECK(current.fast_vertex_lowering == rhi::gxm::m17::identity::kFastVertexLowering);
    CHECK(current.cg_options_mask == rhi::gxm::m17::identity::kCgOptionsMask);
    // The digest is the generated header's 64 hex digits, as bytes.
    CHECK(digest_hex(current.emitter_sha256) == std::string(rhi::gxm::m17::identity::kEmitterDigest));
    auto writer = writer_with_synthetics(current);
    writer.add(vertex_key(1), gxp(0x11));
    const auto bytes = writer.finish();
    CHECK(refusal(bytes, current).empty());
    // A bank built for another emitter is refused by this build.
    auto stale = current;
    stale.emitter_sha256[31] ^= 0x80;
    CHECK_FALSE(refusal(writer_with_synthetics(stale).finish(), current).empty());
}

TEST_CASE("GXM bank format: the writer is deterministic whatever order entries arrive in") {
    auto forward = writer_with_synthetics();
    auto backward = writer_with_synthetics();
    for (uint32_t i = 0; i < 40; ++i) forward.add(vertex_key(i), gxp(uint8_t(i)));
    for (uint32_t i = 40; i-- > 0;) backward.add(vertex_key(i), gxp(uint8_t(i)));
    CHECK(forward.finish() == backward.finish());
}

TEST_CASE("GXM bank format: for_each_program visits every table entry and every synthetic program once") {
    // The renderer checks each GXP with sceGxmProgramCheck before sceGxmInitialize (M17-D11); this is the walk it uses.
    auto writer = writer_with_synthetics();
    writer.add(vertex_key(1), gxp(0x11, 65));
    writer.add(fragment_key(2), gxp(0x22, 79));
    const std::vector<uint8_t> bytes = writer.finish();
    std::string why;
    const auto bank = BankView::open(view(bytes), test_identity(), why);
    REQUIRE_MESSAGE(bank.has_value(), why);

    std::vector<std::string> visited;
    std::vector<uint32_t> sizes;
    bank->for_each_program([&](const std::string& what, const BankProgram& program) {
        visited.push_back(what);
        sizes.push_back(program.size);
        CHECK(program.gxp != nullptr);
        CHECK(size_t(program.gxp - bytes.data()) % kBankAlignment == 0);   // 16-byte aligned within the file
    });
    REQUIRE(visited.size() == 2 + kSyntheticProgramCount);
    // The table's two entries (each named by kind and table index), then the synthetic programs in enum order.
    CHECK(contains(visited[0], "entry"));
    CHECK(contains(visited[1], "entry"));
    CHECK(visited[0] != visited[1]);
    for (size_t i = 0; i < kSyntheticProgramCount; ++i)
        CHECK(visited[2 + i] == std::string("synthetic ") + synthetic_name(kAllSynthetic[i]));
    CHECK(sizes[2] == 64);   // PresentVertex's GXP is 64 bytes in writer_with_synthetics
}
