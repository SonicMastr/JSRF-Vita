"""The port's edits of Jet2's host/sound.cpp (build/config.py PATCH_LISTS): the effects processor is the port's engine
(audio/gp_engine.h), the mixer thread calls the port's hooks (audio/sound_port.h), and its busiest float loops are
vector ones (audio/mixer_math.h). Applied after the edits of
build/edits.py, on the build's copy of the file."""

FILE = 'sound.cpp'


def host_edits():
    return [
        (FILE, '#include "dsp56300.h"\n',
         '#include "../audio/gp_engine.h"   // found through -Ijet2/port/include\n'
         '#include "../audio/sound_port.h"\n'
         '#include "../audio/mixer_math.h"\n'
         'using Dsp56300 = jet2audio::GpEngine;   // the same public surface as host/dsp56300.h\n', 1,
         "the port's effects engine"),
        (FILE, '\tbool muted = getenv("JSRF_MUTE") && atoi(getenv("JSRF_MUTE"));\n',
         '\tjet2audio::sound::StartMixerThread();\n'
         '\tbool muted = getenv("JSRF_MUTE") && atoi(getenv("JSRF_MUTE"));\n', 1,
         "the mixer's floating point mode and options"),
        (FILE, '\t\t\tstarved++;\n', '\t\t\tstarved++;\n\t\t\tjet2audio::sound::Underrun();\n', 1,
         'underruns in the timing report'),
        (FILE, 'void Frame(float * out) {\n', 'void Frame(float * out) {\n\tjet2audio::sound::FrameBegin();\n', 1,
         'timing'),
        (FILE, '\tProcessorLocked processor;\n\tstatic float speakers[6][FRAME];\n',
         '\tjet2audio::sound::EffectsBegin();\n\tProcessorLocked processor;\n\tstatic float speakers[6][FRAME];\n', 1,
         'timing'),
        (FILE, '\t\tif (s_gp->Call(PROCESS_FRAME, FRAME_BUDGET)) {\n',
         '\t\tif (!jet2audio::sound::EffectsEnabled()) {\n'
         '\t\t\t// --sound-effects off (a debugging aid): the dry bins below, the state loads above still served\n'
         '\t\t} else if (s_gp->Call(PROCESS_FRAME, FRAME_BUDGET)) {\n', 1, '--sound-effects off'),
        (FILE, '\tif (!ran) {\n\t\t// no image:',
         '\tjet2audio::sound::EffectsEnd(s_gp ? s_gp->executed : 0);\n\tif (!ran) {\n\t\t// no image:', 1, 'timing'),
        (FILE, '\t\ts_stats.frames++;\n\t}\n}\n',
         '\t\ts_stats.frames++;\n\t}\n\tjet2audio::sound::FrameEnd();\n}\n', 1, 'timing'),
        # the mixer's float loops four at a time (audio/mixer_math.h)
        (FILE, RESAMPLE_OLD, RESAMPLE_NEW, 1, "the resampler's dot products in vectors"),
        (FILE, '\t\tfor (int bin = 0; bin < BINS; bin++)\n'
         '\t\t\tfor (int i = 0; i < FRAME; i++) x[bin * FRAME + i] = (uint32_t)To24(bins[bin][i] * 0.5f) & 0xFFFFFF;\n',
         '\t\tjet2audio::To24Scaled(&bins[0][0], 0.5f, x, BINS * FRAME);\n', 1,
         'the bins to 24 bits in vectors, without a call of lrintf a sample'),
        (FILE, '\t\tfor (float w : wanted) lowest = std::min(lowest, w);\n',
         '\t\tlowest = jet2audio::Lowest64(wanted);\n', 1, "the limiter's look-ahead in vectors"),
    ]


RESAMPLE_OLD = (
    '\t\tfloat left = 0.0f, right = 0.0f;\n'
    '\t\tif (mono) {\n'
    '\t\t\tfor (int tap = 0; tap < kernel.taps; tap++)\n'
    '\t\t\t\tleft += b.history[0][(first + tap) & (HISTORY - 1)] * (now[tap] + (next[tap] - now[tap]) * between);\n'
    '\t\t\tright = left;\n'
    '\t\t} else {\n'
    '\t\t\tfor (int tap = 0; tap < kernel.taps; tap++) {\n'
    '\t\t\t\tfloat w = now[tap] + (next[tap] - now[tap]) * between;\n'
    '\t\t\t\tDWORD i = (DWORD)((first + tap) & (HISTORY - 1));\n'
    '\t\t\t\tleft += b.history[0][i] * w;\n'
    '\t\t\t\tright += b.history[1][i] * w;\n'
    '\t\t\t}\n'
    '\t\t}\n')

RESAMPLE_NEW = (
    '\t\tfloat left, right;\n'
    '\t\tstatic_assert(HISTORY / 2 <= jet2audio::WINDOW_MAX);\n'
    '\t\tif (mono) {\n'
    '\t\t\tleft = right = jet2audio::SincDot(b.history[0], HISTORY - 1, first, now, next, between, kernel.taps);\n'
    '\t\t} else {\n'
    '\t\t\tfloat both[2];\n'
    '\t\t\tjet2audio::SincDot2(b.history[0], b.history[1], HISTORY - 1, first, now, next, between, kernel.taps, both);\n'
    '\t\t\tleft = both[0];\n'
    '\t\t\tright = both[1];\n'
    '\t\t}\n')
