"""The disc's menus and texts with the Vita's buttons (config.PATCH_LISTS).

Jet2 is a PC port: its settings menu holds the launcher's settings, and its hints name the Xbox pad's buttons. Here the
menu has those that a Vita can use: not the mouse's, fullscreen, the update rate, vsync, HDR, anisotropic filtering and
custom music. They go no further than the Vita does (the picture at the screen's own size, two samples a pixel) and
start at the port's defaults (build/edits.py).
The buttons have the Vita's names, in the characters' speech too, and the Vita's symbols in the HUD's pictures of
them.

Roboy's pages of music and lessons and the two pages of the versus menu were drawn for a 4:3 television: beside them
the cleared screen shows, which was black. Here it is cleared in the page's own colour; for Roboy's pages with the call
that the pause screen makes for its own."""

SETTINGS = 'JSRF/Menu/PauseSettings.cpp'
MUSIC = 'JSRF/Menu/GarageMusicPage.cpp'
LESSONS = 'JSRF/Menu/TutorialPage.cpp'
ROBOYS_ORANGE = '0xED9900'
VERSUS_TEAL = '0x006563'


def host_edits():
    return [
        # the limits: for what the settings file says, and the render scale's in the menu too
        ('window.cpp', 'g_options.logic = value == 120 || value == 240 || value == 480 ? value : 60;',
         'g_options.logic = 60;', 1, 'at most 60 ticks a second'),
        ('window.cpp', 'std::clamp(g_options.renderScale, 50, 400);', 'std::clamp(g_options.renderScale, 50, 100);', 1,
         'at most the size the picture is shown at'),
        ('window.cpp', 's_scales[] = { 50, 75, 100, 200, 300, 400 };', 's_scales[] = { 50, 75, 100 };', 1,
         'at most the size the picture is shown at'),
        ('window.cpp', 's_samples[] = { 1, 2, 4, 8 };', 's_samples[] = { 1, 2 };', 1, 'anti-aliasing: off or 2x'),
        ('window.cpp',
         '\tg_options.msaa = g_options.msaa >= 8 ? 8 : g_options.msaa >= 4 ? 4 : g_options.msaa >= 2 ? 2 : 1;\n',
         '\tg_options.msaa = g_options.msaa >= 2 ? 2 : 1;\n'
         '\tif (const char * samples = getenv("JET2_GXM_MSAA"))   // a test run\'s (jet2/port/README.md)\n'
         '\t\tg_options.msaa = atoi(samples) >= 4 ? 4 : atoi(samples) >= 1 ? 2 : 1;\n', 1,
         'anti-aliasing: off or 2x, and 4x in a test run'),
        # no row for it either: Jet2's own default, which the Vita draws as linear (gxm/state.cpp)
        ('window.cpp', 'g_options.anisotropy = std::clamp(g_options.anisotropy, 1, 16);',
         'g_options.anisotropy = 16;', 1, 'one texture filter'),
    ]


GAME_EDITS = [
    # the rows without the mouse's sensitivity, one of the controls'; custom music (GRAPHICS + 15), the last of the
    # sound's; seven of the display's: fullscreen (5), the update rate, vsync, HDR and HDR's three; and anisotropic
    # filtering (GRAPHICS + 5), the second of the graphics'
    (SETTINGS, 'ROWS = 25,', 'ROWS = 15,', 1, 'ten rows fewer'),
    (SETTINGS, 'AUDIO = 6, DISPLAY = 11, QUALITY = 20,', 'AUDIO = 5, DISPLAY = 9, QUALITY = 11,', 1,
     'the groups after them'),
    (SETTINGS, 'GRAPHICS + 11, MOUSE_SENS, STICK_SENS,', 'GRAPHICS + 11, STICK_SENS,', 1, 'no row for the mouse'),
    (SETTINGS, '1, 3, GRAPHICS + 15,', '1, 3,', 1, 'no row for custom music'),
    (SETTINGS, '5, 4, GRAPHICS + 7, GRAPHICS + 0, GRAPHICS + 8, GRAPHICS + 9, HDR_WHITE, HDR_PEAK, GRAPHICS + 17,',
     '4, GRAPHICS + 7,', 1, 'the resolution and the render scale are the display rows a Vita can use'),
    (SETTINGS, 'GRAPHICS + 6, GRAPHICS + 5, GRAPHICS + 1,', 'GRAPHICS + 6, GRAPHICS + 1,', 1,
     'no row for anisotropic filtering'),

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

    # the screen beside the 4:3 pages
    (MUSIC, '\tthis->flash_MAYBE = 0.5f;\n}\n',
     '\tthis->flash_MAYBE = 0.5f;\n'
     f'\tg_lpActMan->SetFallbackBgColor({ROBOYS_ORANGE}, TRUE);   // [jet2/port/game]\n}}\n', 1,
     'orange beside the page'),
    (MUSIC, 'CGarageMusicPage::~CGarageMusicPage() {\n',
     'CGarageMusicPage::~CGarageMusicPage() {\n\tg_lpActMan->SetFallbackBgColor(0, FALSE);   // [jet2/port/game]\n', 1,
     "the stage's own colour again"),
    (LESSONS, '\tthis->flash = 0.5f;\n}\n',
     '\tthis->flash = 0.5f;\n'
     f'\tg_lpActMan->SetFallbackBgColor({ROBOYS_ORANGE}, TRUE);   // [jet2/port/game]\n}}\n', 1,
     'orange beside the page'),
    (LESSONS, 'CTutorialPage::~CTutorialPage() {\n',
     'CTutorialPage::~CTutorialPage() {\n\tg_lpActMan->SetFallbackBgColor(0, FALSE);   // [jet2/port/game]\n', 1,
     "the stage's own colour again"),
    ('JSRF/Input/VersusModeSelectInput.cpp', 'setClearColour(0);', f'setClearColour({VERSUS_TEAL});', 1,
     'teal beside the choice of a game'),
    ('JSRF/Menu/VersusTagSelectStart.cpp', 'setClearColour(0);', f'setClearColour({VERSUS_TEAL});', 1,
     'teal beside the choice of the tags'),
    # their backdrops begin at the very edge of a texture 1024 texels wide, and the filter took a third of the first
    # column from the other edge: a pale line down the screen
    ('JSRF/Menu/VersusModeSelect.cpp', '\t\tv[0].u = v[2].u = 0.0f;\n\t\tv[0].v = v[1].v = range[1];\n',
     '\t\tv[0].u = v[2].u = 0.5f / 1024.0f;   // [jet2/port/game]\n\t\tv[0].v = v[1].v = range[1];\n', 1,
     'the middle of the first texel'),
    ('JSRF/Menu/VersusTagDraw.cpp', '\t\tg_backgroundVertices[0].u = 0;\n',
     '\t\tg_backgroundVertices[0].u = 0.5f / 1024.0f;   // [jet2/port/game]\n', 1, 'the middle of the first texel'),
]
