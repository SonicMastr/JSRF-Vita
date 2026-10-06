// Spec M6 §1 criterion 4 (integration_audio): golden audio. One deterministic unpaced run of
// tests/integration/inputs/new_game.txt from a warm snapshot (deterministic_run.h), muted, with --audio-dump. The dump
// must be a 48 kHz stereo 16-bit WAV covering the run; the title's music must be there; and its loudness envelope,
// the RMS of every 500 ms in dB, must match tests/golden/audio_envelope.txt within 1.5 dB per window (M6-D8). The
// dump shows the game's sound, so it is written to the temp folder and deleted (AGENTS rule 3). Needs JSRF_XBE.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "deterministic_run.h"
#include "integration_helpers.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

constexpr unsigned kAudioRunForVirtualSeconds = 90;   // the run the golden envelope was recorded from
constexpr uint32_t kRate = 48000;
constexpr uint32_t kWindowFrames = kRate / 2;          // 500 ms (M6-D8)
constexpr double kToleranceDb = 1.5;
constexpr double kSilenceDb = -120.0;                  // a window of digital silence
// The title's music: from 40 s to 60 s of the run the dump must be louder than -40 dBFS (criterion 4; the music
// starts at about 36 s in this run).
constexpr uint32_t kMusicFromSecond = 40, kMusicToSecond = 60;
constexpr double kMusicFloorDb = -40.0;

struct Wav {
    uint16_t channels = 0, bits = 0;
    uint32_t rate = 0;
    std::vector<int16_t> samples;   // interleaved
};

// The WAV the mixer writes (libs/xdsound/src/outputs.cpp): a 44-byte header, then the data.
bool read_wav(const fs::path& file, Wav& out, std::string& why) {
    const std::string bytes = read_all(file);
    if (bytes.size() < 44 || bytes.compare(0, 4, "RIFF") != 0 || bytes.compare(8, 8, "WAVEfmt ") != 0) {
        why = "not a WAV file the mixer wrote";
        return false;
    }
    uint32_t data_bytes = 0;
    std::memcpy(&out.channels, &bytes[22], 2);
    std::memcpy(&out.rate, &bytes[24], 4);
    std::memcpy(&out.bits, &bytes[34], 2);
    std::memcpy(&data_bytes, &bytes[40], 4);
    if (44 + size_t(data_bytes) > bytes.size()) {
        why = "the header's data size runs past the file";
        return false;
    }
    out.samples.resize(data_bytes / 2);
    std::memcpy(out.samples.data(), &bytes[44], out.samples.size() * 2);
    return true;
}

// The RMS of every whole 500 ms window of a stereo dump, in dB of full scale; digital silence is -120.
std::vector<double> loudness_envelope(const Wav& wav) {
    std::vector<double> envelope;
    const size_t frames = wav.samples.size() / 2;
    for (size_t start = 0; start + kWindowFrames <= frames; start += kWindowFrames) {
        double sum = 0;
        for (size_t i = 2 * start; i < 2 * (start + kWindowFrames); ++i) {
            const double x = wav.samples[i] / 32768.0;
            sum += x * x;
        }
        const double rms = std::sqrt(sum / (2.0 * kWindowFrames));
        envelope.push_back(rms > 0 ? 20.0 * std::log10(rms) : kSilenceDb);
    }
    return envelope;
}

// tests/golden/audio_envelope.txt: "<window start in seconds> <dB>" per line; '#' lines are comments.
std::vector<double> read_golden(const fs::path& file) {
    std::vector<double> golden;
    std::istringstream in(read_all(file));
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        double seconds = 0, db = 0;
        REQUIRE_MESSAGE(sscanf_s(line.c_str(), "%lf %lf", &seconds, &db) == 2, file.string(), ": cannot read `", line,
                        "`");
        golden.push_back(db);
    }
    return golden;
}

}  // namespace

TEST_CASE("audio: the New Game run's dump covers the run, has the title music and matches its golden envelope "
          "(spec M6 criterion 4)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden_file = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "audio_envelope.txt";
    const std::vector<double> golden = read_golden(golden_file);
    REQUIRE_MESSAGE(!golden.empty(), golden_file.string(), " is missing or empty");

    const fs::path dump = unique_temp_path("jsrf_audio_dump").replace_extension(".wav");
    std::error_code ec;
    fs::remove(dump, ec);
    const std::wstring options =
        L"--input-script " + quote_path(script_path("new_game.txt")) + L" --audio-dump " + quote_path(dump);
    const DeterministicRun r = deterministic_run(xbe, "jsrf_audio", options, false, false, kAudioRunForVirtualSeconds);
    bool run_ok = check_run(r, "lockstep: deterministic mode, unpaced", true);
    INFO("log: ", r.log.string());
    CHECK_RUN(r.log_text.find("audio: muted") != std::string::npos, "no `audio: muted` line");

    Wav wav;
    std::string why;
    const bool read = read_wav(dump, wav, why);
    fs::remove(dump, ec);
    REQUIRE_MESSAGE(read, dump.string(), ": ", why);
    CHECK(wav.channels == 2);
    CHECK(wav.rate == kRate);
    CHECK(wav.bits == 16);
    // The run ends a little past --run-for (the main thread notices the deadline between frames), by an amount that
    // depends on the host, so the dump must cover the run and may hold a little more.
    const double seconds = double(wav.samples.size() / 2) / kRate;
    CHECK_RUN(seconds >= kAudioRunForVirtualSeconds - 0.5, "the dump holds ", seconds, " s, the run ",
              kAudioRunForVirtualSeconds, " s");

    const std::vector<double> envelope = loudness_envelope(wav);
    double music = 0;
    for (uint32_t w = 2 * kMusicFromSecond; w < 2 * kMusicToSecond && w < envelope.size(); ++w)
        music += std::pow(10.0, envelope[w] / 10.0);   // mean power over the windows
    const double music_db = 10.0 * std::log10(music / (2.0 * (kMusicToSecond - kMusicFromSecond)));
    MESSAGE("title music from ", kMusicFromSecond, " s to ", kMusicToSecond, " s: ", music_db, " dBFS");
    CHECK_RUN(music_db > kMusicFloorDb, "no title music: ", music_db, " dBFS from ", kMusicFromSecond, " s");

    // The golden windows cover the run; windows past them (the overshoot) are not compared.
    CHECK_RUN(envelope.size() >= golden.size(), envelope.size(), " windows, ", golden.size(), " golden");
    int differing = 0;
    for (size_t w = 0; w < envelope.size() && w < golden.size(); ++w) {
        if (std::abs(envelope[w] - golden[w]) <= kToleranceDb) continue;
        if (++differing <= 10) {
            // The measured value, so a deliberate re-baseline (as for M5-R2) can copy it.
            char line[96];
            std::snprintf(line, sizeof line, "window %.1f s: %.1f dB, golden %.1f dB", w * 0.5, envelope[w], golden[w]);
            MESSAGE(line);
        }
    }
    CHECK_RUN(differing == 0, differing, " windows differ from the golden envelope by more than ", kToleranceDb, " dB");
    if (run_ok) fs::remove(r.log, ec);
}
