#pragma once
// Boot steps both hosts take the same way before the game's first thread starts: the input source (spec M4a §4.1,
// M4a-D3) and the audio outputs (spec M6-D7). Each logs what it chose; on failure it returns false with `err` set to
// the whole line the boot logs before it stops (exit code 1).
#include <xapi/input.h>
#include <xdsound/xdsound.h>

#include <memory>
#include <string>
#include <vector>

#include "cli.h"
#include "input/recording_input.h"
#include "lockstep/header.h"

namespace host {

// The run's input: a script (--input-script) or live input, with a recorder around it for --record. The boot keeps
// it until the process ends, because xapi reads it from the game's thread.
struct RunInput {
    std::unique_ptr<xapi::InputSource> source;
    std::unique_ptr<input::RecordingInput> recorder;   // --record; nullptr without it
};

// Creates the run's input and sets it as xapi's source. Live input needs the window's thread (SDL pumps gamepad and
// keyboard events there, M4a-D7), so this runs on the main thread after the window exists. A recording starts with
// `header`, the run's hash log header.
bool set_up_input(const Options& o, const lockstep::LockstepHeader& header, RunInput& input, std::string& err);

// Opens the audio outputs (the device unless --mute, the --audio-dump file) into `outputs` and sets them as xdsound's,
// before DirectSoundCreate starts the mix clock. A missing device is not an error: the game runs silent. The boot
// keeps `outputs` until the process ends.
// Under --thread-layout m18 the device's own playback thread is given the audio role's placement (spec M18-D5: 159 on
// the Vita), which it applies to itself at its first callback.
bool set_up_audio(const Options& o, std::vector<std::unique_ptr<xdsound::AudioOutput>>& outputs, std::string& err);
// Whether every output's playback thread has made its first callback (spec M18-D5): true with none, or for a file.
bool audio_threads_started(const std::vector<std::unique_ptr<xdsound::AudioOutput>>& outputs);

}  // namespace host
