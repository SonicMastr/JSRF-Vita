#include "bank.h"

#include <cstdio>
#include <cstring>
#include <tuple>

namespace jet2::gxm {
namespace {

// The file's records, read with memcpy: the fields are at their natural alignment, so the structs have no padding.
struct Header {
    char magic[8];
    uint32_t format, file_size, entry_count, table_offset, reflection_offset, reflection_size;
    uint8_t compiler_sha256[32];
};

struct Entry {
    uint64_t hash;
    uint8_t stage, variant;
    uint16_t attribute_mask;
    uint32_t program_offset, program_size, attributes_offset;
    uint16_t buffer_bytes;
    uint8_t samplers, cubes, attribute_count, flags;
    uint16_t stride_or_outputs;   // format 1: the vertex stride; format 2: the outputs word
};

struct Attribute {
    uint8_t attribute, reg;
    uint16_t offset;
};

static_assert(sizeof(Header) == 64 && sizeof(Entry) == 32 && sizeof(Attribute) == 4, "the records are the file format");

constexpr uint32_t kStrideFormat = 1, kOutputsFormat = 2;
// A GXP starts with "GXP\0", a version and its own size in bytes at offset 8; its header alone is 0x40 bytes.
constexpr uint32_t kGxpHeaderBytes = 0x40;
constexpr uint32_t kGxpSizeOffset = 8;

template <typename Record>
Record read(const uint8_t* at) {
    Record record;
    std::memcpy(&record, at, sizeof record);
    return record;
}

uint16_t outputs_of(const Entry& entry, uint32_t format) {
    return format == kStrideFormat ? kAllOutputs : entry.stride_or_outputs;
}

// What the table is sorted and searched by. Only a variant 7 entry is told from another by its outputs word; every
// other entry is the one for its four parts, and its word says what its program reads or writes.
auto key(uint64_t hash, uint8_t stage, uint8_t variant, uint16_t mask, uint16_t outputs) {
    if (variant != static_cast<uint8_t>(ShaderVariant::kOutputs)) outputs = 0;
    return std::make_tuple(hash, stage, variant, mask, outputs);
}
auto key(const Entry& entry, uint32_t format) {
    return key(entry.hash, entry.stage, entry.variant, entry.attribute_mask, outputs_of(entry, format));
}

bool inside(uint64_t offset, uint64_t bytes, uint64_t size) { return offset <= size && bytes <= size - offset; }

const char* check_entry(const uint8_t* image, const Header& header, const Entry& entry) {
    const ShaderVariant last =
        header.format == kStrideFormat ? ShaderVariant::kNoBlurNoTestNoScale : ShaderVariant::kOutputs;
    if (entry.stage > 1 || entry.variant > static_cast<uint8_t>(last)) return "an entry has an unknown stage or variant";
    if (entry.program_offset % kProgramAlignment != 0) return "a program is not 16-byte aligned";
    if (!inside(entry.program_offset, entry.program_size, header.file_size)) return "a program is outside the file";
    if (entry.program_size < kGxpHeaderBytes) return "a program is smaller than a GXP header";
    const uint8_t* program = image + entry.program_offset;
    if (std::memcmp(program, "GXP\0", 4) != 0) return "a program is not a GXP";
    uint32_t stated = read<uint32_t>(program + kGxpSizeOffset);
    if (stated > entry.program_size || ((stated + 3u) & ~3u) > entry.program_size) return "a GXP is larger than its slot";

    if (entry.attribute_count > kMaximumAttributes) return "an entry has too many attributes";
    uint64_t run = uint64_t{entry.attribute_count} * sizeof(Attribute);
    if (entry.attributes_offset < header.reflection_offset ||
        !inside(entry.attributes_offset, run, uint64_t{header.reflection_offset} + header.reflection_size))
        return "attributes are outside the reflection area";
    if (header.format == kStrideFormat && entry.stride_or_outputs != vertex_stride(entry.attribute_mask))
        return "a stride does not match its mask";
    if (header.format == kOutputsFormat && (entry.stride_or_outputs & ~kAllOutputs) != 0)
        return "an outputs word has bits that mean nothing";
    int previous = -1;
    for (uint32_t i = 0; i < entry.attribute_count; ++i) {
        Attribute attribute = read<Attribute>(image + entry.attributes_offset + i * sizeof(Attribute));
        if (attribute.attribute >= kMaximumAttributes || attribute.attribute <= previous)
            return "attributes are out of order or out of range";
        if (!(entry.attribute_mask >> attribute.attribute & 1)) return "an attribute is outside its mask";
        if (attribute.offset != attribute_offset(entry.attribute_mask, attribute.attribute))
            return "an attribute offset does not match its mask";
        previous = attribute.attribute;
    }
    return nullptr;
}

}  // namespace

uint16_t fallback_vertex_mask(uint64_t number) {
    uint16_t mask = kFallbackPositionMask;
    if (number & kFallbackHasColour) mask |= kFallbackColourMask;
    if (number & kFallbackHasTexcoord) mask |= kFallbackTexcoordMask;
    return mask;
}

uint64_t fnv1a64(std::string_view bytes) {
    uint64_t hash = 0xCBF29CE484222325u;
    for (char byte : bytes) {
        hash ^= static_cast<uint8_t>(byte);
        hash *= 0x100000001B3u;
    }
    return hash;
}

uint32_t vertex_stride(uint16_t mask) {
    uint32_t inputs = 0;
    for (uint32_t rest = mask; rest != 0; rest &= rest - 1) ++inputs;
    return inputs * kVertexVectorBytes;
}

uint32_t attribute_offset(uint16_t mask, unsigned attribute) {
    return vertex_stride(static_cast<uint16_t>(mask & ((1u << attribute) - 1)));
}

BankAttribute BankProgram::attribute(unsigned index) const {
    Attribute record = read<Attribute>(attributes + index * sizeof(Attribute));
    return BankAttribute{record.attribute, record.reg, record.offset};
}

bool Bank::fail(const char* why) {
    image_ = table_ = nullptr;
    count_ = format_ = 0;
    error_ = why;
    return false;
}

bool Bank::open(const void* data, size_t size) {
    const uint8_t* image = static_cast<const uint8_t*>(data);
    if (image == nullptr || reinterpret_cast<uintptr_t>(image) % kProgramAlignment != 0)
        return fail("the image is not 16-byte aligned");
    if (size < sizeof(Header)) return fail("shorter than a header");
    Header header = read<Header>(image);
    if (std::memcmp(header.magic, "JET2GXMB", sizeof header.magic) != 0) return fail("not a bank");
    if (header.format != kStrideFormat && header.format != kOutputsFormat)
        return fail("another format: build the bank again");
    if (header.file_size != size) return fail("the file is not the size its header says");
    if (!inside(header.table_offset, uint64_t{header.entry_count} * sizeof(Entry), size))
        return fail("the entry table is outside the file");
    if (!inside(header.reflection_offset, header.reflection_size, size))
        return fail("the reflection area is outside the file");

    const uint8_t* table = image + header.table_offset;
    for (uint32_t i = 0; i < header.entry_count; ++i) {
        Entry entry = read<Entry>(table + i * sizeof(Entry));
        if (const char* why = check_entry(image, header, entry)) return fail(why);
        if (i != 0 && !(key(read<Entry>(table + (i - 1) * sizeof(Entry)), header.format) < key(entry, header.format)))
            return fail("the entries are not sorted by key");
    }

    image_ = image;
    table_ = table;
    count_ = header.entry_count;
    format_ = header.format;
    for (uint64_t number = 0; number < kVertexFallbacks; ++number)
        if (find(number, ShaderStage::kVertex, ShaderVariant::kFallback, fallback_vertex_mask(number)) < 0)
            return fail("a vertex fallback is missing");
    if (find(kFallbackPixel, ShaderStage::kPixel, ShaderVariant::kFallback, 0) < 0 ||
        find(kFallbackQuadPixel, ShaderStage::kPixel, ShaderVariant::kFallback, 0) < 0)
        return fail("a pixel fallback is missing");
    error_ = "";
    return true;
}

BankProgram Bank::at(uint32_t index) const {
    Entry entry = read<Entry>(table_ + index * sizeof(Entry));
    BankProgram program;
    program.hash = entry.hash;
    program.stage = static_cast<ShaderStage>(entry.stage);
    program.variant = static_cast<ShaderVariant>(entry.variant);
    program.attribute_mask = entry.attribute_mask;
    program.gxp = image_ + entry.program_offset;
    program.gxp_size = entry.program_size;
    program.buffer_bytes = entry.buffer_bytes;
    program.samplers = entry.samplers;
    program.cubes = entry.cubes;
    program.flags = entry.flags;
    program.stride = static_cast<uint16_t>(vertex_stride(entry.attribute_mask));
    program.outputs = outputs_of(entry, format_);
    program.attribute_count = entry.attribute_count;
    program.attributes = image_ + entry.attributes_offset;
    return program;
}

int32_t Bank::find(uint64_t hash, ShaderStage stage, ShaderVariant variant, uint16_t mask, uint16_t outputs) const {
    auto wanted = key(hash, static_cast<uint8_t>(stage), static_cast<uint8_t>(variant), mask, outputs);
    uint32_t low = 0, high = count_;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        const Entry entry = read<Entry>(table_ + middle * sizeof(Entry));
        auto found = key(entry, format_);
        if (found < wanted)
            low = middle + 1;
        else if (wanted < found)
            high = middle;
        else   // a word asked for is the entry's, where it is no part of the key too
            return outputs == kAllOutputs || outputs == outputs_of(entry, format_) ? static_cast<int32_t>(middle) : -1;
    }
    return -1;
}

bool FileMissWriter::append(const void* data, size_t size) {
    std::FILE* file = std::fopen(path_.c_str(), "ab");
    if (file == nullptr) return false;
    bool written = std::fwrite(data, 1, size, file) == size;
    return std::fclose(file) == 0 && written;
}

void LookupLog::miss(ShaderStage stage, uint16_t mask, uint64_t hash, std::string_view source) {
    misses_.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(mutex_);
    if (!first_seen(Seen{hash, mask, 0, stage, false})) return;

    char header[64];
    int length = std::snprintf(header, sizeof header, "miss %s %04x %016llx %u\n",
                               stage == ShaderStage::kVertex ? "vertex" : "pixel", mask,
                               static_cast<unsigned long long>(hash), static_cast<unsigned>(source.size()));
    write({std::string_view(header, static_cast<size_t>(length)), source, "\n"});
}

void LookupLog::want(uint16_t mask, uint64_t hash, uint16_t outputs) {
    wants_.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(mutex_);
    if (!first_seen(Seen{hash, mask, outputs, ShaderStage::kVertex, true})) return;

    // The line build_bank.py parse_wanted reads (bank.h).
    char line[64];
    int length = std::snprintf(line, sizeof line, "want %04x %016llx %03x\n", mask,
                               static_cast<unsigned long long>(hash), outputs);
    write({std::string_view(line, static_cast<size_t>(length))});
}

bool LookupLog::first_seen(const Seen& key) {
    for (uint32_t i = 0; i < seen_count_; ++i) {
        const Seen& seen = seen_[i];
        if (seen.hash == key.hash && seen.mask == key.mask && seen.outputs == key.outputs &&
            seen.stage == key.stage && seen.wanted == key.wanted)
            return false;
    }
    if (seen_count_ == kMaximumRecords) {
        ++dropped_;
        return false;
    }
    seen_[seen_count_++] = key;
    return true;
}

void LookupLog::write(std::initializer_list<std::string_view> parts) {
    size_t record = 0;
    for (std::string_view part : parts) record += part.size();
    if (writer_ == nullptr || failed_ || record > maximum_bytes_ - written_bytes_) {
        ++dropped_;
        return;
    }
    // A partial record must be the last: build_bank.py drops a cut-off tail and refuses damage in the middle.
    for (std::string_view part : parts) {
        if (!writer_->append(part.data(), part.size())) {
            failed_ = true;
            ++dropped_;
            return;
        }
    }
    written_bytes_ += record;
    ++recorded_;
}

uint32_t LookupLog::recorded() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recorded_;
}

uint32_t LookupLog::dropped() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dropped_;
}

}  // namespace jet2::gxm
