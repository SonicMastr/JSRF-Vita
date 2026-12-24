"""The port's edits of Jet2's host/sound.cpp so that a commit of the listener's settings walks the 3D sounds that play,
not every buffer of the game (listener_marks.h), applied after those of link_patches.py (build/config.py PATCH_LISTS),
whose text some anchors are.

The sounds are the same: a buffer's mask of what to work out again is read by Commit3d alone, and what Jet2 put into it
at each commit is put there on its way in. A 3D buffer joins the walk with its Play and leaves it at the first commit
that finds it no longer playing; the order of the walk says nothing, as each buffer is worked out from itself and the
listener. All of it is under the game's lock.
"""

FILE = 'sound.cpp'

_WALK_OLD = (
    '\tfor (Buffer * b : s_buffers) {\n'
    '\t\tif (!Is3D(*b)) continue;\n'
    '\t\tb->parameterMask |= s_listenerMask;\n'
    '\t\tif (jet2audio::Playing(*b)) Commit3d(*b);\n'
    '\t}\n'
    '\ts_listenerMask &= ~mask;\n'
    '\tPostLocked post;   // [jet2/port/audio] at once: the mixer sees all of a commit or none of it between two voices\n'
    '\tfor (Buffer * b : s_buffers)\n'
    '\t\tif (Is3D(*b) && jet2audio::Playing(*b)) jet2audio::WriteOrder(*b);\n')
_WALK_NEW = (
    '\t// [jet2/port/audio] the commit is counted, and a buffer takes it when it is next worked out\n'
    '\ts_listenerMarks.commit(s_listenerMask);\n'
    '\tsize_t kept = 0;\n'
    '\tfor (Buffer * b : s_placed) {\n'
    '\t\tif (!jet2audio::Playing(*b)) {\n'
    '\t\t\tb->jet2_placed = false;\n'
    '\t\t\tcontinue;\n'
    '\t\t}\n'
    '\t\tCommit3d(*b);\n'
    '\t\ts_placed[kept++] = b;\n'
    '\t}\n'
    '\ts_placed.resize(kept);\n'
    '\ts_listenerMask &= ~mask;\n'
    '\tPostLocked post;   // [jet2/port/audio] at once: the mixer sees all of a commit or none of it between two voices\n'
    '\tfor (Buffer * b : s_placed) jet2audio::WriteOrder(*b);\n')


def host_edits():
    return [
        (FILE, '#include "../audio/voice_link.h"\n',
         '#include "../audio/voice_link.h"\n'
         '#include "../audio/listener_marks.h"\n', 1, "the listener's marks"),
        (FILE, "\tjet2audio::VoiceTaken jet2_taken;     // the twin's: what of them it has taken\n",
         "\tjet2audio::VoiceTaken jet2_taken;     // the twin's: what of them it has taken\n"
         "\tuint32_t jet2_listenerSeen = 0;       // [jet2/port/audio] the listener's commits its mask has\n"
         '\tbool jet2_placed = false;             // [jet2/port/audio] in s_placed\n', 1, "the buffer's place in them"),
        (FILE, 'DWORD s_listenerMask;\n',
         'DWORD s_listenerMask;\n'
         'jet2audio::ListenerMarks s_listenerMarks;   // [jet2/port/audio]\n'
         'static_assert(CALC_I3DL2LISTENER < 1u << jet2audio::ListenerMarks::BITS);\n'
         'std::vector<Buffer *> s_placed;             // the 3D buffers that play, or did at the last commit\n', 1,
         'the marks and the walk'),
        (FILE, '\tif (!Is3D(b)) return;\n\tbool disabled = ',
         '\tif (!Is3D(b)) return;\n'
         '\tb.parameterMask |= s_listenerMarks.since(b.jet2_listenerSeen);   // [jet2/port/audio] the commits since\n'
         '\tbool disabled = ', 1, 'a buffer takes the commits it has not seen'),
        (FILE, _WALK_OLD, _WALK_NEW, 1, 'the commit walks the sounds that play'),
        (FILE, '\ts_buffers.push_back(b);\n\tSend(*b);\n',
         '\tb->jet2_listenerSeen = s_listenerMarks.commits;   // [jet2/port/audio] the commits before it are not its\n'
         '\ts_buffers.push_back(b);\n\tSend(*b);\n', 1, 'a new buffer has seen the commits so far'),
        (FILE, '\tif (flags & 2) jet2audio::Sought(*b);\n',
         '\tif (Is3D(*b) && !b->jet2_placed) {   // [jet2/port/audio] a commit walks it while it plays\n'
         '\t\tb->jet2_placed = true;\n'
         '\t\ts_placed.push_back(b);\n'
         '\t}\n'
         '\tif (flags & 2) jet2audio::Sought(*b);\n', 1, 'a play joins the walk'),
        (FILE, '\t\tdelete b->jet2_twin;\n',
         '\t\tif (b->jet2_placed) s_placed.erase(std::find(s_placed.begin(), s_placed.end(), b));\n'
         '\t\tdelete b->jet2_twin;\n', 1, 'a freed buffer leaves it'),
    ]
