"""The port's edits of Jet2's host/sound.cpp and host/spatial.cpp that make the mixer's loops faster without a change
that can be heard (spec M28-D17), applied after those of sound_patches.py, link_patches.py and listener_patches.py
(build/config.py PATCH_LISTS), whose text some anchors are. Each way has a switch (mixer_switches.h), and both ways of
each keep the same state, so it may turn between any two mix blocks.

tests/audio/link/test_mixer_compare.cpp holds the mixer with these edits to the one without them: the same play
positions and states, and a difference of the sound below -90 dB of the signal.
"""

FILE = 'sound.cpp'

_VOICE_LOOP_OLD = (
    '\tfloat source[2][FRAME];\n'
    '\tint count = 0;\n'
    '\tfor (; count < FRAME; count++) {\n')
_VOICE_LOOP_NEW = (
    '\tfloat source[2][FRAME];\n'
    '\tint count = 0;\n'
    '\tstatic_assert(FRAME == jet2audio::POSITIONS);\n'
    '\tif (jet2_voice) {   // [jet2/port/audio] the 32 samples at once (sinc_frame.h)\n'
    '\t\tcount = jet2audio::ResampleFrame(b, region, kernel.table.data(), kernel.taps, kernel.half, step, source,\n'
    '\t\t\tjet2audio::Wanted(b, Is3D(b), XboxDsp() != 0), DecodeBlock);\n'
    '\t} else for (; count < FRAME; count++) {\n')


def host_edits():
    return [
        (FILE, '#include "../audio/listener_marks.h"\n',
         '#include "../audio/listener_marks.h"\n'
         '#include "../audio/mixer_switches.h"\n'
         '#include "../audio/sinc_frame.h"\n'
         '#include "../audio/awake_voices.h"\n'
         '#include "../audio/gain_ramp.h"\n', 1, "the mixer's faster ways"),
        # the loops after a voice's samples, in vector registers
        (FILE, 'void MixVoice(Buffer & b, float bins[BINS][FRAME], float placed[spatial::MAX_CHANNELS][FRAME]) {\n',
         'void MixVoice(Buffer & b, float bins[BINS][FRAME], float placed[spatial::MAX_CHANNELS][FRAME]) {\n'
         '\tconst bool jet2_bus = jet2audio::m33::bus.on();   // [jet2/port/audio]\n'
         '\tstatic_assert(FRAME == jet2audio::RAMP_SAMPLES);\n', 1, 'one look at the switch a voice'),
        (FILE, '\t\tfor (int i = 0; i < FRAME; i++) {\n\t\t\tfloat in = source[0][i];\n',
         '\t\tif (jet2_bus && !xbox)   // [jet2/port/audio] the two low passes side by side\n'
         '\t\t\tjet2audio::LowPasses(source[0], b.directState, b.reverbState, directA, reverbA, direct, reverb);\n'
         '\t\telse for (int i = 0; i < FRAME; i++) {\n\t\t\tfloat in = source[0][i];\n', 1, "a 3D voice's low passes"),
        (FILE, '\t\t\tfor (int i = 0; i < FRAME; i++) {\n\t\t\t\tgain += delta;\n'
         '\t\t\t\tsound[i] = direct[i] * gain;\n\t\t\t}\n',
         '\t\t\tif (jet2_bus)   // [jet2/port/audio]\n'
         '\t\t\t\tjet2audio::RampInto(sound, direct, gain, delta);\n'
         '\t\t\telse for (int i = 0; i < FRAME; i++) {\n\t\t\t\tgain += delta;\n'
         '\t\t\t\tsound[i] = direct[i] * gain;\n\t\t\t}\n', 1, "a placed sound's volume"),
        (FILE, '\t\tfor (int i = 0; i < FRAME; i++) {\n\t\t\tgain += delta;\n\t\t\tto[i] += from[i] * gain;\n\t\t}\n',
         '\t\tif (jet2_bus)   // [jet2/port/audio]\n'
         '\t\t\tjet2audio::AddRamp(to, from, gain, delta);\n'
         '\t\telse for (int i = 0; i < FRAME; i++) {\n\t\t\tgain += delta;\n\t\t\tto[i] += from[i] * gain;\n\t\t}\n',
         1, "a voice's volume into a mix bin"),
        # the limiter while nothing is to be turned down
        (FILE, '\tfor (int i = 0; i < FRAME; i++) {\n\t\tfloat peak = 0.0f;\n',
         '\t// [jet2/port/audio] a frame with nothing to turn down is made at once\n'
         '\tconst bool jet2_quiet = jet2audio::m33::bus.on() && channels == 2 && !s_statsOn\n'
         '\t\t&& jet2audio::QuietLimiter(out, mix, delayed, wanted, limiterAt, limiterGain, MASTER, CEILING);\n'
         "\t// else the loop, which follows the lowest wanted gain instead of looking for it at every sample\n"
         '\tconst bool jet2_follow = jet2audio::m33::bus.on();\n'
         '\tfloat jet2_lowest = jet2_follow && !jet2_quiet ? jet2audio::Lowest64(wanted) : 1.0f;\n'
         '\tfor (int i = jet2_quiet ? FRAME : 0; i < FRAME; i++) {\n\t\tfloat peak = 0.0f;\n', 1,
         'the limiter with nothing to do'),
        (FILE, '\t\twanted[limiterAt] = peak > CEILING ? CEILING / peak : 1.0f;\n',
         '\t\tconst float jet2_gone = wanted[limiterAt];   // [jet2/port/audio]\n'
         '\t\twanted[limiterAt] = peak > CEILING ? CEILING / peak : 1.0f;\n'
         '\t\tif (jet2_follow) jet2audio::FollowLowest(jet2_lowest, jet2_gone, wanted[limiterAt], wanted);\n', 1,
         'the lowest wanted gain kept up to date'),
        (FILE, '\t\tlowest = jet2audio::Lowest64(wanted);\n',
         '\t\tlowest = jet2_follow ? jet2_lowest : jet2audio::Lowest64(wanted);   // [jet2/port/audio]\n', 1,
         'and used'),
        # host/spatial.cpp: a speaker's ramp, and the game's six channels into two
        ('spatial.cpp', '#include "hrtf.h"\n',
         '#include "hrtf.h"\n'
         '#include "../audio/mixer_switches.h"\n'
         '#include "../audio/gain_ramp.h"\n', 1, "the mixer's faster ways"),
        ('spatial.cpp', '\tfor (int c = 0; c < s_channels; c++) {\n\t\tfloat gain = fresh ? gains[c]',
         '\tstatic_assert(FRAME == jet2audio::RAMP_SAMPLES);\n'
         '\tconst bool jet2_bus = jet2audio::m33::bus.on();   // [jet2/port/audio]\n'
         '\tfor (int c = 0; c < s_channels; c++) {\n\t\tfloat gain = fresh ? gains[c]', 1, 'one look at the switch a sound'),
        ('spatial.cpp', '\t\tfor (int i = 0; i < FRAME; i++) {\n\t\t\tgain += step;\n\t\t\tto[i] += in[i] * gain;\n\t\t}\n',
         '\t\tif (jet2_bus)   // [jet2/port/audio]\n'
         '\t\t\tjet2audio::AddRamp(to, in, gain, step);\n'
         '\t\telse for (int i = 0; i < FRAME; i++) {\n\t\t\tgain += step;\n\t\t\tto[i] += in[i] * gain;\n\t\t}\n',
         1, "a placed sound into a speaker"),
        ('spatial.cpp', "\t\t// channel left out\n",
         '\t\t// channel left out\n'
         '\t\tif (jet2audio::m33::bus.on()) {   // [jet2/port/audio] the same, four samples at a time\n'
         '\t\t\tjet2audio::FoldBed(&speakers[0][0], out[0], out[1], ROOT_HALF);\n'
         '\t\t\treturn;\n'
         '\t\t}\n', 1, "the game's six channels into two"),
        # the walk over the voices that can need it
        (FILE, '\t\tEnterCriticalSection(&s_lock);\n\t\tInterlockedDecrement(&s_waiting);\n',
         '\t\tEnterCriticalSection(&s_lock);\n'
         '\t\tInterlockedDecrement(&s_waiting);\n'
         '\t\tjet2audio::VoicesChanged();   // [jet2/port/audio] the list or a buffer changes under this lock\n', 1,
         'the mixer looks at every buffer again'),
        (FILE, '\tfor (size_t i = 0; i < s_buffers.size(); i++) {\n\t\tBuffer * b = s_buffers[i];\n',
         '\tstatic jet2audio::AwakeVoices<Buffer> s_awake;   // [jet2/port/audio] the buffers that can need a look\n'
         '\tconst bool jet2_awake = jet2audio::m33::walk.on();\n'
         '\tconst std::vector<Buffer *> * jet2_walk = jet2_awake ? &s_awake.of(s_buffers) : &s_buffers;\n'
         '\tfor (size_t i = 0; i < jet2_walk->size(); i++) {\n'
         '\t\tBuffer * b = (*jet2_walk)[i];\n', 1, 'the voices to look at'),
        (FILE, '\t\t\ti = (size_t)-1;   // the list may have changed\n',
         '\t\t\ti = (size_t)-1;   // the list may have changed\n'
         '\t\t\tif (jet2_awake) jet2_walk = &s_awake.of(s_buffers);   // [jet2/port/audio]\n', 1,
         'and those again after a waiter'),
        # the history with its first frames a second time behind it (source_frames.h), which both ways write
        (FILE, '\tfloat history[2][HISTORY] = {};\n',
         '\tfloat history[2][HISTORY + jet2audio::HISTORY_MIRROR] = {};\n', 1, 'room for the copy'),
        (FILE, '\tstatic_assert(KERNEL_TAPS * 4 <= HISTORY / 2);\n',
         '\tstatic_assert(KERNEL_TAPS * 4 <= HISTORY / 2);\n'
         '\tstatic_assert(HISTORY == jet2audio::HISTORY_FRAMES && KERNEL_TAPS * 4 <= jet2audio::HISTORY_MIRROR);\n', 1,
         'the copy holds the longest window'),
        (FILE, '\tb.history[0][b.taken & (HISTORY - 1)] = left;\n\tb.history[1][b.taken & (HISTORY - 1)] = right;\n',
         '\tjet2audio::PutFrame(b.history, b.taken, left, right);   // [jet2/port/audio] and the copy\n', 1,
         'a frame taken one at a time'),
        # a voice's block at once
        (FILE, '\tif (!b.decodedFrom.still(b.data, b.bytes, b.block, b.channels)) b.block = -1;\n',
         '\tconst bool jet2_voice = jet2audio::m33::voice.on();   // [jet2/port/audio] read once: one way a block\n'
         '\tif (!(jet2_voice ? b.decodedFrom.stillWords(b.data, b.bytes, b.block, b.channels)\n'
         '\t                 : b.decodedFrom.still(b.data, b.bytes, b.block, b.channels))) b.block = -1;\n', 1,
         "the decoded block's bytes compared in words"),
        (FILE, _VOICE_LOOP_OLD, _VOICE_LOOP_NEW, 1, "the voice's samples"),
        (FILE, 'constexpr float OBJECT_LEVEL = 0.7f;\n',
         'constexpr float OBJECT_LEVEL = 0.7f;\n'
         "uint32_t s_jet2Written;   // [jet2/port/audio] a bit for every bin a voice has written in this block\n", 1,
         'the bins written'),
        (FILE, 'bool s_statsOn;\n',
         'bool s_statsOn;\n'
         'int s_jet2Silent, s_jet2OwnRate;   // [jet2/port/audio] voice blocks unheard, and at the source\'s own rate\n',
         1, 'what the mixer could leave out'),
        (FILE, '\t\tif (s_statsOn) (Is3D(*b) ? s_stats.voices3D : s_stats.voices)++;\n',
         '\t\tif (s_statsOn) (Is3D(*b) ? s_stats.voices3D : s_stats.voices)++;\n'
         '\t\tif (s_statsOn) {   // [jet2/port/audio]\n'
         '\t\t\tif (jet2audio::Silent(*v)) s_jet2Silent++;\n'
         "\t\t\tif (v->pitchRegister == 0 && v->fraction == 0.0) s_jet2OwnRate++;\n"
         '\t\t}\n', 1, 'the voices it could leave out'),
        # the bins the voices wrote, for the direct path
        (FILE, '\tmemset(bins, 0, sizeof bins);\n',
         '\tmemset(bins, 0, sizeof bins);\n'
         '\ts_jet2Written = 0;   // [jet2/port/audio] no voice has written a bin\n', 1, 'no bin written yet'),
        (FILE, '\t\tfloat * to = bins[bin];\n',
         '\t\ts_jet2Written |= 1u << bin;   // [jet2/port/audio]\n'
         '\t\tfloat * to = bins[bin];\n', 1, 'a bin written'),
        (FILE, '\t\tran = jet2audio::sound::Direct(',
         '\t\tconst bool jet2_direct = jet2audio::m33::direct.on();   // [jet2/port/audio]\n'
         '\t\tran = jet2audio::sound::Direct(', 1, 'one look at the switch'),
        (FILE, '\t\t\tSCRATCH_DELAYS, s_listenerI3dl2.room);\n',
         '\t\t\tSCRATCH_DELAYS, s_listenerI3dl2.room, jet2_direct ? s_jet2Written : 0xFFFFFFFFu, jet2_direct);\n', 1,
         'the direct path, told which bins were written'),
        (FILE, '\t\t\ts_stats = {};\n',
         '\t\t\tHostLog("sound: %.1f voices unheard and %.1f at their own rate, of those a frame",\n'
         '\t\t\t\t(double)s_jet2Silent / s_stats.frames, (double)s_jet2OwnRate / s_stats.frames);\n'
         '\t\t\ts_jet2Silent = s_jet2OwnRate = 0;\n'
         '\t\t\ts_stats = {};\n', 1, 'what the mixer could leave out, in the log'),
    ]
