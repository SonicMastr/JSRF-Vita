// A shader's HLSL source as text, for the readers of its facts. They run when the game's device makes the shader,
// which is while the first frame that draws with it waits, and a large vertex program is 12 KB of text. So its lines
// are found once for the three that go by lines (alpha.h, region.h, position_form.h; constant_plan.h goes by words of
// its own), and words are compared in place.
#pragma once

#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace jet2::gxm {

// text == word, for a word written in the code.
template <size_t N>
__attribute__((always_inline)) inline bool is(std::string_view text, const char (&word)[N]) {
    static_assert(N > 1, "a word");
    return text.size() == N - 1 && text[0] == word[0] && std::memcmp(text.data(), word, N - 1) == 0;
}

template <size_t N>
__attribute__((always_inline)) inline bool starts(std::string_view text, const char (&prefix)[N]) {
    static_assert(N > 1, "a prefix");
    return text.size() >= N - 1 && text[0] == prefix[0] && std::memcmp(text.data(), prefix, N - 1) == 0;
}

inline std::string_view trimmed(std::string_view s) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

// The lines of a source, which must outlive them, without comments and the blanks around them; the empty ones left out.
class SourceLines {
public:
    SourceLines(std::string_view text) {
        lines_.reserve(text.size() / 24);   // the game's sources have a line every 25 characters or more
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = text.substr(0, end);
            text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
            const size_t comment = line.find("//");
            if (comment != std::string_view::npos) line = line.substr(0, comment);
            line = trimmed(line);
            if (!line.empty()) lines_.push_back(line);
        }
    }
    SourceLines(const std::string& text) : SourceLines(std::string_view(text)) {}
    SourceLines(const char* text) : SourceLines(std::string_view(text)) {}

    size_t size() const { return lines_.size(); }
    std::string_view operator[](size_t line) const { return lines_[line]; }
    auto begin() const { return lines_.begin(); }
    auto end() const { return lines_.end(); }

    // The first line from `from` on that is `wanted`; size() when there is none.
    size_t find(size_t from, std::string_view wanted) const {
        for (size_t i = from; i < lines_.size(); ++i)
            if (lines_[i].size() == wanted.size() && lines_[i] == wanted) return i;
        return lines_.size();
    }

    // What the program's input register `name` is made of: `i.a4` of the line `float4 v4 = i.a4;`; empty when it is no
    // input register or not declared.
    std::string_view input(std::string_view name) const {
        if (name.size() < 2 || name[0] != 'v') return {};
        for (const std::string_view line : lines_) {
            const size_t value = 7 + name.size() + 3;   // past "float4 ", the name and " = "
            if (line.size() > value && line[7] == 'v' && starts(line, "float4 ") && line.back() == ';' &&
                line.substr(7, name.size()) == name && starts(line.substr(value - 3), " = "))
                return line.substr(value, line.size() - value - 1);
        }
        return {};
    }

private:
    std::vector<std::string_view> lines_;
};

}  // namespace jet2::gxm
