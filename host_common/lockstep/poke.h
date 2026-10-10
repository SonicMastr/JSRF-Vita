#pragma once
// --poke <addr>=<dword>@<frame> (spec M4b-D11): writes one guest dword just before that frame's hash, a planted
// divergence for exit criterion 3. The second form, *<pointer>+<offset>=<dword>@<frame> (spec M8), writes behind a
// pointer the XBE holds, read at that frame: the game object's variables live in the heap, at an address only the
// pointer at 0x0022FCE0 knows.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace host::lockstep {

// The mapped XBE (host/reserve.asm's reservation, survey §1.1): the only memory --poke may write.
constexpr uint32_t kXbeImageBegin = 0x00011000;
constexpr uint32_t kXbeImageEnd = 0x00289000;

struct Poke {
    uint32_t address = 0;          // the dword to write, or with through_pointer the pointer's own address
    uint32_t value = 0;
    uint64_t frame = 0;            // from 1, as frames are numbered
    uint32_t offset = 0;           // with through_pointer: added to the pointer
    bool through_pointer = false;
};

// Address, offset and value are hex with "0x"; the frame is decimal. The address (the pointer's, in the second form)
// must be 4-byte aligned and inside the mapped XBE, and an offset a multiple of 4. err says what is wrong.
std::optional<Poke> parse_poke(std::string_view text, std::string& err);

}  // namespace host::lockstep
