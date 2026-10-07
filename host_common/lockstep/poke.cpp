#include "lockstep/poke.h"

#include <cstdlib>
#include <string>

namespace host::lockstep {
namespace {

constexpr const char* kPokeFormat =
    "--poke needs <address>=<dword>@<frame> or *<pointer>+<offset>=<dword>@<frame>, for example "
    "0x0022E58C=0x12345678@3000";

bool parse_hex32(std::string_view text, uint32_t& value) {
    if (text.size() < 3 || text.size() > 10 || text.substr(0, 2) != "0x") return false;
    const std::string digits(text.substr(2));
    if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
    value = uint32_t(std::strtoul(digits.c_str(), nullptr, 16));
    return true;
}

}  // namespace

std::optional<Poke> parse_poke(std::string_view text, std::string& err) {
    Poke p;
    p.through_pointer = !text.empty() && text[0] == '*';
    if (p.through_pointer) text.remove_prefix(1);
    const size_t eq = text.find('=');
    const size_t at = text.find('@');
    std::string_view target = eq == std::string_view::npos ? text : text.substr(0, eq);
    bool parsed = true;
    if (p.through_pointer) {
        const size_t plus = target.find('+');
        parsed = plus != std::string_view::npos && parse_hex32(target.substr(plus + 1), p.offset);
        target = target.substr(0, plus);
    }
    parsed = parsed && eq != std::string_view::npos && at != std::string_view::npos && eq < at &&
             parse_hex32(target, p.address) && parse_hex32(text.substr(eq + 1, at - eq - 1), p.value);
    const std::string frame(at == std::string_view::npos ? "" : text.substr(at + 1));
    if (!parsed || frame.empty() || frame.find_first_not_of("0123456789") != std::string::npos ||
        std::strtoull(frame.c_str(), nullptr, 10) == 0) {
        err = kPokeFormat;
        return std::nullopt;
    }
    p.frame = std::strtoull(frame.c_str(), nullptr, 10);
    if (p.address % 4 != 0 || p.address < kXbeImageBegin || p.address > kXbeImageEnd - 4) {
        err = "--poke: the address must be 4-byte aligned and inside the mapped XBE (0x00011000-0x00289000)";
        return std::nullopt;
    }
    if (p.offset % 4 != 0) {
        err = "--poke: the offset must be a multiple of 4";
        return std::nullopt;
    }
    return p;
}

}  // namespace host::lockstep
