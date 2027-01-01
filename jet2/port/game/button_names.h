// The Vita's names for the buttons that the disc's texts name: "Press the A button" is "Press the Cross button". The
// texts were written for the Xbox pad, and the player holds a Vita or a DualShock (README.md, Controls).
//
// A button's letter counts only where it stands alone with the word "button" behind it, on the same line or, after the
// text code "$n", on the next one, or with the word "press" before it. The names are longer than the letters, and one
// line of the disc would run out of the picture with them, so a long line says "Press Square" instead of "Press the
// Square button".
//
// The Vita's sticks cannot be pressed in: the left half of the rear touchpad does it, and the texts about the shuffle
// say so there. On a PlayStation TV they stay as they are.
#pragma once
#include <ctype.h>
#include <stddef.h>
#include <string.h>

#include <string>

namespace jet2 {

// The letters of a line up to which the names keep "the" and "button". With them the disc's longest line that names a
// button has 52 letters, and is 619 pixels wide from x = 110 of 640; the next has 42 and ends at 621.
constexpr int LONGEST_LINE = 48;

inline const char * vita_button(char letter) {
    switch (letter) {
    case 'A': return "Cross";
    case 'B': return "Circle";
    case 'X': return "Square";
    case 'Y': return "Triangle";
    default: return nullptr;
    }
}

// The bytes of the piece of text at `at`: a '$' code with its arguments (Jet2Decomp's CTextBox::CodeKind and LayOutLines,
// CTextRenderer's '$x'), a two-byte character, or one letter.
inline size_t piece_size(const char * at, const char * end) {
    const unsigned char first = (unsigned char)*at;
    size_t size = 1;
    if (first >= 0x80 && first < 0xA0) {
        size = 2;
    } else if (first == '$' && end - at > 1) {
        switch (at[1]) {
        case 'b': case 'c': case 'j': case 'v': size = 3; break;
        case 'g': case 's': size = 4; break;
        case 'x': size = 5; break;
        default: size = 2; break;
        }
    }
    return size < (size_t)(end - at) ? size : (size_t)(end - at);
}

inline bool line_ends(const char * at, const char * end) {
    return end - at > 1 && at[0] == '$' && (at[1] == 'n' || at[1] == 'r');
}

// Where the word "button" ends that comes after at least one blank or new line; null when another word comes.
inline const char * button_word_end(const char * at, const char * end) {
    const char * start = at;
    while (at < end && (*at == ' ' || (line_ends(at, end) && at[1] == 'n'))) at += *at == ' ' ? 1 : 2;
    if (at == start || end - at < 6) return nullptr;
    for (const char * word = "button"; *word; word++, at++)
        if (tolower((unsigned char)*at) != *word) return nullptr;
    return at;
}

// Takes "the " off the end of a line, from before an opening quotation mark and a colour code.
inline void drop_article(std::string & line) {
    size_t at = line.size();
    if (at >= 2 && line.compare(at - 2, 2, "\x81g") == 0) at -= 2;
    if (at >= 3 && line[at - 3] == '$' && line[at - 2] == 'c') at -= 3;
    if (at >= 4 && line.compare(at - 4, 4, "the ") == 0) line.erase(at - 4, 4);
}

struct NamedLine {
    std::string text;
    int letters = 0;      // what is drawn of it: codes are not
    bool names = false;   // it names a button
};

// One line, [at, line_end) of a text that goes on to `end`.
inline NamedLine name_line(const char * at, const char * line_end, const char * end, bool brief) {
    NamedLine line;
    bool in_word = false;
    while (at < line_end) {
        const size_t size = piece_size(at, line_end);
        const char * name = size == 1 && !in_word ? vita_button(*at) : nullptr;
        const char * word_end = name ? button_word_end(at + 1, end) : nullptr;
        in_word = size == 1 && isalnum((unsigned char)*at);
        const bool pressed = name && at + 1 < line_end && at[1] == ' ' && line.text.size() >= 6
                             && line.text.compare(line.text.size() - 6, 6, "press ") == 0;
        if (!word_end && !pressed) {
            line.text.append(at, size);
            line.letters += *at != '$';
            at += size;
            continue;
        }
        line.names = true;
        if (brief && word_end && word_end <= line_end) {
            drop_article(line.text);
            at = word_end;
        } else {
            at++;
        }
        line.text += name;
        line.letters += (int)strlen(name);
    }
    return line;
}

// `length` bytes of text with the Vita's names; false when they name no button, and `named` is left as it was. A length
// is given because a code's argument may be a zero.
inline bool name_buttons(const char * text, size_t length, std::string & named) {
    const char * end = text + length;
    std::string made;
    bool names = false;
    for (const char * start = text; start < end; ) {
        const char * line_end = start;
        while (line_end < end && !line_ends(line_end, end)) line_end += piece_size(line_end, end);
        NamedLine line = name_line(start, line_end, end, false);
        if (line.names && line.letters > LONGEST_LINE) line = name_line(start, line_end, end, true);
        names = names || line.names;
        made += line.text;
        const size_t code = line_end < end ? 2 : 0;   // the line's own "$n" or "$r"
        made.append(line_end, code);
        start = line_end + code;
    }
    if (names) named.swap(made);
    return names;
}

// Where the text goes on after blanks, line ends, colour codes and an opening quotation mark.
inline size_t skip_gap(const std::string & text, size_t at) {
    while (at < text.size()) {
        const char * code = &text[at];   // the string's own zero ends it
        if (*code == ' ') at++;
        else if ((code[0] == '$' && (code[1] == 'n' || code[1] == 'r')) || strncmp(code, "\x81g", 2) == 0) at += 2;
        else if (code[0] == '$' && code[1] == 'c') at += 3;
        else return at;
    }
    return text.size();
}

// "click the left thumbstick button" is "tap the Left Rear Touchpad"; false when the text says no such thing. The disc
// has one text that says "release" for "click" (its Japanese says "click"). The name is longer than the stick's, so
// where the line ends right behind it, the line ends before it instead.
inline bool name_touchpad(std::string & text) {
    static const std::string the = "the", stick = "left thumbstick", button = " button", name = "Left Rear Touchpad";
    bool found = false;
    for (const std::string verb : {"click", "release"}) {
        for (size_t at = 0; (at = text.find(verb, at)) != std::string::npos; at++) {
            const size_t article = skip_gap(text, at + verb.size());
            if (text.compare(article, the.size(), the) != 0) continue;
            const size_t gap = article + the.size(), start = skip_gap(text, gap);
            if (text.compare(start, stick.size(), stick) != 0) continue;
            size_t size = stick.size();
            if (text.compare(start + size, button.size(), button) == 0) size += button.size();
            text.replace(start, size, name);
            size_t behind = start + name.size();
            if (text.compare(behind, 2, "$c") == 0) behind += 3;
            const bool same_line = text[gap] == ' ' && text.substr(gap, start - gap).find("$n") == std::string::npos;
            if (same_line && behind < text.size() && text.compare(behind, 2, "$n") == 0) {
                text.replace(behind, 2, " ");
                text.replace(gap, 1, "$n");
            }
            text.replace(at, verb.size(), "tap");
            found = true;
        }
    }
    return found;
}

}  // namespace jet2
