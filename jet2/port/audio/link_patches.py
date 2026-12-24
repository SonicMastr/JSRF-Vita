"""The port's edits of Jet2's host/sound.cpp so that the game's sound calls never wait for the mixer (voice_link.h says
how), applied after those of sound_patches.py (build/config.py PATCH_LISTS), whose text some anchors are.

What becomes of each entry point. "Game lock": the game's callers among themselves (Locked), which the mixer never
takes. "Order": it leaves the mixer the voice's settings, taken at the start of the voice's next mix (Send). "Stops the
mixer": it takes the mix lock as well (MixerStopped), which the mixer holds while it mixes a voice.

    CreateSoundBuffer                          stops the mixer (the list it walks)
    AddRef                                     an atomic count
    Release                                    stops the mixer, at every count: the game frees samples after it
    SetBufferData                              stops the mixer (the samples); order
    Lock, Unlock                               the samples alone, without a lock as before
    Play, Stop, SetCurrentPosition             game lock; order
    SetLoopRegion, SetFrequency, SetVolume,    game lock; order
    SetHeadroom, SetMixBins
    SetAllParameters, SetCone*, SetMinDistance, game lock; order only when applied at once (else at the next commit)
    SetMaxDistance, SetMode, SetPosition,
    SetVelocity, Set*Factor, SetI3DL2Source
    the listener's Set*, SetI3DL2Listener,     game lock; a commit leaves every voice's order at once
    CommitDeferredSettings                     (listener_patches.py has it walk the 3D sounds that play alone)
    GetStatus                                  no lock, as before; the mixer's published end (Playing)
    GetCurrentPosition                         game lock; the mixer's published cursor and end (Cursor, Playing)
    SetEffectData, GetEffectData               game lock, then the effects processor's (it is not a voice)
    DownloadEffectsImage                       stops the mixer, game lock (once, at boot)
"""

FILE = 'sound.cpp'

# the locks: the mix lock for what must stop the mixer, the game's lock for the rest, the post lock for the orders
_LOCKS_OLD = (
    'struct Locked {\n'
    '\tLocked() {\n'
    '\t\tInterlockedIncrement(&s_waiting);\n'
    '\t\tEnterCriticalSection(&s_lock);\n'
    '\t\tInterlockedDecrement(&s_waiting);\n'
    '\t}\n'
    '\t~Locked() { LeaveCriticalSection(&s_lock); }\n'
    '};\n')
_LOCKS_NEW = (
    '// [jet2/port/audio] The mix lock, for the calls that must stop the mixer (a new or released buffer, new sample\n'
    '// data): the mixer holds it while it mixes a voice, and lets a waiter have it between two.\n'
    'struct MixerStopped {\n'
    '\tMixerStopped() {\n'
    '\t\tInterlockedIncrement(&s_waiting);\n'
    '\t\tEnterCriticalSection(&s_lock);\n'
    '\t\tInterlockedDecrement(&s_waiting);\n'
    '\t}\n'
    '\t~MixerStopped() { LeaveCriticalSection(&s_lock); }\n'
    '};\n'
    '\n'
    "// [jet2/port/audio] The game's lock, which the mixer never takes: the game's callers among themselves (its thread,\n"
    "// CRI's). A call that changes what the mixer reads leaves it an order at its end (voice_link.h). The order of the\n"
    '// locks: mix, game, then the effects processor or the post lock.\n'
    'CRITICAL_SECTION s_gameLock, s_postLock;\n'
    'struct Locked {\n'
    '\tLocked() { EnterCriticalSection(&s_gameLock); }\n'
    '\t~Locked() { LeaveCriticalSection(&s_gameLock); }\n'
    '};\n'
    'struct PostLocked {   // held to copy an order, never while mixing\n'
    '\tPostLocked() { EnterCriticalSection(&s_postLock); }\n'
    '\t~PostLocked() { LeaveCriticalSection(&s_postLock); }\n'
    '};\n'
    'void Send(Buffer & b) {\n'
    '\tif (!b.jet2_twin) return;   // it has never played: the mixer has nothing of it yet\n'
    '\tPostLocked post;\n'
    '\tjet2audio::WriteOrder(b);\n'
    '}\n')

_COMMIT_OLD = (
    '\t\tb->parameterMask |= s_listenerMask;\n'
    '\t\tif (b->playing) Commit3d(*b);\n'
    '\t}\n'
    '\ts_listenerMask &= ~mask;\n')
_COMMIT_NEW = (
    '\t\tb->parameterMask |= s_listenerMask;\n'
    '\t\tif (jet2audio::Playing(*b)) Commit3d(*b);\n'
    '\t}\n'
    '\ts_listenerMask &= ~mask;\n'
    '\tPostLocked post;   // [jet2/port/audio] at once: the mixer sees all of a commit or none of it between two voices\n'
    '\tfor (Buffer * b : s_buffers)\n'
    '\t\tif (Is3D(*b) && jet2audio::Playing(*b)) jet2audio::WriteOrder(*b);\n')

_WALK_OLD = '\t\tif (!b->playing || !b->data || (b->flags & SUBMIX)) continue;\n'
_WALK_NEW = (
    '\t\tif (!jet2audio::Due(*b)) continue;   // [jet2/port/audio] nothing to take, and not sounding\n'
    "\t\tBuffer * v = b->jet2_twin;           // the mixer's (voice_link.h)\n"
    '\t\tif (jet2audio::NewOrder(*b)) {\n'
    '\t\t\t{\n'
    '\t\t\t\tPostLocked post;\n'
    '\t\t\t\tjet2audio::TakeOrder(*b, *v);\n'
    '\t\t\t}\n'
    '\t\t\tif (XboxDsp() && v->playing) LoadHrtfFilter(*v, !v->hrtfLoaded);\n'
    '\t\t}\n'
    '\t\tif (!v->playing || !v->data || (v->flags & SUBMIX)) continue;\n')


def host_edits():
    return [
        (FILE, '#include "../audio/resampler.h"\n',
         '#include "../audio/resampler.h"\n'
         '#include "../audio/voice_link.h"\n', 1, "the mixer's link"),
        (FILE, "\tDWORD jet2_mixed = 0;                 // [jet2/port/audio] the block (Frame's round) it was mixed in "
               'last\n',
         "\tDWORD jet2_mixed = 0;                 // [jet2/port/audio] the block (Frame's round) it was mixed in last\n"
         '\tBuffer * jet2_twin = nullptr;         // [jet2/port/audio] what the mixer mixes (voice_link.h)\n'
         "\tjet2audio::VoiceLink<HrtfPair> jet2_link;   // the game's orders to the twin, and the twin's answers\n"
         "\tjet2audio::VoiceGame jet2_game;       // the game's counts of plays, starts and seeks\n"
         "\tjet2audio::VoiceTaken jet2_taken;     // the twin's: what of them it has taken\n", 1, 'the twin and the link'),
        (FILE, _LOCKS_OLD, _LOCKS_NEW, 1, "the game's lock and the post lock"),
        (FILE, '\tInitializeCriticalSection(&s_lock);\n',
         '\tInitializeCriticalSection(&s_lock);\n'
         '\tInitializeCriticalSection(&s_gameLock);\n'
         '\tInitializeCriticalSection(&s_postLock);\n', 1, 'the new locks'),

        # --- the calls that stop the mixer ---
        (FILE, '\tLocked lock;\n\ts_buffers.push_back(b);\n',
         '\tMixerStopped stopped;\n'
         '\tLocked lock;\n'
         '\ts_buffers.push_back(b);\n', 1, 'a new buffer, into the list the mixer walks'),
        (FILE, '\tLONG refs = InterlockedDecrement(&b->refs);\n'
               '\tif (!refs) {\n'
               '\t\tLocked lock;\n',
         '\t// [jet2/port/audio] every Release waits until the mixer is out of the voice: the game frees samples after it\n'
         '\tMixerStopped stopped;\n'
         '\tLONG refs = InterlockedDecrement(&b->refs);\n'
         '\tif (!refs) {\n'
         '\t\tLocked lock;\n'
         '\t\tdelete b->jet2_twin;\n', 1, 'a buffer is freed'),
        (FILE, '\tLocked lock;\n\tb->data = (BYTE *)data;\n',
         '\tMixerStopped stopped;\n\tLocked lock;\n\tb->data = (BYTE *)data;\n', 1, 'new sample data'),
        (FILE, '\tif (!data) b->playing = false;\n',
         '\tif (!data) b->playing = false;\n'
         '\tjet2audio::Sought(*b);\n'
         '\tSend(*b);\n', 1, "new sample data's order"),
        (FILE, '\tLocked lock;\n\ts_reverbIndex = ',
         '\tMixerStopped stopped;\n\tLocked lock;\n\ts_reverbIndex = ', 1, 'a new effects image'),

        # --- the calls that leave an order ---
        (FILE, '\tif (!b->playing) {\n\t\t// the voice starts',
         '\tconst bool start = !jet2audio::Playing(*b);   // [jet2/port/audio] it was stopped, or has run out\n'
         '\tif (start) {\n\t\t// the voice starts', 1, 'a play'),
        (FILE, '\t\t\tConvertPitch(*b);\n\t\t}\n\t}\n\treturn S_OK;\n',
         '\t\t\tConvertPitch(*b);\n\t\t}\n\t}\n'
         '\tif (flags & 2) jet2audio::Sought(*b);\n'
         '\tjet2audio::Played(*b, start);\n'
         '\tif (!b->jet2_twin) b->jet2_twin = jet2audio::NewTwin(*b);   // its first play\n'
         '\tSend(*b);\n'
         '\treturn S_OK;\n', 1, "a play's order"),
        (FILE, '\tLocked lock;\n\tb->playing = false;\n',
         '\tLocked lock;\n\tb->playing = false;\n\tSend(*b);\n', 1, "a stop's order"),
        (FILE, '\t*status = b->playing ? (b->looping ? 5 : 1) : 0;\n',
         '\t*status = jet2audio::Playing(*b) ? (b->looping ? 5 : 1) : 0;\n', 1, "the mixer's end is seen"),
        (FILE, '\tDWORD at = b->bytes ? ByteAt(*b, b->cursor) % b->bytes : 0;\n',
         '\tDWORD at = b->bytes ? ByteAt(*b, jet2audio::Cursor(*b)) % b->bytes : 0;\n', 1, "the mixer's cursor"),
        (FILE, '\tDWORD ahead = b->playing ? ',
         '\tDWORD ahead = jet2audio::Playing(*b) ? ', 1, "the mixer's end is seen"),
        (FILE, '\tb->cursor = Frames(*b, bytes);\n\tb->fraction = 0;\n\tb->primed = false;\n',
         '\tb->cursor = Frames(*b, bytes);\n\tb->fraction = 0;\n\tb->primed = false;\n'
         '\tjet2audio::Sought(*b);\n'
         '\tSend(*b);\n', 1, "a seek's order"),
        (FILE, '\tb->loopStart = start;\n\tb->loopLength = length;\n',
         '\tb->loopStart = start;\n\tb->loopLength = length;\n\tSend(*b);\n', 1, "the loop's order"),
        (FILE, '\tb->pitch = CalculatePitch(frequency ? frequency : b->rate);\n\tConvertPitch(*b);\n',
         '\tb->pitch = CalculatePitch(frequency ? frequency : b->rate);\n\tConvertPitch(*b);\n\tSend(*b);\n', 1,
         "the pitch's order"),
        (FILE, '\tb->volume = volume - (LONG)b->headroom;\n\tConvertVolumes(*b);\n',
         '\tb->volume = volume - (LONG)b->headroom;\n\tConvertVolumes(*b);\n\tSend(*b);\n', 1, "the volume's order"),
        (FILE, '\tb->headroom = headroom;\n\tConvertVolumes(*b);\n',
         '\tb->headroom = headroom;\n\tConvertVolumes(*b);\n\tSend(*b);\n', 1, "the headroom's order"),
        (FILE, '\tSetMixBins(*b, bins);\n\tConvertVolumes(*b);\n',
         '\tSetMixBins(*b, bins);\n\tConvertVolumes(*b);\n\tSend(*b);\n', 1, "the mix bins' order"),
        (FILE, '\t\tif (b.playing) Commit3d(b);\n',
         '\t\tif (jet2audio::Playing(b)) {\n'
         '\t\t\tCommit3d(b);\n'
         '\t\t\tSend(b);   // [jet2/port/audio]\n'
         '\t\t}\n', 1, 'a 3D change applied at once'),
        (FILE, _COMMIT_OLD, _COMMIT_NEW, 1, "a commit's orders"),

        # --- the mixer: each voice's order before it, its answers after it ---
        (FILE, _WALK_OLD, _WALK_NEW, 1, "the mixer takes a voice's order"),
        (FILE, '\t\tb->jet2_mixed = round;\n\t\tMixVoice(*b, bins, mix);\n',
         '\t\tb->jet2_mixed = round;\n'
         '\t\tMixVoice(*v, bins, mix);\n'
         '\t\tjet2audio::Publish(*b, *v);\n', 1, "the mixer mixes the twin, and publishes"),
    ]
