"""Changes of the game's C++ for the Vita's build (config.PATCH_LISTS)."""


def host_edits():
    return []


GAME_EDITS = [
    # CActMan::IdleSub waits for the next blank with `while (getVblankCount() == this->m_dwFrameCount_MAYBE) {}`. The
    # getter is in another unit: once ThinLTO inlines it, the count is loaded once, C++ lets the empty loop be assumed
    # to end, and the wait is gone (build/check_waits.py finds such waits). The volatile load keeps every turn reading
    # the count the vblank callback writes.
    ('MUSASHI/LinearCurve.cpp',
     'UINT __cdecl getVblankCount() {\n\treturn g_vblankCount;\n}',
     'UINT __cdecl getVblankCount() {\n\treturn *(volatile UINT *)&g_vblankCount;   /* polled by a wait loop */\n}', 1,
     'a wait loop polls it'),
]
