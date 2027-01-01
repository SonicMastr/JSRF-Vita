// The game's texts with the Vita's button names (button_names.h), where game/menu_patches.py has the game ask for them.
// The game thread is the only caller.
#include "button_names.h"
#include "../input/console.h"

// A line that is drawn or measured. The renderer copies its letters when it is drawn, and a caller measures a line
// before it draws it, so a few lines are kept at once.
char * jet2_button_names(char * text) {
    if (!strstr(text, "utton")) return text;   // nearly every line: nothing to look for
    static std::string lines[8];
    static unsigned next;
    std::string & line = lines[next % 8];
    if (!jet2::name_buttons(text, strlen(text), line)) return text;
    next++;
    return &line[0];
}

// The text of a box of speech, `length` bytes with the zero at its end; its new length goes into `length`. The box
// copies it at once. It is changed before the box shows it, because the box shows it letter by letter. The controllers
// of a PlayStation TV have sticks that press in, so there the shuffle's texts are the disc's.
char * jet2_speech_button_names(char * text, unsigned * length) {
    static std::string speech;
    if (!text) return text;
    speech.assign(text, *length);
    const bool touchpad = !jet2::on_tv() && jet2::name_touchpad(speech);
    if (!jet2::name_buttons(speech.data(), speech.size(), speech) && !touchpad) return text;
    *length = (unsigned)speech.size();
    return &speech[0];
}
