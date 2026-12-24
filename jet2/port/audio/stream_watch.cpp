#include "stream_watch.h"

#include <stdio.h>
#include <string.h>

extern "C" void HostLogLine(const char *line);  // Jet2's host/log.cpp

namespace {

constexpr int kStreams = 16;              // CRI's handle table
constexpr int kShortTicks = 2 * 60;       // 2 s of CRI's 60 Hz server without data: said once
constexpr unsigned long long kLineGap = 1000000;
// The sound's buffers hold 0.37 s (mw_snd.c: 16384 frames): CRI's server away for longer than this is heard, as the
// last of the music over again.
constexpr unsigned long long kServerGap = 350000;

struct Stream {
    const void *adxt = nullptr;
    char name[40] = "?";
    unsigned long long opened = 0, short_since = 0, watched = 0;
    int status = 0, error = 0;
};

Stream s_streams[kStreams];
unsigned long long s_last_line;
int s_dropped;
char s_waiting[200];  // a line of trouble that came within a second of the last line

Stream *find(const void *adxt) {
    for (Stream &stream : s_streams)
        if (stream.adxt == adxt) return &stream;
    for (Stream &stream : s_streams)
        if (!stream.adxt) {
            stream.adxt = adxt;
            stream.opened = jet2_stream_now_us();  // for a stream started by another way than a file name
            return &stream;
        }
    return nullptr;
}

void print(const char *line) {
    char counted[240];
    if (s_dropped) {
        snprintf(counted, sizeof counted, "%s (%d lines not said)", line, s_dropped);
        line = counted;
        s_dropped = 0;
    }
    s_last_line = jet2_stream_now_us();
    HostLogLine(line);
}

void say(const Stream &stream, const char *what, int status, int error, int loops, bool trouble) {
    const unsigned long long now = jet2_stream_now_us();
    char line[200];
    snprintf(line, sizeof line, "sound: stream %s %s: status %d, error %d, %.1f s after its start, %d loops",
             stream.name, what, status, error, (now - stream.opened) / 1e6, loops);
    if (!s_last_line || now - s_last_line >= kLineGap) {
        print(line);
    } else if (trouble && !s_waiting[0]) {
        memcpy(s_waiting, line, sizeof line);
    } else {
        s_dropped++;
    }
}

}  // namespace

extern "C" void jet2_stream_opened(const void *adxt, const char *name) {
    Stream *stream = find(adxt);
    if (!stream) return;
    const char *slash = strrchr(name, '\\');
    snprintf(stream->name, sizeof stream->name, "%s", slash ? slash + 1 : name);
    stream->opened = jet2_stream_now_us();
    stream->short_since = stream->watched = 0;
    stream->status = stream->error = 0;
}

extern "C" void jet2_stream_open_failed(const void *adxt, const char *name) {
    jet2_stream_opened(adxt, name);
    Stream *stream = find(adxt);
    if (stream) say(*stream, "could not be opened", 0, 0, 0, true);
}

extern "C" void jet2_stream_watch(const void *adxt, int status, int error, int loops, int short_ticks,
                                  int stall_ticks) {
    Stream *stream = find(adxt);
    if (!stream) return;
    const unsigned long long now = jet2_stream_now_us();
    if (s_waiting[0] && now - s_last_line >= kLineGap) {
        print(s_waiting);
        s_waiting[0] = 0;
    }
    char what[80];
    if (status == 3 && stream->status == 3 && stream->watched && now - stream->watched > kServerGap) {
        snprintf(what, sizeof what, "was not served for %.1f s", (now - stream->watched) / 1e6);
        say(*stream, what, status, error, loops, true);
    }
    if (status == 5 && stream->status != 5) say(*stream, "ended", status, error, loops, false);
    if (error && error != stream->error) say(*stream, "has an error", status, error, loops, true);
    // CRI counts only for a stream that is starting or playing; after its checks stop one, a count is left over.
    const bool active = status >= 1 && status <= 3;
    if (!active) short_ticks = stall_ticks = 0;
    if (!stream->short_since && (short_ticks >= kShortTicks || stall_ticks >= kShortTicks)) {
        stream->short_since = now;
        say(*stream, short_ticks >= kShortTicks ? "has had no data for 2 s" : "has decoded nothing for 2 s", status,
            error, loops, true);
    } else if (stream->short_since && !short_ticks && !stall_ticks && status == 3) {
        snprintf(what, sizeof what, "plays again after %.1f s more", (now - stream->short_since) / 1e6);
        stream->short_since = 0;
        say(*stream, what, status, error, loops, false);
    }
    if (!active) stream->short_since = 0;
    stream->status = status;
    stream->error = error;
    stream->watched = now;
}

extern "C" void jet2_stream_recovered(const void *adxt, const char *reason, int restart, int status, int error,
                                      int loops) {
    Stream *stream = find(adxt);
    if (!stream) return;
    char what[80];
    snprintf(what, sizeof what, "%s by CRI (%s)", restart ? "restarted" : "stopped", reason);
    say(*stream, what, status, error, loops, true);
    stream->short_since = 0;
}
