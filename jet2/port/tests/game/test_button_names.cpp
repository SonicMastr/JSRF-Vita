// The Vita's button names in the disc's texts (game/button_names.h, button_names.cpp).
#include "../../game/button_names.h"
#include "doctest.h"

char * jet2_button_names(char * text);
char * jet2_speech_button_names(char * text, unsigned * length);

static std::string named(const std::string & text) {
    std::string line = "untouched";
    return jet2::name_buttons(text.data(), text.size(), line) ? line : "(" + line + ")";
}

TEST_CASE("a line names the Vita's buttons") {
    CHECK(named("Take the A button here") == "Take the Cross button here");
    CHECK(named("Take the B Button!") == "Take the Circle Button!");
    CHECK(named("X button or Y button") == "Square button or Triangle button");
}

TEST_CASE("the word may stand on the next line") {
    CHECK(named("one, or the B $nbutton for two") == "one, or the Circle $nbutton for two");
    CHECK(named("one, or the $nA button for two") == "one, or the $nCross button for two");
}

TEST_CASE("a button that is pressed needs no word behind it") {
    CHECK(named("press A to go on") == "press Cross to go on");
    CHECK(named("press Alt to go on") == "(untouched)");
    CHECK(named("press A") == "(untouched)");
}

TEST_CASE("other letters and words stay") {
    CHECK(named("") == "(untouched)");
    CHECK(named("Plan B is a boost") == "(untouched)");
    CHECK(named("the START button") == "(untouched)");
    CHECK(named("a DNA button") == "(untouched)");
    CHECK(named("the A buttress") == "(untouched)");
    CHECK(named("the A but") == "(untouched)");
    CHECK(named("the A button costs five $") == "the Cross button costs five $");
}

TEST_CASE("speech keeps its codes and its two-byte quotation marks") {
    CHECK(named("take the $c5\x81gX button\x81h$c1 now$r$e$r") == "take the $c5\x81gSquare button\x81h$c1 now$r$e$r");
}

TEST_CASE("a code's arguments are not letters of the text") {
    const std::string choice("$sA\0 button, the B button", 25);
    CHECK(named(choice) == std::string("$sA\0 button, the Circle button", 30));
}

TEST_CASE("a long line leaves out the article and the word") {
    const std::string tail(40, '.');
    CHECK(named("take the $c5\x81gX button\x81h$c1 " + tail) == "take $c5\x81gSquare\x81h$c1 " + tail);
    CHECK(named("take X button " + tail) == "take Square " + tail);
    // the word on the next line stays there, and the lines are counted one by one
    CHECK(named(tail + " or the B $nbutton") == tail + " or the Circle $nbutton");
    CHECK(named(tail + "$ntake the B button") == tail + "$ntake the Circle button");
}

TEST_CASE("a line that is measured, then drawn, and seven others keep their text") {
    char plain[] = "nothing here", line[] = "Take the Y button";
    CHECK(jet2_button_names(plain) == plain);
    char * kept[8];
    for (char *& text : kept) text = jet2_button_names(line);
    for (char * text : kept) CHECK(std::string(text) == "Take the Triangle button");
    CHECK(kept[0] != kept[7]);
}

TEST_CASE("a box of speech gets its text with the zero, and the new length") {
    char speech[] = "take the \x81gB button\x81h$r";
    unsigned length = sizeof speech;
    char * box = jet2_speech_button_names(speech, &length);
    CHECK(std::string(box, length) == std::string("take the \x81gCircle button\x81h$r") + '\0');
    char plain[] = "nothing here$r";
    length = sizeof plain;
    CHECK(jet2_speech_button_names(plain, &length) == plain);
    CHECK(length == sizeof plain);
}
