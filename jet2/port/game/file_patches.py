"""The game reads the disc's files where they are. Read by build/edits.py as a patch list (config.PATCH_LISTS).

On the Xbox the game copied each file of the disc it read to the hard disk (Z:), looked for the copy first the next
time, and filled the disk with nine lists of files while the opening ran (CCacheBuilder). Here the disc's files and Z:
lie in folders of the same memory card. A read asked for an unfinished copy, opened the copy, and once wrote it: up to
35 ms on the game's thread for one file while the player skated, and a second copy of what is already on the card. The
pictures the game itself makes on Z: (Media/Mark/DEFAULT) are asked for by their Z: names and stay there.

tests/game/test_file_reads.py runs both functions.

The sparks, the dust and the rest of what every skater makes lie in effect file 6, which the game reads before the file
of a stage (0 to 5) and frees with it. It took a stage's file that was there already as a sign that both were. In three
lessons (missions 34-01, 34-04 and 34-05) it is there already, because their robot, an enemy, uses file 0 as well and is
listed first: no sparks in the whole lesson. And when the robot left, its file 0 went with it, although the next mission
still had it on its list. Here both files must be there, and an enemy leaves a file that a mission holds.
tests/game/test_effect_files.py runs the four functions.
"""
from pathlib import Path

HOLD_INCLUDE = f'#include "{(Path(__file__).resolve().parent / "effect_hold.h").as_posix()}"   // jet2/port/game\n'


def host_edits():
    return []


GAME_EDITS = [
    ('JSRF/Files/FileTypeReaders.cpp', "\t\tif (*filePath == 'D') {\n",
     "\t\tif (false) {   // [jet2/port/game] no copy on Z:: the disc's files are on the same card\n", 1,
     'a disc file is opened where it is, and not copied'),
    ('JSRF/Files/CCacheBuilder.cpp', '\tif (!FileExists("Z:\\\\Media\\\\Cache\\\\JSRF_CACHE_COMPLETE.CMP")) {\n',
     '\tif (false) {   // [jet2/port/game] nothing reads the copies this would make\n', 1,
     'no copies are made during the opening'),
    ('JSRF/Effect/EffectTables.cpp', 'BOOL FileManager::initEffect(UINT id) {\n',
     HOLD_INCLUDE + 'BOOL FileManager::initEffect(UINT id) {\n'
     '\tjet2_effect_held[id] = true;   // [jet2/port/game]\n', 1,
     'a mission holds its effect file'),
    ('JSRF/Effect/EffectTables.cpp', '\tif (g_effectFileStates[id].loaded) { this->effectState = 0xE; return TRUE; }\n',
     '\tif (g_effectFileStates[id].loaded && g_effectFileStates[6].loaded) {   // [jet2/port/game]\n'
     '\t\tthis->effectState = 0xE;\n\t\treturn TRUE;\n\t}\n', 1,
     "the effects are there when the skaters' file is too"),
    ('JSRF/Effect/EffectView.cpp', 'void FileManager::freeEffect(UINT id) {\n',
     HOLD_INCLUDE + 'void FileManager::freeEffect(UINT id) {\n'
     '\tjet2_effect_held[id] = false;   // [jet2/port/game]\n', 1,
     'until the mission frees it'),
    ('JSRF/Files/EventFiles.cpp', 'void FileManager::freeEnemy(UINT id) {\n',
     HOLD_INCLUDE + 'void FileManager::freeEnemy(UINT id) {\n', 1, 'what the missions hold'),
    ('JSRF/Files/EventFiles.cpp', '\tReleaseEffects(g_enemyEffectFiles[id]);\n',
     '\tconst int effects = g_enemyEffectFiles[id];   // [jet2/port/game] -1: none\n'
     '\tif (effects >= 0 && !jet2_effect_held[effects]) ReleaseEffects(effects);\n', 1,
     'an enemy leaves the file that a mission holds'),
]
