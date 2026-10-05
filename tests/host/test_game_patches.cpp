// Byte-checked JMP patches for game code (spec M4b-D6), on a buffer standing in for the mapped XBE.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "lockstep/game_patches.h"
#include "patch/x86.h"

using namespace host;

namespace {

constexpr uint32_t kVa = 0x0013B000;
void XCDECL target_function() {}

struct FakeImage {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x1000, 0x90);
    loader::VaSpan span() { return loader::VaSpan{bytes.data(), kVa, uint32_t(bytes.size())}; }
    uint8_t* at(uint32_t va) { return bytes.data() + (va - kVa); }
};

symbols::GamePatchSym row(uint32_t address, const char* name, std::vector<uint8_t> b) {
    return symbols::GamePatchSym{address, name, std::move(b), "test"};
}

}  // namespace

TEST_CASE("apply_game_patches checks the row's bytes, then writes a JMP to the replacement") {
    FakeImage image;
    const std::vector<uint8_t> original = {0xA1, 0xA0, 0xEF, 0x25, 0x00, 0x85, 0xC0};
    std::memcpy(image.at(0x0013B0A0), original.data(), original.size());
    const std::vector<symbols::GamePatchSym> rows = {row(0x0013B0A0, "cri_lock", original)};
    const std::vector<lockstep::GameReplacement> table = {{"cri_lock", reinterpret_cast<const void*>(&target_function)}};
    std::string err;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(lockstep::apply_game_patches(rows, table, image.span(), err, &log), err);
    const uint8_t* site = image.at(0x0013B0A0);
    CHECK(site[0] == patch::kOpJmpRel32);
    int32_t rel = 0;
    std::memcpy(&rel, site + 1, 4);
    CHECK(uint32_t(uintptr_t(site) + 5 + uint32_t(rel)) == uint32_t(uintptr_t(&target_function)));
    CHECK(site[5] == 0x85);   // only the JMP's 5 bytes change
    REQUIRE(log.size() == 1);
    CHECK(log[0].address == 0x0013B0A0);
    CHECK(log[0].original == std::vector<uint8_t>(original.begin(), original.begin() + 5));
    // A second application finds E9 where the row says A1, and refuses.
    CHECK_FALSE(lockstep::apply_game_patches(rows, table, image.span(), err));
    CHECK(err.find("cri_lock") != std::string::npos);
    CHECK(err.find("expected A1A0EF250085C0") != std::string::npos);
}

TEST_CASE("apply_game_patches refuses a replacement without a row, and a row without a replacement") {
    FakeImage image;
    std::string err;
    const std::vector<lockstep::GameReplacement> table = {{"cri_lock", reinterpret_cast<const void*>(&target_function)}};
    CHECK_FALSE(lockstep::apply_game_patches({}, table, image.span(), err));
    CHECK(err == "symbols/game_patches.csv has no row named cri_lock");
    const std::vector<symbols::GamePatchSym> rows = {row(0x0013B0A0, "cri_lock", {0x90, 0x90, 0x90, 0x90, 0x90}),
                                                     row(0x0013B0E0, "cri_unlock", {0x90, 0x90, 0x90, 0x90, 0x90})};
    CHECK_FALSE(lockstep::apply_game_patches(rows, table, image.span(), err));
    CHECK(err == "symbols/game_patches.csv row cri_unlock has no replacement");
}
