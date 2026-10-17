#include "bank_format.h"

#include <algorithm>
#include <cstring>

#include "gxm_build_identity.h"

// Every target the bank is read on (x86, x86-64, AArch64, ARMv7 on the Vita) is little-endian, and the structs are read
// by memcpy of their bytes, so the file layout is the structs' layout.
static_assert(sizeof(char) == 1, "the bank header holds raw bytes");

namespace rhi::gxm::m17 {
namespace {

std::string number(uint64_t value) { return std::to_string(value); }

std::string hex_value(uint32_t value) {
    static const char digits[] = "0123456789abcdef";
    std::string text = "0x";
    bool started = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const unsigned digit = (value >> shift) & 15u;
        if (digit != 0 || started || shift == 0) { text += digits[digit]; started = true; }
    }
    return text;
}

// The magic as text, with anything unprintable shown as '?', for the refusal message.
std::string printable(const char* bytes, size_t size) {
    std::string text;
    for (size_t i = 0; i < size; ++i) text += (bytes[i] >= 0x20 && bytes[i] < 0x7F) ? bytes[i] : '?';
    return text;
}

bool range_inside(uint64_t offset, uint64_t size, uint64_t file_size) { return offset <= file_size && size <= file_size - offset; }

// Why the GXP at `gxp` (a slot of `size` bytes inside the file) must not reach sceGxmProgramCheck, or an empty string.
// The check reads the 0x40-byte header and the program's declared size (bank_format.h kGxpHeaderBytes), so a slot
// shorter than the header, or one that cannot hold the declared size, would make libgxm read past it. The file is the
// declared size rounded up to 4 bytes (tools/gxmbank check_gxp), hence the three bytes of slack.
std::string gxp_problem(const uint8_t* gxp, uint32_t size) {
    if (size < kGxpHeaderBytes)
        return "GXP is " + number(size) + " bytes, smaller than the " + number(kGxpHeaderBytes) + "-byte GXP header";
    uint32_t declared;
    std::memcpy(&declared, gxp + kGxpSizeFieldOffset, sizeof declared);
    if (declared > size || size - declared > 3)
        return "GXP size field " + number(declared) + " disagrees with its " + number(size) +
               "-byte slot (the slot is the size rounded up to 4)";
    return "";
}

uint32_t align_up(uint64_t value) { return uint32_t((value + kBankAlignment - 1) / kBankAlignment * kBankAlignment); }

void append(std::vector<uint8_t>& out, const void* bytes, size_t size) {
    const auto* begin = static_cast<const uint8_t*>(bytes);
    out.insert(out.end(), begin, begin + size);
}

void pad_to_alignment(std::vector<uint8_t>& out) { out.resize(align_up(out.size()), 0); }

// The unsigned lexicographic order of two byte strings, with a shorter prefix first.
bool bytes_less(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
}

}  // namespace

const char* synthetic_name(SyntheticProgram program) {
    switch (program) {
        case SyntheticProgram::PresentVertex: return "PresentVertex";
        case SyntheticProgram::PresentFragment: return "PresentFragment";
        case SyntheticProgram::ClearVertex: return "ClearVertex";
        case SyntheticProgram::ClearFragment: return "ClearFragment";
        case SyntheticProgram::MagentaFragment: return "MagentaFragment";
    }
    return "?";
}

SyntheticSource synthetic_source(SyntheticProgram program) {
    constexpr const char* vertex = "sce_vp_psp2";
    constexpr const char* fragment = "sce_fp_psp2";
    switch (program) {
        case SyntheticProgram::PresentVertex: return {"libs/rhi/src/gxm/m17/shaders/present.vert.cg", vertex};
        case SyntheticProgram::PresentFragment: return {"libs/rhi/src/gxm/m17/shaders/present.frag.cg", fragment};
        case SyntheticProgram::ClearVertex: return {"libs/rhi/src/gxm/m17/shaders/clear.vert.cg", vertex};
        case SyntheticProgram::ClearFragment: return {"libs/rhi/src/gxm/m17/shaders/clear.frag.cg", fragment};
        case SyntheticProgram::MagentaFragment: return {"libs/rhi/src/gxm/m17/shaders/magenta.frag.cg", fragment};
    }
    return {"", ""};
}

std::string digest_hex(const std::array<uint8_t, 32>& digest) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for (const uint8_t byte : digest) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

BuildIdentity current_build_identity() {
    BuildIdentity current;
    // The generated header spells the digest as 64 lower-case hex digits (gxm_build_identity.cmake).
    const char* digest = identity::kEmitterDigest;
    const auto nibble = [](char c) { return uint8_t(c >= 'a' ? c - 'a' + 10 : c - '0'); };
    for (size_t i = 0; i < current.emitter_sha256.size(); ++i)
        current.emitter_sha256[i] = uint8_t(nibble(digest[2 * i]) << 4 | nibble(digest[2 * i + 1]));
    current.format = identity::kBankFormat;
    current.fast_vertex_lowering = identity::kFastVertexLowering;
    current.cg_options_mask = identity::kCgOptionsMask;
    return current;
}

// ---------------------------------------------------------------------------------------------------------------
// Reading.

BankEntry BankView::entry(size_t index) const {
    BankEntry found;
    std::memcpy(&found, bytes_.data + table_offset_ + index * sizeof(BankEntry), sizeof found);
    return found;
}

std::optional<BankView> BankView::open(ByteView bytes, const BuildIdentity& expected, std::string& why) {
    why.clear();
    const auto refuse = [&](const std::string& reason) -> std::optional<BankView> {
        why = reason;
        return std::nullopt;
    };
    if (bytes.size < sizeof(BankHeader))
        return refuse("bank truncated: the file is " + number(bytes.size) + " bytes, shorter than its " +
                      number(sizeof(BankHeader)) + "-byte header");
    BankHeader header;
    std::memcpy(&header, bytes.data, sizeof header);

    if (std::memcmp(header.magic, kBankMagic, sizeof kBankMagic) != 0)
        return refuse("bank magic mismatch: bank '" + printable(header.magic, 8) + "', expected '" +
                      printable(kBankMagic, 8) + "'");
    if (header.format != expected.format)
        return refuse("bank format mismatch: bank " + number(header.format) + ", build " + number(expected.format));
    if (std::memcmp(header.emitter_sha256, expected.emitter_sha256.data(), 32) != 0) {
        std::array<uint8_t, 32> in_bank;
        std::memcpy(in_bank.data(), header.emitter_sha256, 32);
        return refuse("bank emitter digest mismatch: bank " + digest_hex(in_bank) + ", build " +
                      digest_hex(expected.emitter_sha256));
    }
    if (header.fast_vertex_lowering != expected.fast_vertex_lowering)
        return refuse("bank fast-vertex-lowering mismatch: bank " + number(header.fast_vertex_lowering) + ", build " +
                      number(expected.fast_vertex_lowering));
    if (header.cg_options_mask != expected.cg_options_mask)
        return refuse("bank Cg options mask mismatch: bank " + hex_value(header.cg_options_mask) + ", build " +
                      hex_value(expected.cg_options_mask));
    if (header.file_size != bytes.size)
        return refuse(std::string("bank truncated or padded: the header says ") + number(header.file_size) +
                      " bytes, the file is " + number(bytes.size) + (header.file_size > bytes.size ?
                      " (truncated)" : " (trailing bytes)"));

    const uint64_t file_size = bytes.size;
    const uint64_t table_bytes = uint64_t(header.entry_count) * sizeof(BankEntry);
    if (!range_inside(header.table_offset, table_bytes, file_size))
        return refuse("bank key table at offset " + number(header.table_offset) + " with " +
                      number(header.entry_count) + " entries lies outside the " + number(file_size) + "-byte file");

    BankView view;
    view.bytes_ = bytes;
    view.entry_count_ = header.entry_count;
    view.table_offset_ = header.table_offset;
    uint64_t previous_hash = 0;
    for (size_t i = 0; i < view.entry_count_; ++i) {
        const BankEntry entry = view.entry(i);
        const std::string name = "bank entry " + number(i);
        if (i > 0 && entry.hash < previous_hash)
            return refuse("bank key table is not sorted by hash at entry " + number(i) + " (hash " +
                          number(entry.hash) + " follows " + number(previous_hash) + ")");
        previous_hash = entry.hash;
        if (!range_inside(entry.key_offset, entry.key_size, file_size))
            return refuse(name + " key range [" + number(entry.key_offset) + ", +" + number(entry.key_size) +
                          ") lies outside the " + number(file_size) + "-byte file");
        if (entry.gxp_offset % kBankAlignment != 0)
            return refuse(name + " GXP offset " + number(entry.gxp_offset) + " is not 16-byte aligned");
        if (!range_inside(entry.gxp_offset, entry.gxp_size, file_size))
            return refuse(name + " GXP range [" + number(entry.gxp_offset) + ", +" + number(entry.gxp_size) +
                          ") lies outside the " + number(file_size) + "-byte file");
        const std::string problem = gxp_problem(bytes.data + entry.gxp_offset, entry.gxp_size);
        if (!problem.empty()) return refuse(name + " " + problem);
    }
    for (size_t i = 0; i < kSyntheticProgramCount; ++i) {
        const SyntheticProgram program = SyntheticProgram(i);
        const BankProgramSlot slot = header.synthetic[i];
        const std::string name = std::string("bank synthetic program ") + synthetic_name(program);
        if (slot.offset == 0 || slot.size == 0)
            return refuse(name + " is missing (offset " + number(slot.offset) + ", size " + number(slot.size) + ")");
        if (slot.offset % kBankAlignment != 0)
            return refuse(name + " offset " + number(slot.offset) + " is not 16-byte aligned");
        if (!range_inside(slot.offset, slot.size, file_size))
            return refuse(name + " range [" + number(slot.offset) + ", +" + number(slot.size) +
                          ") lies outside the " + number(file_size) + "-byte file");
        const std::string problem = gxp_problem(bytes.data + slot.offset, slot.size);
        if (!problem.empty()) return refuse(name + " " + problem);
        view.synthetic_[i] = {bytes.data + slot.offset, slot.size};
    }
    return view;
}

BankProgram BankView::lookup_bytes(const std::vector<uint8_t>& key_bytes) const {
    const uint64_t hash = hash_bytes(key_bytes);
    // The first entry whose hash is not below the key's, then every entry of that hash.
    size_t low = 0, high = entry_count_;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (entry(middle).hash < hash) low = middle + 1;
        else high = middle;
    }
    for (size_t i = low; i < entry_count_; ++i) {
        const BankEntry candidate = entry(i);
        if (candidate.hash != hash) break;
        // Full-key equality: the stored key bytes, not just their hash.
        if (candidate.key_size == key_bytes.size() &&
            std::memcmp(bytes_.data + candidate.key_offset, key_bytes.data(), key_bytes.size()) == 0)
            return {bytes_.data + candidate.gxp_offset, candidate.gxp_size};
    }
    return {};
}

BankProgram BankView::lookup(const VertexProgramKey& key) const { return lookup_bytes(encode_key(key)); }
BankProgram BankView::lookup(const FragmentProgramKey& key) const { return lookup_bytes(encode_key(key)); }

BankProgram BankView::synthetic_program(SyntheticProgram program) const { return synthetic_[size_t(program)]; }

void BankView::for_each_program(const std::function<void(const std::string&, const BankProgram&)>& visit) const {
    for (size_t i = 0; i < entry_count_; ++i) {
        const BankEntry e = entry(i);
        visit("entry " + std::to_string(i), BankProgram{bytes_.data + e.gxp_offset, e.gxp_size});
    }
    for (size_t i = 0; i < kSyntheticProgramCount; ++i)
        visit(std::string("synthetic ") + synthetic_name(SyntheticProgram(i)), synthetic_[i]);
}

// ---------------------------------------------------------------------------------------------------------------
// Writing.

void BankWriter::add(const VertexProgramKey& key, std::vector<uint8_t> gxp) {
    std::vector<uint8_t> key_bytes = encode_key(key);
    const uint64_t hash = hash_bytes(key_bytes);   // before the move: argument evaluation order is unspecified
    add_raw(hash, std::move(key_bytes), std::move(gxp));
}

void BankWriter::add(const FragmentProgramKey& key, std::vector<uint8_t> gxp) {
    std::vector<uint8_t> key_bytes = encode_key(key);
    const uint64_t hash = hash_bytes(key_bytes);   // before the move: argument evaluation order is unspecified
    add_raw(hash, std::move(key_bytes), std::move(gxp));
}

void BankWriter::add_raw(uint64_t hash, std::vector<uint8_t> key_bytes, std::vector<uint8_t> gxp) {
    entries_.push_back({hash, std::move(key_bytes), std::move(gxp)});
}

void BankWriter::set_synthetic(SyntheticProgram program, std::vector<uint8_t> gxp) {
    synthetic_[size_t(program)] = std::move(gxp);
}

std::vector<uint8_t> BankWriter::finish() const {
    std::vector<const Entry*> sorted;
    for (const Entry& entry : entries_) sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(), [](const Entry* a, const Entry* b) {
        return a->hash != b->hash ? a->hash < b->hash : bytes_less(a->key, b->key);
    });

    BankHeader header{};
    std::memcpy(header.magic, kBankMagic, sizeof kBankMagic);
    header.format = identity_.format;
    std::memcpy(header.emitter_sha256, identity_.emitter_sha256.data(), 32);
    header.fast_vertex_lowering = identity_.fast_vertex_lowering;
    header.cg_options_mask = identity_.cg_options_mask;
    header.entry_count = uint32_t(sorted.size());
    header.table_offset = sizeof(BankHeader);

    // Lay out the key blob, then the GXPs, and fill the table as the offsets become known.
    std::vector<BankEntry> table(sorted.size());
    uint32_t key_cursor = header.table_offset + uint32_t(sorted.size() * sizeof(BankEntry));
    for (size_t i = 0; i < sorted.size(); ++i) {
        table[i].hash = sorted[i]->hash;
        table[i].key_offset = key_cursor;
        table[i].key_size = uint32_t(sorted[i]->key.size());
        key_cursor += table[i].key_size;
    }
    uint32_t gxp_cursor = align_up(key_cursor);
    for (size_t i = 0; i < sorted.size(); ++i) {
        table[i].gxp_offset = gxp_cursor;
        table[i].gxp_size = uint32_t(sorted[i]->gxp.size());
        gxp_cursor += align_up(table[i].gxp_size);
    }
    for (size_t i = 0; i < kSyntheticProgramCount; ++i) {
        if (synthetic_[i].empty()) continue;   // absent: offset 0, which open() refuses
        header.synthetic[i] = {gxp_cursor, uint32_t(synthetic_[i].size())};
        gxp_cursor += align_up(uint32_t(synthetic_[i].size()));
    }
    header.file_size = gxp_cursor;

    std::vector<uint8_t> out;
    out.reserve(gxp_cursor);
    append(out, &header, sizeof header);
    append(out, table.data(), table.size() * sizeof(BankEntry));
    for (const Entry* entry : sorted) append(out, entry->key.data(), entry->key.size());
    pad_to_alignment(out);
    for (const Entry* entry : sorted) {
        append(out, entry->gxp.data(), entry->gxp.size());
        pad_to_alignment(out);
    }
    for (const auto& program : synthetic_) {
        if (program.empty()) continue;
        append(out, program.data(), program.size());
        pad_to_alignment(out);
    }
    return out;
}

}  // namespace rhi::gxm::m17
