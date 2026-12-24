// Plays looping music through CRI's real library (the patched copy the port builds) for hours of simulated time, set
// up and driven as the game's stream manager does it (CTrtADXStreamManagerXbox.cpp): two music handles that hand over
// to each other, voice lines on two more, pauses, volume changes, on CRI's own thread at every vblank while the game's
// thread runs its ticks, several at once after a slow frame. A song the game did not stop must still be playing.
// Then the lines the port adds to the log (audio/stream_watch.h) for music that is in trouble.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

typedef int Sint32;
typedef short Sint16;

#include "adx_file.h"
#include "fake_console.h"

#include "calc_work.h"

typedef struct _adx_talk *ADXT;

extern "C" {
void initAdxDevices(Sint32 *settings);
void ADXXB_SetupSound(Sint32 direct_sound);
void ADXM_SetupThrd_MAYBE(void *priorities);
void AdxxbSetupThrd(void);
Sint32 SVM_ExecSvrVsync0(void);
void adxm_lock(void);
void adxm_unlock(void);
ADXT ADXT_Create(Sint32 max_channels, void *work, Sint32 work_size);
void ADXT_SetAutoRcvr(ADXT adxt, Sint32 mode);
void ADXT_SetLpFlg(ADXT adxt, Sint32 flag);
void ADXT_Stop(ADXT adxt);
void ADXT_StartFname(ADXT adxt, const char *name);
void ADXT_Pause(ADXT adxt, Sint32 sw);
void ADXT_SetOutVol(ADXT adxt, Sint32 volume);
Sint32 ADXT_GetNumSmplObuf(ADXT adxt, Sint32 channel);
Sint32 ADXT_GetStat(ADXT adxt);
Sint32 ADXT_GetErrCode(ADXT adxt);
void cvFsEntryErrFunc(void (*func)(void *obj), void *obj);
}

namespace {

constexpr int64_t kTick = 16667;

struct Scenario {
    const char *name;
    bool uneven;
    int starve_every_s;  // every so often CRI's thread is taken: it runs once in starve_share vblanks,
    int starve_for_s;    // and reads take up to slow_read_ms
    int starve_share;
    int slow_read_ms;
    int minutes;
    uint32_t seed;
};

const Scenario *g_scenario;
int64_t g_starved_until;

// CRI's vsync thread, as AdxmVsyncProc runs the server (the critical section is the fake's doing).
void server() {
    const Scenario &s = *g_scenario;
    if (s.uneven && fake::random_below(100) < 3) return;  // a vblank missed
    if (fake::now_us() < g_starved_until && fake::random_below(s.starve_share) != 0) return;
    SVM_ExecSvrVsync0();
}

struct Stream {
    ADXT adxt = nullptr;
    bool wanted = false;  // started by the game, and not stopped or ended by it
    bool loop = false;
    int64_t started = 0;
    int64_t stop_at = 0;  // the game stops it then (0: not by itself)
};

Stream g_streams[4];

void start(Stream &s, const char *name, bool loop) {
    ADXT_SetLpFlg(s.adxt, loop ? 1 : 0);
    ADXT_Stop(s.adxt);
    ADXT_StartFname(s.adxt, name);
    s.wanted = true;
    s.loop = loop;
    s.started = fake::now_us();
    s.stop_at = 0;
}

void stop(Stream &s) {
    ADXT_Stop(s.adxt);
    s.wanted = false;
}

bool run(const Scenario &scenario) {
    g_scenario = &scenario;
    g_starved_until = 0;
    fake::seed(scenario.seed);
    fake::set_read_latency(2000, scenario.uneven ? 120000 : 10000);
    fake::set_open_latency(scenario.uneven ? 30000 : 3000);
    for (Stream &s : g_streams) stop(s);

    const char *songs[2] = {"song.adx", "other.adx"};
    int music = 0, paused_until_tick = 0;
    start(g_streams[music], songs[0], true);
    int64_t tick_time = fake::now_us();
    const int64_t begin = tick_time, end = begin + (int64_t)scenario.minutes * 60 * 1000000;
    int64_t next_starve = begin + (int64_t)scenario.starve_every_s * 1000000, last_read_at = begin;
    uint64_t reads = fake::reads_done();
    const fake::SoundCounts before = fake::sound_counts();
    bool paused = false;

    for (long tick = 1; fake::now_us() < end; tick++) {
        // the frame: usually one tick on time, sometimes a slow one and the ticks it owes at once
        tick_time += kTick;
        if (scenario.uneven && fake::random_below(100) < 5) tick_time += kTick * (1 + fake::random_below(3));
        if (scenario.uneven && fake::random_below(3000) == 0) tick_time += fake::random_below(1000000);
        if (scenario.uneven && fake::random_below(3000) == 0)
            fake::stall_mixer_until(fake::now_us() + fake::random_below(1000000));
        if (scenario.starve_every_s && fake::now_us() >= next_starve) {
            g_starved_until = fake::now_us() + (int64_t)scenario.starve_for_s * 1000000;
            next_starve = g_starved_until + (int64_t)scenario.starve_every_s * 1000000;
            fake::set_read_latency(scenario.slow_read_ms * 500LL, scenario.slow_read_ms * 1000LL);
        } else if (g_starved_until && fake::now_us() >= g_starved_until) {
            g_starved_until = 0;
            fake::set_read_latency(2000, scenario.uneven ? 120000 : 10000);
        }
        fake::advance_to(tick_time);

        // the game's sound calls of one tick
        const int64_t now = fake::now_us();
        if (!paused && fake::random_below(60 * 60) == 0) {  // about once a minute: another song takes over
            const int next = music ^ 1;
            start(g_streams[next], songs[next], true);
            g_streams[music].stop_at = now + 1000000;
            music = next;
        }
        Stream &voice = g_streams[2 + fake::random_below(2)];
        if (fake::random_below(60 * 4) == 0) start(voice, "voice.adx", false);
        if (voice.wanted && fake::random_below(60 * 10) == 0) stop(voice);
        if (!paused && fake::random_below(60 * 90) == 0) {
            paused = true;
            paused_until_tick = tick + 30 + fake::random_below(600);
            ADXT_Pause(g_streams[0].adxt, 1);
            ADXT_Pause(g_streams[1].adxt, 1);
        }
        if (paused && tick >= paused_until_tick) {
            paused = false;
            ADXT_Pause(g_streams[0].adxt, 0);
            ADXT_Pause(g_streams[1].adxt, 0);
        }
        for (Stream &s : g_streams) {
            if (s.stop_at && now >= s.stop_at) stop(s), s.stop_at = 0;
            const Sint32 stat = ADXT_GetStat(s.adxt), error = ADXT_GetErrCode(s.adxt);
            ADXT_GetNumSmplObuf(s.adxt, 0);
            ADXT_SetOutVol(s.adxt, -(Sint32)fake::random_below(100));
            if (s.wanted && s.loop && (stat == 0 || stat >= 4 || error != 0)) {
                printf("%s: the music ended %.1f s after it started (%.1f s in): stat %d, error %d\n", scenario.name,
                       (now - s.started) / 1e6, (now - begin) / 1e6, stat, error);
                return false;
            }
            if (s.wanted && !s.loop && stat >= 5) s.wanted = false;
        }
        if (fake::reads_done() != reads) reads = fake::reads_done(), last_read_at = now;
        if (!paused && now - last_read_at > 60 * 1000000) {
            printf("%s: no read has finished for 60 s (%.1f s in)\n", scenario.name, (now - begin) / 1e6);
            return false;
        }
    }
    const fake::SoundCounts after = fake::sound_counts();
    printf("%s: %d min, %.3f s of the sound repeated from the buffers\n", scenario.name, scenario.minutes,
           (after.stale - before.stale) / 44100.0);
    return true;
}

// The one line with `piece` since `from`, or nothing.
const fake::LogLine *line_with(const char *piece, size_t from) {
    const std::vector<fake::LogLine> &lines = fake::log_lines();
    for (size_t i = from; i < lines.size(); i++)
        if (lines[i].text.find(piece) != std::string::npos) return &lines[i];
    return nullptr;
}

void play_on(int64_t seconds) {
    for (const int64_t end = fake::now_us() + seconds * 1000000; fake::now_us() < end;) {
        fake::advance_to(fake::now_us() + kTick);
        for (Stream &s : g_streams) ADXT_GetStat(s.adxt);
    }
}

// What the log must say when the music is in trouble: each case on the handle and with the recovery of the game's.
bool run_lines() {
    static const Scenario quiet = {"lines", false, 0, 0, 0, 0, 0, 9};
    g_scenario = &quiet;
    g_starved_until = 0;
    fake::seed(quiet.seed);
    fake::set_read_latency(2000, 4000);
    fake::set_open_latency(1000);
    for (Stream &s : g_streams) stop(s);
    bool ok = true;
    const auto expect = [&ok](const char *piece, size_t from) {
        if (line_with(piece, from)) return;
        printf("lines: no line with '%s'\n", piece);
        ok = false;
    };

    // handle 1 (autorecover 1, stops): reads take 12 s
    size_t from = fake::log_lines().size();
    start(g_streams[1], "song.adx", true);
    play_on(3);
    fake::set_read_latency(12 * 1000000, 12 * 1000000);
    play_on(10);
    expect("stream song.adx has had no data for 2 s", from);
    expect("stream song.adx stopped by CRI (no data for 5 s): status 3", from);
    if (ADXT_GetStat(g_streams[1].adxt) != 0) printf("lines: handle 1 was not stopped\n"), ok = false;
    stop(g_streams[1]);
    fake::set_read_latency(2000, 4000);
    play_on(15);

    // CRI's thread kept off the core for longer than the sound's buffers hold
    from = fake::log_lines().size();
    start(g_streams[0], "song.adx", true);
    play_on(3);
    g_starved_until = fake::now_us() + 2000000;
    static const Scenario taken = {"lines", false, 0, 0, 1000000, 0, 0, 9};
    g_scenario = &taken;
    play_on(4);
    g_scenario = &quiet;
    expect("stream song.adx was not served for", from);

    // a voice line that ends, and a name with no file
    play_on(2);
    from = fake::log_lines().size();
    start(g_streams[2], "voice.adx", false);
    play_on(6);
    expect("stream voice.adx ended: status 5, error 0", from);
    start(g_streams[3], "missing.adx", false);
    play_on(2);
    expect("stream missing.adx could not be opened", from);
    for (Stream &s : g_streams) stop(s);

    const std::vector<fake::LogLine> &lines = fake::log_lines();
    int64_t last = -1000000;
    for (const fake::LogLine &line : lines) {
        if (line.text.compare(0, 14, "sound: stream ") != 0) continue;
        if (line.at - last < 1000000) printf("lines: two lines within a second\n"), ok = false;
        last = line.at;
    }
    printf("lines: %s\n", ok ? "as expected" : "wrong");
    return ok;
}

// The song to play: one the test makes, or with JSRF_DISC and JSRF_SONG one of the user's disc, read at run time.
bool add_songs() {
    // 1000 blocks (0.7 s) of intro, then a 29 s loop
    fake::add_file("other.adx", make_adx(500, 20000));
    fake::add_file("voice.adx", make_voice(3000));  // 2.2 s
    const char *disc = getenv("JSRF_DISC"), *song = getenv("JSRF_SONG");
    if (!disc || !song) {
        fake::add_file("song.adx", make_adx(1000, 41000));
        return true;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/Media/Z_ADX/BGM/%s.adx", disc, song);
    FILE *file = fopen(path, "rb");
    if (!file) {
        printf("cannot open %s\n", path);
        return false;
    }
    std::vector<uint8_t> bytes;
    uint8_t part[65536];
    size_t n;
    while ((n = fread(part, 1, sizeof part, file)) > 0) bytes.insert(bytes.end(), part, part + n);
    fclose(file);
    fake::add_file("song.adx", std::move(bytes));
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    fake::seed(7);
    if (!add_songs()) return 1;

    initAdxDevices(nullptr);
    // CRI's file system calls its error function with the message it was given left where x86 finds it (a tail call
    // on the Xbox); the game's handler would read it. Every file size asked for raises one ("not in cache").
    cvFsEntryErrFunc([](void *) {}, nullptr);
    ADXXB_SetupSound(1);
    ADXM_SetupThrd_MAYBE(nullptr);
    AdxxbSetupThrd();
    const int recover[4] = {2, 1, 1, 2};
    for (int i = 0; i < 4; i++) {
        const Sint32 size = ADXT_CALC_WORK(2, ADXT_PLY_STM, (i == 0 ? 16 : 4), 44100);
        g_streams[i].adxt = ADXT_Create(2, malloc(size), size);
        ADXT_SetAutoRcvr(g_streams[i].adxt, recover[i]);
    }
    fake::set_server(server);

    const Scenario scenarios[] = {
        {"even", false, 0, 0, 0, 0, 120, 1},
        {"uneven", true, 0, 0, 0, 0, 120, 2},
        {"uneven again", true, 0, 0, 0, 0, 120, 3},
        {"starved", false, 40, 3, 4, 200, 60, 4},
        {"starved long", true, 40, 12, 20, 1500, 60, 5},
        {"starved hard", true, 40, 20, 3, 800, 60, 6},
    };
    bool ok = true;
    for (const Scenario &scenario : scenarios) {
        if (argc > 1 && strcmp(argv[1], scenario.name) != 0) continue;
        ok = run(scenario) && ok;
    }
    if (argc <= 1 || strcmp(argv[1], "lines") == 0) ok = run_lines() && ok;
    return ok ? 0 : 1;
}
