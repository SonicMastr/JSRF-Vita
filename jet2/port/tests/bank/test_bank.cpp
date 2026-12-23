// gxm/bank.h: the loader over a bank image, and the lookup log.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bank.h"
#include "bank_image.h"
#include "doctest.h"

using namespace jet2::gxm;
using bank_image::Image;
using bank_image::Program;

namespace {

Program vertex_program(uint64_t hash, uint16_t mask, std::vector<uint8_t> attributes) {
    Program program;
    program.hash = hash;
    program.mask = mask;
    program.attributes = std::move(attributes);
    program.buffer_bytes = 1952;
    program.tag = 0x10;
    return program;
}

Program pixel_program(uint64_t hash, uint8_t variant, uint8_t samplers, uint8_t tag) {
    Program program;
    program.hash = hash;
    program.stage = 1;
    program.variant = variant;
    program.samplers = samplers;
    program.tag = tag;
    return program;
}

std::vector<Program> three_programs() {
    return {vertex_program(0xAAAA000000000001u, 0x020B, {0, 3, 9}), pixel_program(0x5000u, 0, 0x5, 0x20),
            pixel_program(0x5000u, 1, 0x5, 0x21)};
}

// Opens the image after `damage` has changed it.
template <typename Damage>
bool opens_after(Damage damage) {
    Image image(three_programs());
    damage(image.data());
    Bank bank;
    bool opened = bank.open(image.data(), image.size());
    if (!opened) CHECK(bank.size() == 0);
    return opened;
}

// A bank file read into memory, 16-byte aligned.
struct Loaded {
    explicit Loaded(const std::string& path) {
        std::ifstream file(path, std::ios::binary);
        std::string bytes(std::istreambuf_iterator<char>(file), {});
        storage.resize(bytes.size() + 16);
        data = storage.data() + (16 - reinterpret_cast<uintptr_t>(storage.data()) % 16) % 16;
        std::memcpy(data, bytes.data(), bytes.size());
        size = bytes.size();
    }
    std::vector<uint8_t> storage;
    uint8_t* data = nullptr;
    size_t size = 0;
};

struct Collected : MissWriter {
    std::string bytes;
    int appends_left = 1000000;
    bool append(const void* data, size_t size) override {
        if (appends_left-- <= 0) return false;
        bytes.append(static_cast<const char*>(data), size);
        return true;
    }
};

}  // namespace

TEST_CASE("fnv1a64 is the hash the bank builder takes of a source") {
    CHECK(fnv1a64("") == 0xCBF29CE484222325u);
    CHECK(fnv1a64("a") == 0xAF63DC4C8601EC8Cu);
}

TEST_CASE("the stride and the offsets follow the mask, whatever the program kept") {
    CHECK(vertex_stride(0) == 0);
    CHECK(vertex_stride(0x020B) == 64);
    CHECK(attribute_offset(0x020B, 0) == 0);
    CHECK(attribute_offset(0x020B, 1) == 16);
    CHECK(attribute_offset(0x020B, 3) == 32);
    CHECK(attribute_offset(0x020B, 9) == 48);
}

TEST_CASE("a bank answers by hash, stage, variant and mask") {
    Image image(three_programs());
    Bank bank;
    REQUIRE_MESSAGE(bank.open(image.data(), image.size()), std::string(bank.error()));
    CHECK(bank.size() == 13);

    int32_t found = bank.find(0xAAAA000000000001u, ShaderStage::kVertex, ShaderVariant::kFull, 0x020B);
    REQUIRE(found >= 0);
    BankProgram program = bank.at(static_cast<uint32_t>(found));
    CHECK(program.gxp[0x20] == 0x10);
    CHECK(program.gxp_size == 0x50);
    CHECK(reinterpret_cast<uintptr_t>(program.gxp) % 16 == 0);
    CHECK(program.buffer_bytes == 1952);
    CHECK(program.stride == 48 + 16);
    REQUIRE(program.attribute_count == 3);
    CHECK(program.attribute(2).attribute == 9);
    CHECK(program.attribute(2).reg == 8);
    CHECK(program.attribute(2).offset == 48);

    int32_t full = bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kFull, 0);
    int32_t plain = bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlur, 0);
    REQUIRE(full >= 0);
    REQUIRE(plain >= 0);
    CHECK(bank.at(static_cast<uint32_t>(full)).gxp[0x20] == 0x20);
    CHECK(bank.at(static_cast<uint32_t>(plain)).gxp[0x20] == 0x21);
    CHECK(bank.at(static_cast<uint32_t>(plain)).samplers == 0x5);

    CHECK(bank.find(0x5000u, ShaderStage::kVertex, ShaderVariant::kFull, 0) < 0);
    CHECK(bank.find(0x5001u, ShaderStage::kPixel, ShaderVariant::kFull, 0) < 0);
    CHECK(bank.find(0xAAAA000000000001u, ShaderStage::kVertex, ShaderVariant::kFull, 0x000B) < 0);
    CHECK(bank.find(~uint64_t{0}, ShaderStage::kPixel, ShaderVariant::kFull, 0) < 0);
}

TEST_CASE("a bank holds the variants without the texture scale, and no variant past them") {
    std::vector<Program> programs = three_programs();
    programs.push_back(pixel_program(0x5000u, 5, 0x5, 0x22));
    programs.push_back(pixel_program(0x5000u, 6, 0x5, 0x23));
    Image image(programs);
    Bank bank;
    REQUIRE_MESSAGE(bank.open(image.data(), image.size()), std::string(bank.error()));
    CHECK(bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlurNoScale, 0) >= 0);
    CHECK(bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlurNoTestNoScale, 0) >= 0);
    programs.push_back(pixel_program(0x5000u, 7, 0x5, 0x24));
    Image too_far(programs);
    Bank refused;
    CHECK_FALSE(refused.open(too_far.data(), too_far.size()));
}

TEST_CASE("a damaged bank is refused as a whole") {
    CHECK(opens_after([](uint8_t*) {}));
    CHECK_FALSE(opens_after([](uint8_t* image) { image[0] = 'X'; }));
    CHECK_FALSE(opens_after([](uint8_t* image) { image[8] = 2; }));                        // another format
    CHECK_FALSE(opens_after([](uint8_t* image) { image[12] += 1; }));                      // another size
    CHECK_FALSE(opens_after([](uint8_t* image) { image[19] = 0x10; }));                    // too many entries
    CHECK_FALSE(opens_after([](uint8_t* image) { image[27] = 0x10; }));                    // reflection outside
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(0) + 8] = 7; }));      // stage
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(0) + 12] += 4; }));    // program misaligned
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(0) + 15] = 0x10; }));  // program outside
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(0) + 16] = 0x20; }));  // smaller than a header
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(1)] = 0; }));          // order
    CHECK_FALSE(opens_after([](uint8_t* image) { image[Image::entry(0) + 30] += 16; }));   // stride
    CHECK_FALSE(opens_after([](uint8_t* image) {                                           // not a GXP
        uint32_t offset;
        std::memcpy(&offset, image + Image::entry(0) + 12, 4);
        image[offset] = 'Q';
    }));
    CHECK_FALSE(opens_after([](uint8_t* image) {                                           // GXP larger than its slot
        uint32_t offset;
        std::memcpy(&offset, image + Image::entry(0) + 12, 4);
        image[offset + 8] = 0x51;
    }));
    CHECK_FALSE(opens_after([](uint8_t* image) {                                           // attribute offset
        uint32_t run;
        std::memcpy(&run, image + Image::entry(0) + 20, 4);
        image[run + 2] = 16;
    }));
}

TEST_CASE("a cut or misplaced image is refused") {
    Image image(three_programs());
    Bank bank;
    CHECK_FALSE(bank.open(nullptr, 0));
    CHECK_FALSE(bank.open(image.data(), 40));
    CHECK_FALSE(bank.open(image.data(), image.size() - 1));
    CHECK_FALSE(bank.open(image.data() + 4, image.size() - 4));
    CHECK(std::string(bank.error()) != "");
}

TEST_CASE("a bank without its fallbacks is refused") {
    Image image(three_programs(), false);
    Bank bank;
    CHECK_FALSE(bank.open(image.data(), image.size()));
    CHECK(std::string(bank.error()).find("fallback") != std::string::npos);
}

TEST_CASE("the log counts every lookup and records a missed source once") {
    Collected collected;
    LookupLog log(&collected);
    log.hit();
    log.hit();
    log.miss(ShaderStage::kVertex, 0x0209, 0x0123456789ABCDEFu, "float4 x;\n");
    log.miss(ShaderStage::kVertex, 0x0209, 0x0123456789ABCDEFu, "float4 x;\n");
    log.miss(ShaderStage::kPixel, 0, 0xFFu, "y");
    CHECK(log.hits() == 2);
    CHECK(log.misses() == 3);
    CHECK(log.recorded() == 2);
    CHECK(log.dropped() == 0);
    // The form build_bank.py parse_miss_file reads.
    CHECK(collected.bytes ==
          "miss vertex 0209 0123456789abcdef 10\nfloat4 x;\n\n"
          "miss pixel 0000 00000000000000ff 1\ny\n");
}

TEST_CASE("the miss file is bounded in records and in bytes") {
    Collected collected;
    LookupLog by_count(&collected);
    for (uint32_t i = 0; i < LookupLog::kMaximumRecords + 10; ++i) by_count.miss(ShaderStage::kPixel, 0, i, "s");
    CHECK(by_count.recorded() == LookupLog::kMaximumRecords);
    CHECK(by_count.dropped() == 10);

    Collected small;
    LookupLog by_size(&small, 100);
    by_size.miss(ShaderStage::kPixel, 0, 1, std::string(200, 'a'));   // does not fit
    by_size.miss(ShaderStage::kPixel, 0, 2, "b");                     // does
    CHECK(by_size.recorded() == 1);
    CHECK(by_size.dropped() == 1);
    CHECK(small.bytes.size() <= 100);
}

TEST_CASE("nothing is written after a failed write, so that only the last record can be cut") {
    Collected collected;
    collected.appends_left = 4;   // one record and the header of the second
    LookupLog log(&collected);
    log.miss(ShaderStage::kPixel, 0, 1, "a");
    log.miss(ShaderStage::kPixel, 0, 2, "b");
    size_t size = collected.bytes.size();
    collected.appends_left = 100;
    log.miss(ShaderStage::kPixel, 0, 3, "c");
    CHECK(collected.bytes.size() == size);
    CHECK(log.recorded() == 1);
    CHECK(log.dropped() == 2);
}

TEST_CASE("a log without a writer still counts") {
    LookupLog log(nullptr);
    log.miss(ShaderStage::kPixel, 0, 1, "a");
    CHECK(log.misses() == 1);
    CHECK(log.dropped() == 1);
}

TEST_CASE("the file writer appends") {
    const char* folder = std::getenv("JET2_TEST_FOLDER");
    REQUIRE(folder != nullptr);
    std::string path = std::string(folder) + "/misses.bin";
    std::remove(path.c_str());
    FileMissWriter writer(path);
    CHECK(writer.append("ab", 2));
    CHECK(writer.append("cd", 2));
    std::ifstream file(path, std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(file), {}) == "abcd");
    CHECK_FALSE(FileMissWriter(std::string(folder) + "/no/such/folder").append("a", 1));
}

TEST_CASE("the loader reads what tools/jet2shaders/build_bank.py packs") {
    const char* path = std::getenv("JET2_PACKED_BANK");
    REQUIRE(path != nullptr);
    Loaded loaded(path);
    Bank bank;
    REQUIRE_MESSAGE(bank.open(loaded.data, loaded.size), std::string(bank.error()));
    CHECK(bank.size() == 12);
    int32_t vertex = bank.find(0xFEDCBA9876543210u, ShaderStage::kVertex, ShaderVariant::kFull, 0x020B);
    REQUIRE(vertex >= 0);
    BankProgram program = bank.at(static_cast<uint32_t>(vertex));
    CHECK(program.gxp[12] == 0x10);
    CHECK(program.gxp_size == 0x54);   // padded to a word
    CHECK(program.buffer_bytes == 64);
    CHECK(program.flags == kProgramWritesDepth);
    REQUIRE(program.attribute_count == 3);
    CHECK(program.attribute(1).attribute == 3);
    CHECK(program.attribute(1).reg == 4);
    CHECK(program.attribute(1).offset == 32);
    int32_t pixel = bank.find(0x5000u, ShaderStage::kPixel, ShaderVariant::kNoBlur, 0);
    REQUIRE(pixel >= 0);
    CHECK(bank.at(static_cast<uint32_t>(pixel)).samplers == 0x5);
    CHECK(bank.at(static_cast<uint32_t>(pixel)).cubes == 0x4);
}

// Opt-in, with a bank built from the real sources (outside the repository): every source of the folder must be found.
TEST_CASE("every source of JET2_HLSL is in the bank JET2_REAL_BANK") {
    const char* bank_path = std::getenv("JET2_REAL_BANK");
    const char* folder = std::getenv("JET2_HLSL");
    if (bank_path == nullptr || folder == nullptr) return;
    Loaded loaded(bank_path);
    Bank bank;
    REQUIRE_MESSAGE(bank.open(loaded.data, loaded.size), std::string(bank.error()));

    // index.txt: "<file> <family> <attribute mask in hex>" per line (tools/jet2shaders/generate.py).
    std::ifstream index(std::string(folder) + "/index.txt");
    std::string name, family, mask;
    unsigned checked = 0, missing = 0;
    while (index >> name >> family >> mask) {
        std::ifstream source_file(std::string(folder) + "/" + name, std::ios::binary);
        std::string source(std::istreambuf_iterator<char>(source_file), {});
        REQUIRE(!source.empty());
        ShaderStage stage = source.find(": SV_Target") == std::string::npos ? ShaderStage::kVertex : ShaderStage::kPixel;
        uint16_t attributes = static_cast<uint16_t>(std::strtoul(mask.c_str(), nullptr, 16));
        if (bank.find(fnv1a64(source), stage, ShaderVariant::kFull, attributes) < 0) ++missing;
        ++checked;
    }
    MESSAGE(checked << " sources, " << bank.size() << " entries");
    CHECK(checked > 0);
    CHECK(missing == 0);
}
