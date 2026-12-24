"""The port's edits of Jet2's host/sound.cpp (build/config.py PATCH_LISTS): the effects processor is the port's engine
(audio/gp_engine.h) with a direct path around it while its effects are idle (audio/effects_path.h), the mixer thread
calls the port's hooks (audio/sound_port.h), its busiest float loops are vector ones (audio/mixer_math.h), and a voice
keeps its decoded ADPCM block and pitch step while they stay the same (audio/voice_cache.h), and the resampler's
kernel fits the first level cache (audio/resampler.h). Applied after the edits of build/edits.py, on the build's copy
of the file."""

FILE = 'sound.cpp'


def host_edits():
    return [
        (FILE, '#include "dsp56300.h"\n',
         '#include "../audio/gp_engine.h"   // found through -Ijet2/port/include\n'
         '#include "../audio/sound_port.h"\n'
         '#include "../audio/mixer_math.h"\n'
         '#include "../audio/voice_cache.h"\n'
         '#include "../audio/resampler.h"\n'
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
        # the direct path, or the engine and then its verdict on the direct path
        (FILE, '\t\tServiceStateLoad();\n\t\tuint32_t * x = &s_gp->x[0x1400];\n',
         '\t\tServiceStateLoad();\n'
         '\t\tran = jet2audio::sound::Direct(&bins[0][0], &speakers[0][0], *s_gp,\n'
         '\t\t\ts_reverbIndex >= s_effects.size() ? 0\n'
         '\t\t\t\t: s_effects[s_reverbIndex].stateWord + offsetof(ReverbParams, reflectionsOutputGain) / 4,\n'
         '\t\t\tSCRATCH_DELAYS, s_listenerI3dl2.room);\n'
         '\t\tif (!ran) {\n'
         '\t\tuint32_t * x = &s_gp->x[0x1400];\n', 1, 'the direct path'),
        (FILE, '\t\ts_stats.instructions += s_gp->executed - before;\n',
         '\t\ts_stats.instructions += s_gp->executed - before;\n'
         '\t\tif (ran) jet2audio::sound::EngineRan(&bins[0][0], &speakers[0][0]);\n'
         '\t\t}\n', 1, 'the direct path'),
        (FILE, '\ts_gp->Reset();\n', '\ts_gp->Reset();\n\tjet2audio::sound::ImageLoaded();\n', 1,
         'a new effects image'),
        (FILE, '\treturn SetEffectData(index, offset, data, bytes, (apply & 1) != 0) ? S_OK : 0x88780032;\n',
         '\tjet2audio::sound::EffectDataWritten();\n'
         '\treturn SetEffectData(index, offset, data, bytes, (apply & 1) != 0) ? S_OK : 0x88780032;\n', 1,
         "the game's writes of effects' parameters"),
        (FILE, '\tEnterCriticalSection(&s_lock);\n\tfor (Buffer * b : s_buffers) {\n\t\tif (!b->playing',
         '\tEnterCriticalSection(&s_lock);\n\tjet2audio::sound::LockTaken();\n\tfor (Buffer * b : s_buffers) {\n\t\tif (!b->playing',
         1, 'timing'),
        # The game takes this lock for every sound call, and the mixer held it for all the voices of a block: 0.3 to
        # 0.75 ms of each 0.67 in a crowd. The game slept until it was free: 1.8 ms a frame (Razor, the market of
        # Dogenzaka Hill, 2026-12-24). It now waits for one voice at most.
        (FILE, '\tfor (Buffer * b : s_buffers) {\n\t\tif (!b->playing || !b->data || (b->flags & SUBMIX)) continue;\n',
         '\tstatic DWORD round;   // [jet2/port/audio] of this block, never 0: a voice is mixed once in it\n'
         '\tif (!++round) round = 1;\n'
         '\tfor (size_t i = 0; i < s_buffers.size(); i++) {\n'
         '\t\tBuffer * b = s_buffers[i];\n'
         '\t\tif (b->jet2_mixed == round) continue;\n'
         '\t\tif (!b->playing || !b->data || (b->flags & SUBMIX)) continue;\n', 1, 'a walk that can start again'),
        (FILE, '\t\tMixVoice(*b, bins, mix);\n', '\t\tb->jet2_mixed = round;\n\t\tMixVoice(*b, bins, mix);\n', 1,
         'a voice is mixed once a block'),
        (FILE, '\t\tif (s_statsOn) (Is3D(*b) ? s_stats.voices3D : s_stats.voices)++;\n',
         '\t\tif (s_statsOn) (Is3D(*b) ? s_stats.voices3D : s_stats.voices)++;\n'
         '\t\tif (s_waiting) {\n'
         '\t\t\tLeaveCriticalSection(&s_lock);\n'
         '\t\t\tjet2audio::sound::LetLockWaiterIn(&s_waiting);\n'
         '\t\t\tEnterCriticalSection(&s_lock);\n'
         '\t\t\ti = (size_t)-1;   // the list may have changed\n'
         '\t\t}\n', 1, 'the lock between two voices'),
        # build/edits.py's Sleep(1) here costs a millisecond or more whenever the game is in a sound call
        (FILE, '\twhile (s_waiting) Sleep(1);   // SwitchToThread does not give way to a lower-priority thread here\n',
         '\twhile (s_waiting) jet2audio::sound::YieldToLockWaiter();\n', 1, 'a shorter yield to the lock'),
        (FILE, '\tk.taps = 2 * k.half;\n', '\tk.taps = 2 * k.half;\n\tjet2audio::sound::ResamplerTableBuilt(step, k.taps);\n', 1,
         'timing'),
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
        # what a voice keeps between mix blocks of 32 samples (audio/voice_cache.h): Jet2 decoded its ADPCM block again
        # and called pow for its pitch in every one, 1,500 times a second a voice
        (FILE, '\tlong long block = -1;\n\tSHORT decoded[64][2];\n',
         '\tlong long block = -1;\n\tSHORT decoded[64][2];\n'
         '\tjet2audio::DecodedFrom decodedFrom;   // [jet2/port/audio] the bytes that block was decoded from\n'
         '\tjet2audio::PitchStep pitchStep;       // [jet2/port/audio] the step of the last pitch register\n'
         '\tDWORD jet2_mixed = 0;                 // [jet2/port/audio] the block (Frame\'s round) it was mixed in last\n', 1,
         'what a voice keeps between mix blocks'),
        (FILE, '\tconst BYTE * source = b.data + (size_t)block * 36 * b.channels;\n'
         '\tint channels = b.channels > 2 ? 2 : b.channels;\n',
         '\tconst BYTE * source = b.data + (size_t)block * 36 * b.channels;\n'
         '\tint channels = b.channels > 2 ? 2 : b.channels;\n'
         '\tb.decodedFrom.remember(source, b.channels);\n', 1, "the decoded block's source bytes"),
        (FILE, '\tb.block = -1;  // the data may have been written since\n'
         '\tdouble step = pow(2.0, b.pitchRegister / 4096.0);\n',
         '\t// the data may have been written since: [jet2/port/audio] the decoded block is kept while its bytes are '
         'the same\n'
         '\tif (!b.decodedFrom.still(b.data, b.bytes, b.block, b.channels)) b.block = -1;\n'
         '\tdouble step = b.pitchStep.of(b.pitchRegister);\n', 1,
         'no decode of the same bytes and no pow of the same register'),
        # the resampler's kernel in the first level cache (audio/resampler.h)
        (FILE, 'constexpr int SINC_PHASES = 512, HISTORY = 512;',
         'constexpr int SINC_PHASES = jet2audio::RESAMPLER_PHASES, HISTORY = 512;', 1, 'fewer phases of the kernel'),
        (FILE, 'constexpr int KERNEL_TAPS = 64;\nconstexpr double KERNEL_BETA = 8.0, KERNEL_CUTOFF = 0.91;\n',
         'constexpr int KERNEL_TAPS = jet2audio::RESAMPLER_TAPS;   // [jet2/port/audio] resampler.h says why not 64\n'
         'constexpr double KERNEL_BETA = jet2audio::RESAMPLER_BETA, KERNEL_CUTOFF = jet2audio::RESAMPLER_CUTOFF;\n', 1,
         'a shorter kernel'),
        (FILE, '\tk.half = (int)ceil(KERNEL_TAPS / 2 * stretch);\n',
         '\tk.half = jet2audio::ResamplerHalf(KERNEL_TAPS, stretch);\n', 1, 'whole vectors of taps'),
        (FILE, 'float Attenuation(WORD value) { return value >= 0xFFF ? 0.0f : powf(10.0f, value / (64.0f * -20.0f)); }\n',
         'float Attenuation(WORD value) {\n'
         '\tstatic jet2audio::Attenuations gains;   // [jet2/port/audio] no powf for a register that has not changed\n'
         '\treturn gains.of(value);\n}\n', 1, 'no powf of the same register'),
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


# Lines of the log for CRI's streams (audio/stream_watch.h), in the game's CRI: CRI says nothing when a stream ends,
# and its checks (ADXT_ExecErrChk) stop or restart a stream and clear the error before the game can read it.
_CRI_DECLARATIONS = ('extern void jet2_stream_opened(const void *adxt, const char *name);\n'
                     'extern void jet2_stream_open_failed(const void *adxt, const char *name);\n')
_WATCH_DECLARATIONS = ('extern void jet2_stream_watch(const void *adxt, int status, int error, int loops, int '
                       'short_ticks, int stall_ticks);\n'
                       'extern void jet2_stream_recovered(const void *adxt, const char *reason, int restart, int status, '
                       'int error, int loops);\n')
_OPENED = '\tadxt_start_stm(adxt);\n\tadxt->lnkflg = 0;\n'
_CANT_OPEN = '\tif (adxt->stm == 0) {\n\t\tADXCRS_Unlock();\n'   # the failure branch's start: the CRI lock is held
_STALLED = '\t\t\tif (adxt->autorcvr == 1 || adxt->autorcvr == 2)\n\t\t\t\tADXT_Stop(adxt);\n'
_NO_DATA = ('\t\t\tif (adxt->autorcvr == 1)\n\t\t\t\tADXT_Stop(adxt);\n'
            '\t\t\telse if (adxt->autorcvr == 2)\n\t\t\t\tadxt_RcvrReplay(adxt);\n')
_READ_ERROR = '\tif (adxt->stm != 0 && ADXT_GetStat(adxt->stm) == 4) {\n'
_CHECKED = '\tif (ercode != ercode0)\n\t\tadxt->ercode = ercode;\n'


def _recovered(reason, restart, indent):
    return (f'{indent}if (adxt->autorcvr == 1 || adxt->autorcvr == 2)\n'
            f'{indent}\tjet2_stream_recovered(adxt, "{reason}", {restart}, adxt->stat, ercode, adxt->lpcnt);\n')


GAME_EDITS = [
    ('CRI/adx_tlk2.c', 'void ADXT_StartFname(ADXT adxt, Char8 *fname)\n',
     _CRI_DECLARATIONS + 'void ADXT_StartFname(ADXT adxt, Char8 *fname)\n', 1, 'the hooks of the lines below'),
    ('CRI/adx_tlk2.c', _CANT_OPEN, '\tif (adxt->stm == 0) {\n\t\tjet2_stream_open_failed(adxt, fname);\n\t\tADXCRS_Unlock();\n', 1,
     'a stream that cannot be opened is silent'),
    ('CRI/adx_tlk2.c', _OPENED, '\tjet2_stream_opened(adxt, fname);\n' + _OPENED, 1,
     "the stream's name, for the log"),
    ('CRI/adx_tsvr.c', 'void ADXT_ExecErrChk(ADXT adxt)\n', _WATCH_DECLARATIONS + 'void ADXT_ExecErrChk(ADXT adxt)\n', 1,
     'the hooks of the lines below'),
    ('CRI/adx_tsvr.c', _STALLED, _recovered('decoded nothing for 5 s', 0, '\t\t\t') + _STALLED, 1,
     'the check for a decoder that makes nothing stops the stream'),
    ('CRI/adx_tsvr.c', _NO_DATA, _recovered('no data for 5 s', 'adxt->autorcvr == 2', '\t\t\t') + _NO_DATA, 1,
     'the check for an input without data stops or restarts the stream'),
    ('CRI/adx_tsvr.c', _READ_ERROR, _READ_ERROR + _recovered('read error', 'adxt->autorcvr == 2', '\t\t'), 1,
     'a read error stops or restarts the stream'),
    ('CRI/adx_tsvr.c', _CHECKED,
     _CHECKED + '\tjet2_stream_watch(adxt, adxt->stat, adxt->ercode, adxt->lpcnt, adxt->eshrtcnt, adxt->edeccnt);\n', 1,
     "each tick's look at the stream"),
]
