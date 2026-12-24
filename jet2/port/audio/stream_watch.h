// What the log says of CRI's ADX streams (music, voice lines): a stream that ends, errors, goes without data, or that
// CRI's own checks stop or restart. CRI says none of it: its recovery clears the error before the game reads it, so the
// music just stops. Called from the port's edits of CRI's sources (audio/sound_patches.py GAME_EDITS), C ABI. At most
// one line a second: a line that says the stream is in trouble waits for its turn, the others are counted on the next.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// ADXT_StartFname opened `name` on the handle, or could not open it.
void jet2_stream_opened(const void *adxt, const char *name);
void jet2_stream_open_failed(const void *adxt, const char *name);
// CRI's server, once for every handle at every tick (ADXT_ExecErrChk): its status, error code and loops so far, and
// for how many ticks its input has been short of data and its decoder has made nothing.
void jet2_stream_watch(const void *adxt, int status, int error, int loops, int short_ticks, int stall_ticks);
// CRI's checks act on the stream for `reason`: restarting it from the start, or else stopping it.
void jet2_stream_recovered(const void *adxt, const char *reason, int restart, int status, int error, int loops);

// The clock the lines are timed with, in microseconds (sound_glue.cpp on the Vita, the test on the PC).
unsigned long long jet2_stream_now_us(void);

#ifdef __cplusplus
}
#endif
