#include "run_setup.h"

#include <xplat/xplat.h>

#include <optional>

#include "input/live_input.h"
#include "input/script.h"
#include "input/script_input.h"
#include "log.h"
#include "util/file.h"

namespace host {

bool set_up_input(const Options& o, const lockstep::LockstepHeader& header, RunInput& input, std::string& err) {
    if (!o.input_script.empty()) {
        std::string script_text;
        if (!read_text_file(o.input_script, script_text, err)) {
            err = "input script: " + err;
            return false;
        }
        const std::optional<input::Script> script = input::parse_script(script_text, err);
        if (!script) {
            err = "input script " + o.input_script.string() + ": " + err;
            return false;
        }
        input.source = std::make_unique<input::ScriptInput>(*script);
        log::write(log::Level::Info, "input: source script %s", o.input_script.string().c_str());
    } else {
        if (!xplat_input_init()) {
#if defined(__vita__)
            err = std::string("input: ") + xplat_last_error();
            return false;
#else
            log::write(log::Level::Warn, "input: SDL gamepads unavailable (%s); keyboard only", xplat_last_error());
#endif
        }
        input.source = std::make_unique<input::LiveInput>();
        log::write(log::Level::Info, "input: source live");
    }
    if (!o.record.empty()) {
        input.recorder = input::RecordingInput::create(*input.source, o.record, err, lockstep::format_header(header));
        if (!input.recorder) {
            err = "input: " + err;
            return false;
        }
        log::write(log::Level::Info, "input: recording to %s", o.record.string().c_str());
    }
    xapi::set_input_source(input.recorder ? static_cast<xapi::InputSource*>(input.recorder.get())
                                          : input.source.get());
    return true;
}

bool set_up_audio(const Options& o, std::vector<std::unique_ptr<xdsound::AudioOutput>>& outputs, std::string& err) {
    if (o.mute) {
        log::write(log::Level::Info, "audio: muted");
    } else {
        std::string device_name;
        if (std::unique_ptr<xdsound::AudioOutput> device = xdsound::open_device_output(device_name, err)) {
            log::write(log::Level::Info, "audio: %s, 48000 Hz stereo", device_name.c_str());
            // Spec M18-D5: SDL created that thread (on the Vita one step above its creator's priority), so it places
            // itself at its first callback. The default layout leaves it where SDL put it.
            if (o.thread_layout != ThreadLayout::Default)
                device->place_thread(placement_of(ThreadRole::Audio, o.thread_layout, o.game_cpu, 0));
            outputs.push_back(std::move(device));
        } else {
            log::write(log::Level::Warn, "audio: no device (%s); silent", err.c_str());
        }
    }
    if (!o.audio_dump.empty()) {
        std::unique_ptr<xdsound::AudioOutput> dump = xdsound::open_wav_output(o.audio_dump.string(), err);
        if (!dump) {
            err = "audio dump: " + err;
            return false;
        }
        log::write(log::Level::Info, "audio: dump to %s", o.audio_dump.string().c_str());
        outputs.push_back(std::move(dump));
    }
    std::vector<xdsound::AudioOutput*> raw;
    for (const auto& out : outputs) raw.push_back(out.get());
    xdsound::set_outputs(raw);
    return true;
}

bool audio_threads_started(const std::vector<std::unique_ptr<xdsound::AudioOutput>>& outputs) {
    for (const auto& out : outputs)
        if (!out->thread_started()) return false;
    return true;
}

}  // namespace host
