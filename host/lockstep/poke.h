#pragma once
// --poke <addr>=<dword>@<frame> (spec M4b-D11): writes one guest dword just before that frame's hash, a planted
// divergence for exit criterion 3.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace host::lockstep {

// The mapped XBE (host/reserve.asm's reservation, survey §1.1): the only memory --poke may write.
constexpr uint32_t kXbeImageBegin = 0x00011000;
constexpr uint32_t kXbeImageEnd = 0x00289000;

struct Poke {
    uint32_t address = 0;
    uint32_t value = 0;
    uint64_t frame = 0;   // from 1, as frames are numbered
};

// Address and value are hex with "0x"; the frame is decimal. err says what is wrong.
std::optional<Poke> parse_poke(std::string_view text, std::string& err);

}  // namespace host::lockstep
