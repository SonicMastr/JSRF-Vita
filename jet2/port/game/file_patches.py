"""The game reads the disc's files where they are. Read by build/edits.py as a patch list (config.PATCH_LISTS).

On the Xbox the game copied each file of the disc it read to the hard disk (Z:), looked for the copy first the next
time, and filled the disk with nine lists of files while the opening ran (CCacheBuilder). Here the disc's files and Z:
lie in folders of the same memory card. A read asked for an unfinished copy, opened the copy, and once wrote it: up to
35 ms on the game's thread for one file while the player skated, and a second copy of what is already on the card. The
pictures the game itself makes on Z: (Media/Mark/DEFAULT) are asked for by their Z: names and stay there.

tests/game/test_file_reads.py runs both functions.
"""


def host_edits():
    return []


GAME_EDITS = [
    ('JSRF/Files/FileTypeReaders.cpp', "\t\tif (*filePath == 'D') {\n",
     "\t\tif (false) {   // [jet2/port/game] no copy on Z:: the disc's files are on the same card\n", 1,
     'a disc file is opened where it is, and not copied'),
    ('JSRF/Files/CCacheBuilder.cpp', '\tif (!FileExists("Z:\\\\Media\\\\Cache\\\\JSRF_CACHE_COMPLETE.CMP")) {\n',
     '\tif (false) {   // [jet2/port/game] nothing reads the copies this would make\n', 1,
     'no copies are made during the opening'),
]
