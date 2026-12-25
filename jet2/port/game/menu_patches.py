"""The disc's menus and texts with the Vita's buttons (config.PATCH_LISTS).

Jet2 is a PC port: its settings menu holds the launcher's settings, and its hints name the Xbox pad's buttons. Here the
menu has the disc's three options and Freelook, the settings without a row stand at the disc's values, and the buttons
have the Vita's names, in the characters' speech too, and the Vita's symbols in the HUD's pictures of them."""

SETTINGS = 'JSRF/Menu/PauseSettings.cpp'


def host_edits():
    return [
        ('window.cpp', '\t\tint value = atoi(equals + 1);\n\t\tif (!strcmp(line, "width")) g_options.width = value;\n',
         '#ifdef __vita__\n'
         '\t\t// only what the settings menu has, and the language: a setting without a row could not be changed back\n'
         '\t\tif (strcmp(line, "musicvolume") && strcmp(line, "effectvolume") && strcmp(line, "language") &&\n'
         '\t\t    strcmp(line, "freelook") && strcmp(line, "camerarecenter")) continue;\n'
         '#endif\n'
         '\t\tint value = atoi(equals + 1);\n\t\tif (!strcmp(line, "width")) g_options.width = value;\n', 1,
         'the settings file sets what the menu has a row for'),
    ]


GAME_EDITS = [
    # the rows: vibration, the music's volume and the effects', in the disc's order, then Freelook (the right stick turns
    # the camera; off until it is turned on: build/edits.py), in one group
    (SETTINGS, 'ITEMS = 30, ROWS = 25, GRAPHICS = 6, AUDIO = 6, DISPLAY = 11, QUALITY = 20,',
     'ITEMS = 30, ROWS = 4, GRAPHICS = 6, AUDIO = ROWS, DISPLAY = ROWS, QUALITY = ROWS,', 1,
     "the disc's three options and Freelook"),
    (SETTINGS,
     '{ GRAPHICS + 11, MOUSE_SENS, STICK_SENS, GRAPHICS + 23, STICK_DEAD, 0,\n'
     '                                    GRAPHICS + 14, 2, 1, 3, GRAPHICS + 15,\n'
     '                                    5, 4, GRAPHICS + 7, GRAPHICS + 0, GRAPHICS + 8, GRAPHICS + 9, HDR_WHITE, '
     'HDR_PEAK, GRAPHICS + 17,\n'
     '                                    GRAPHICS + 6, GRAPHICS + 5, GRAPHICS + 1, GRAPHICS + 2, GRAPHICS + 4 };\n',
     '{ 0, 1, 2, GRAPHICS + 11 };\n', 1, "the disc's three options and Freelook"),
    # four rows are read more easily larger and further apart
    (SETTINGS, 'TITLE_Y = 22.0f, FIRST_Y = 50.0f, LAST_Y = 436.0f, MOST_STEP = 17.0f;',
     'TITLE_Y = 72.0f, FIRST_Y = 140.0f, LAST_Y = 436.0f, MOST_STEP = 44.0f;', 1, 'four rows, further apart'),
    (SETTINGS, 'y, colour, 0.52f, ', 'y, colour, 0.75f, ', 3, 'four rows, larger'),
    # the shuffle is Jet2's, kept in a word of the save that the disc's game does not use
    ('JSRF/Files/SaveData.cpp', '\treturn mode <= 2 ? mode : 0;\n', '\treturn 0;   // no row sets it\n', 1,
     "the disc's order of songs"),

    # the buttons' names
    (SETTINGS, 'key ? key : "Y"', 'key ? key : "Triangle"', 1, "the Vita's button names"),
    (SETTINGS, 'key ? key : "X"', 'key ? key : "Square"', 1, "the Vita's button names"),
    (SETTINGS, 'LEFT/RIGHT Change    Y/B Close', 'LEFT/RIGHT Change    Triangle/Circle Close', 1,
     "the Vita's button names"),
    # MenuKeyText sees every line that is drawn or measured, and changes one for a player on a keyboard only
    ('JSRF/Menu/MenuKeys.cpp', 'char * MenuKeyText(char * text) {\n',
     'char * jet2_button_names(char * text);   // jet2/port/game/button_names.cpp\n'
     'char * MenuKeyText(char * text) {\n'
     '\tif (text != NULL && HostKeyHint(KEY_A) == NULL) return jet2_button_names(text);\n', 1, "the Vita's button names"),
    # speech, before its box takes it: the box shows a text letter by letter, and its codes may hold a zero
    ('JSRF/Hud/CTextBox.cpp', 'CTextBox::CTextBox(CActBase * lpParent,',
     'char * jet2_speech_button_names(char * text, unsigned * length);   // jet2/port/game/button_names.cpp\n'
     'CTextBox::CTextBox(CActBase * lpParent,', 1, "the Vita's button names"),
    ('JSRF/Hud/CTextBox.cpp', '\tUINT length = printableStrLen(text);\n\tif (length <= 0 || text == NULL) {\n',
     '\tUINT length = printableStrLen(text);\n'
     '\ttext = jet2_speech_button_names(text, &length);\n'
     '\tif (length <= 0 || text == NULL) {\n', 1, "the Vita's button names"),
    # the pictures of the buttons, all in one texture
    ('JSRF/Core/CTextureSlots.cpp', 'DWORD CTextureSlots::ParseTexture(void * texData) {',
     '// jet2/port/game/button_pictures.cpp\n'
     'void jet2_button_pictures(unsigned key, unsigned size, unsigned flags, void * texels);\n'
     'DWORD CTextureSlots::ParseTexture(void * texData) {', 1, "the Vita's button symbols"),
    ('JSRF/Core/CTextureSlots.cpp', '\t\tdesc.levels = record->levels;\n',
     '\t\tdesc.levels = record->levels;\n'
     '\t\tjet2_button_pictures(key, desc.dimensions, desc.flags, desc.data);\n', 1, "the Vita's button symbols"),
]
