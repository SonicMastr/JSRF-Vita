#include "symbols/csv.h"

#include <charconv>
#include <cstdio>

#include "util/file.h"

namespace host::symbols {

int CsvTable::col(std::string_view name) const {
    for (size_t i = 0; i < header.size(); ++i) {
        if (header[i] == name) return int(i);
    }
    return -1;
}

bool parse_csv(std::string_view t, CsvTable& out, std::string& err) {
    out = CsvTable{};
    std::vector<std::vector<std::string>> records;
    std::vector<std::string> rec;
    std::string field;
    bool in_quotes = false;
    size_t line = 1;  // only for error messages
    auto end_field = [&] {
        rec.push_back(std::move(field));
        field.clear();
    };
    auto end_record = [&] {
        end_field();
        records.push_back(std::move(rec));
        rec.clear();
    };
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (in_quotes) {
            // Inside quotes everything is literal (commas, CR, LF) except a quote: "" is an escaped quote,
            // a single " ends the quoted section.
            if (c == '"') {
                if (i + 1 < t.size() && t[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                if (c == '\n') ++line;
                field.push_back(c);
            }
        } else if (c == '"') {
            // A quote may only open a field. One in the middle of an unquoted field (ab"c) is malformed
            // CSV, and silently accepting it would hide a corrupted export.
            if (!field.empty()) {
                err = "line " + std::to_string(line) + ": quote inside an unquoted field";
                return false;
            }
            in_quotes = true;
        } else if (c == ',') {
            end_field();
        } else if (c == '\r') {
            // CR of CRLF: ignored.
        } else if (c == '\n') {
            end_record();
            ++line;
        } else {
            field.push_back(c);
        }
    }
    if (in_quotes) {
        err = "unterminated quoted field";
        return false;
    }
    // A final record with no trailing newline still counts; a trailing newline alone adds no empty row.
    if (!field.empty() || !rec.empty()) end_record();
    if (records.empty()) {
        err = "empty CSV";
        return false;
    }
    out.header = std::move(records[0]);
    for (size_t r = 1; r < records.size(); ++r) {
        if (records[r].size() != out.header.size()) {
            err = "row " + std::to_string(r) + " has " + std::to_string(records[r].size()) + " fields, expected " +
                  std::to_string(out.header.size());
            return false;
        }
        out.rows.push_back(std::move(records[r]));
    }
    return true;
}

bool load_csv(const std::filesystem::path& path, CsvTable& out, std::string& err) {
    std::string text;
    if (!read_text_file(path, text, err)) return false;
    if (!parse_csv(text, out, err)) {
        err = path.filename().string() + ": " + err;
        return false;
    }
    return true;
}

std::optional<uint32_t> parse_u32(std::string_view s) {
    int base = 10;
    // std::from_chars does not accept a "0x" prefix itself, so strip it and switch to base 16.
    // "0x" alone (size 2) is left as-is and then fails to parse as decimal.
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
        base = 16;
    }
    if (s.empty()) return std::nullopt;
    uint32_t v = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (ec != std::errc{} || p != s.data() + s.size()) return std::nullopt;
    return v;
}

bool parse_hex_bytes(std::string_view s, std::vector<uint8_t>& out) {
    out.clear();
    if (s.size() % 2 != 0) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        // Parse exactly two digits at a time; "p != end" rejects a pair whose second character is not a
        // hex digit, such as "1G".
        uint8_t b = 0;
        const auto [p, ec] = std::from_chars(s.data() + i, s.data() + i + 2, b, 16);
        if (ec != std::errc{} || p != s.data() + i + 2) return false;
        out.push_back(b);
    }
    return true;
}

std::string hex8(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08X", v);
    return buf;
}

}  // namespace host::symbols
