// The audio outputs the host can give the mix clock (spec M6-D7): the default playback device, and a WAV file of
// everything mixed (--audio-dump, criterion 3). Both run in the mix clock's DPC, so neither waits for long.
#include <xkrnl/log.h>
#include <xplat/xplat.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "mixer.h"
#include "xdsound/xdsound.h"

namespace xdsound {
namespace {

constexpr uint32_t kChannels = 2;
// The device keeps at most 150 ms queued; a tick that would add to more is not queued (an unpaced run produces audio
// faster than real time, M6-D7).
constexpr uint32_t kMaxQueuedFrames = detail::kMixRate * 150 / 1000;
// The device's first output starts with 50 ms of silence, so the first ticks do not underrun its first periods.
constexpr uint32_t kCushionFrames = detail::kMixRate * 50 / 1000;

class DeviceOutput : public AudioOutput {
public:
    explicit DeviceOutput(xplat_audio* audio) : audio_(audio) {}
    ~DeviceOutput() override { xplat_audio_close(audio_); }
    void write(const int16_t* frames, uint32_t count) override {
        // The cushion goes in with the mix clock's first output, not when the device opens: until then the device has
        // nothing to play and nothing to run short of, so the underrun count (spec M18-D5, from the first queued audio)
        // starts with the game's sound.
        if (!cushioned_) {
            const std::vector<int16_t> silence(size_t(kCushionFrames) * kChannels, 0);
            xplat_audio_queue(audio_, silence.data(), kCushionFrames);
            cushioned_ = true;
        }
        if (xplat_audio_queued_frames(audio_) > kMaxQueuedFrames) return;
        xplat_audio_queue(audio_, frames, count);
    }
    uint32_t queued_frames() const override { return xplat_audio_queued_frames(audio_); }
    uint64_t underruns() const override { return xplat_audio_underruns(audio_); }
    void place_thread(const xplat_placement& placement) override { xplat_audio_set_role_priority(audio_, placement); }
    bool thread_started() const override { return xplat_audio_first_callback_seen(audio_) != 0; }

private:
    xplat_audio* audio_;
    bool cushioned_ = false;   // the mix clock's DPC is the only writer
};

// A RIFF WAVE file, 16-bit PCM stereo at 48000 Hz. Samples are kept in memory and written to the file once a second
// has gathered, with the header's sizes rewritten each time, so the file is valid up to the last write even if the
// process dies (the OS keeps what was written). Only flush() asks the OS to put it on disk, because the writes run
// in the mix clock's DPC. A WAV file holds at most 4 GiB; past that the dump stops, with a warning.
class WavOutput : public AudioOutput {
public:
    explicit WavOutput(xplat_file* file) : file_(file) { write_header(); }
    ~WavOutput() override {
        flush();
        xplat_file_close(file_);
    }
    void write(const int16_t* frames, uint32_t count) override {
        pending_.insert(pending_.end(), frames, frames + size_t(count) * kChannels);
        if (pending_.size() >= size_t(detail::kMixRate) * kChannels) write_pending();
    }
    void flush() override {
        write_pending();
        xplat_file_flush(file_);
    }

private:
    static constexpr uint32_t kHeaderBytes = 44;
    static constexpr uint64_t kMaxDataBytes = 0xFFFFFFFFull - kHeaderBytes;   // the RIFF size field is 32 bits

    void write_pending() {
        if (pending_.empty()) return;
        const uint64_t bytes = pending_.size() * sizeof(int16_t);
        if (data_bytes_ + bytes > kMaxDataBytes) {
            xkrnl::warn_once("audio dump", 0, "the WAV file reached 4 GiB; the rest of the run is not dumped");
            pending_.clear();
            return;
        }
        xplat_file_write_at(file_, kHeaderBytes + data_bytes_, pending_.data(), size_t(bytes));
        data_bytes_ += uint32_t(bytes);
        pending_.clear();
        write_header();
    }

    void write_header() {
        uint8_t h[kHeaderBytes];
        const auto put32 = [&h](int at, uint32_t v) { std::memcpy(h + at, &v, 4); };
        const auto put16 = [&h](int at, uint16_t v) { std::memcpy(h + at, &v, 2); };
        std::memcpy(h, "RIFF", 4);
        put32(4, 36 + data_bytes_);
        std::memcpy(h + 8, "WAVEfmt ", 8);
        put32(16, 16);                               // the fmt chunk's size
        put16(20, 1);                                // PCM
        put16(22, uint16_t(kChannels));
        put32(24, detail::kMixRate);
        put32(28, detail::kMixRate * kChannels * 2);   // bytes per second
        put16(32, uint16_t(kChannels * 2));            // bytes per frame
        put16(34, 16);                               // bits per sample
        std::memcpy(h + 36, "data", 4);
        put32(40, data_bytes_);
        xplat_file_write_at(file_, 0, h, sizeof h);
    }

    xplat_file* file_;
    std::vector<int16_t> pending_;
    uint32_t data_bytes_ = 0;
};

}  // namespace

std::unique_ptr<AudioOutput> open_wav_output(const std::string& path, std::string& err) {
    xplat_file* file = xplat_file_open(path.c_str(), XPLAT_CREATE_READ_WRITE);
    if (!file) {
        err = "cannot create " + path + ": " + xplat_last_error();
        return nullptr;
    }
    return std::make_unique<WavOutput>(file);
}

std::unique_ptr<AudioOutput> open_device_output(std::string& name, std::string& err, const char* driver) {
    xplat_audio* audio = xplat_audio_open(driver, detail::kMixRate, kChannels);
    if (!audio) {
        err = xplat_last_error();
        return nullptr;
    }
    name = xplat_audio_device_name(audio);
    return std::make_unique<DeviceOutput>(audio);
}

}  // namespace xdsound
