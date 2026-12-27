"""The disc's menus and texts with the Vita's buttons (config.PATCH_LISTS).

Jet2 is a PC port: its settings menu holds the launcher's settings, and its hints name the Xbox pad's buttons. Here the
menu has all of them but anti-aliasing and custom music, no further than the Vita goes (60 ticks a second, the picture
at the screen's own size), and starts at the port's defaults (build/edits.py). The buttons have the Vita's names, in the
characters' speech too, and the Vita's symbols in the HUD's pictures of them."""

SETTINGS = 'JSRF/Menu/PauseSettings.cpp'


def host_edits():
    return [
        # the limits, in the menu and for what the settings file says
        ('window.cpp', 'g_options.logic = value == 120 || value == 240 || value == 480 ? value : 60;',
         'g_options.logic = 60;', 1, 'at most 60 ticks a second'),
        ('window.cpp', 'static const int rates[] = { 60, 120, 240, 480 };', 'static const int rates[] = { 60 };', 1,
         'at most 60 ticks a second'),
        ('window.cpp', 'std::clamp(g_options.renderScale, 50, 400);', 'std::clamp(g_options.renderScale, 50, 100);', 1,
         'at most the size the picture is shown at'),
        ('window.cpp', 's_scales[] = { 50, 75, 100, 200, 300, 400 };', 's_scales[] = { 50, 75, 100 };', 1,
         'at most the size the picture is shown at'),
        # no row for it, and the renderer has none
        ('window.cpp', 'g_options.msaa = g_options.msaa >= 8 ? 8 : g_options.msaa >= 4 ? 4 : g_options.msaa >= 2 ? 2 : 1;',
         'g_options.msaa = 1;', 1, 'no anti-aliasing'),
    ]


GAME_EDITS = [
    # the rows without custom music (GRAPHICS + 15), the last of the sound's, and anti-aliasing (GRAPHICS + 6), the
    # first of the graphics', so the display's group and the graphics' begin a row earlier
    (SETTINGS, 'ROWS = 25,', 'ROWS = 23,', 1, 'two rows fewer'),
    (SETTINGS, 'DISPLAY = 11, QUALITY = 20,', 'DISPLAY = 10, QUALITY = 19,', 1, 'the groups after them'),
    (SETTINGS, '1, 3, GRAPHICS + 15,', '1, 3,', 1, 'no row for custom music'),
    (SETTINGS, 'GRAPHICS + 6, GRAPHICS + 5,', 'GRAPHICS + 5,', 1, 'no row for anti-aliasing'),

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
