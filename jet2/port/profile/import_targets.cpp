#include "import_targets.h"

namespace jet2::profile {

namespace {

// The 16 bits of an ARM movw or movt: imm4 in bits 16-19, imm12 in bits 0-11.
uint32_t move_value(uint32_t instruction) { return ((instruction >> 4) & 0xF000) | (instruction & 0x0FFF); }

}  // namespace

uint32_t stub_target(const uint32_t words[3]) {
    constexpr uint32_t kMoveMask = 0xFFF0F000;     // condition, opcode and register; the value's bits are open
    constexpr uint32_t kMovwIp = 0xE300C000;       // movw ip, #imm16
    constexpr uint32_t kMovtIp = 0xE340C000;       // movt ip, #imm16
    constexpr uint32_t kBxIp = 0xE12FFF1C;         // bx ip
    if ((words[0] & kMoveMask) != kMovwIp || (words[1] & kMoveMask) != kMovtIp || words[2] != kBxIp) return 0;
    return (move_value(words[1]) << 16) | move_value(words[0]);
}

}  // namespace jet2::profile
