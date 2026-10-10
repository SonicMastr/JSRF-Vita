#include "patch/row_choice.h"

#include <cstring>
#include <sstream>

#include "symbols/csv.h"

namespace host::patch {
namespace {

std::string trim(const std::string& s) {
    const size_t begin = s.find_first_not_of(" \t\r");
    if (begin == std::string::npos) return "";
    return s.substr(begin, s.find_last_not_of(" \t\r") - begin + 1);
}

}  // namespace

std::vector<size_t> default_rows(const std::vector<RowRef>& rows) {
    std::vector<size_t> out;
    for (size_t i = 0; i < rows.size(); ++i)
        if (!rows[i].planted) out.push_back(i);
    return out;
}

std::optional<std::vector<size_t>> choose_rows(const std::string& text, const std::vector<RowRef>& rows,
                                               std::string& err) {
    std::vector<bool> on(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) on[i] = !rows[i].planted;
    std::istringstream in(text);
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line == "-*") {
            on.assign(rows.size(), false);
            continue;
        }
        const bool enable = line[0] != '-';
        const std::string name = enable ? line : line.substr(1);
        bool found = false;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (name != rows[i].name) continue;
            on[i] = enable;
            found = true;
        }
        if (!found) {
            err = "replacements: line " + std::to_string(number) + ": no replacement named " + name;
            return std::nullopt;
        }
    }
    std::vector<size_t> out;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!on[i]) continue;
        for (size_t other : out) {
            if (rows[other].address != rows[i].address) continue;
            err = "replacements: " + rows[i].name + " and " + rows[other].name + " both replace " +
                  symbols::hex8(rows[i].address);
            return std::nullopt;
        }
        out.push_back(i);
    }
    return out;
}

std::vector<uint8_t> parse_hex(const char* text) {
    std::vector<uint8_t> out;
    const size_t n = std::strlen(text);
    if (n % 2 != 0) return {};
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; i += 2) {
        const int hi = digit(text[i]), lo = digit(text[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(uint8_t(hi * 16 + lo));
    }
    return out;
}

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s.push_back(digits[p[i] >> 4]);
        s.push_back(digits[p[i] & 15]);
    }
    return s;
}

}  // namespace host::patch
