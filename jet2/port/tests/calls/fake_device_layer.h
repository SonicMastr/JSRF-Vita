// A stand-in for Jet2's device layer (every jet2dev_ function, spec M30-D2) and for the game's side of the engine. Each
// call is written to a log with what it was handed as read at that moment, so that two runs of the same calls with
// equal logs were played the same.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <string>
#include <vector>

#include "state_words.h"

namespace fake {

using DeviceWords = std::array<uint32_t, jet2::calls::kStateWords>;

struct Call {
    std::string text;    // the function, its scalar arguments and a hash of the bytes its pointers point at
    std::string seen;    // the device's state words (a hash), the played action and the draw's caller
    DeviceWords words;   // the device's state words at the call
    void* caller;        // jet2_calls_draw_caller(nullptr) at the call
    int sequence;        // among all calls, the game's side included
    bool on_game_thread;   // on the thread that called reset()
};

// Empty logs, both sides' state arrays zeroed, no draw action. The calling thread is the game thread.
void reset();

// Every later DrawVertices tells the engine, `times` times, that it read these bytes (jet2_calls_read), as the device
// layer does in check mode.
void set_draw_reads(const void* memory, size_t bytes, int times);

// While held, D3DDevice_DrawVertices does not return: a device thread that is busy.
void hold_draws(bool held);

// The jet2dev_ calls (on the device thread in thread mode) and the game's side (on the game thread).
const std::vector<Call>& device_calls();
const std::vector<Call>& game_calls();
std::vector<std::string> device_texts();
std::vector<std::string> device_lines();   // text and seen: what two runs are compared by

// What the game answers to HostCurrentDrawAction and HostDrawActionObject.
void set_draw_action(int action, void* vtable, void* object);

uint64_t hash_of(const void* data, size_t bytes);             // FNV-1a 64
std::string bytes_text(const void* data, size_t bytes);       // " bytes=<hash>"
std::string hex_text(const void* pointer);                    // "0x..."

}  // namespace fake
