// Offline stand-in for Jet2's versus mode over the network (host/net.cpp, host/net.h): this process was never started
// to play a session, so net::Session() is false and every other call is what a single-player run would get. Comments
// name the callers in the Jet2 clone that rely on each answer.
#include <windows.h>

#include "net.h"

namespace net {

// host/window.cpp ReadOptions, host/inputlog.cpp and PauseSettings.cpp:75 (through HostNetSession) skip everything
// of a session when this is false.
bool Session() { return false; }
// The loops over players (host/input.cpp) see one player, on port 0.
int Players() { return 1; }
int Slot() { return 0; }
// host/window.cpp: reads JSRF_NET. There is no session to read.
void Boot() {}
// host/window.cpp ReadOptions: "the session's settings over the player's own"; the player's own stand.
void Options() {}
// host/input.cpp:83: the pad is left as it is read from the Vita.
void Tick(const LogPad &) {}
// host/input.cpp:554: a player's pad from the network; the local one is kept.
void Pad(int, LogPad &) {}
// The game's state hash, sent to the other machines: nobody to send it to.
void Checkpoint(unsigned long, unsigned) {}
// host/device.cpp:1541: the factor of a tick's time; 1 leaves the pace alone.
double Pace() { return 1.0; }
void End(const char *) {}
// host/files.cpp:378: a session waits for the game thread's file reads; without one the file layer does as usual.
bool MainThread() { return false; }

}

// src/JSRF/Menu/PauseSettings.cpp:75: in a session the settings page returns at once; 0 keeps it usable.
extern "C" int HostNetSession(void) { return 0; }

// src/JSRF/Sound/CTrtADXStreamManagerXbox.cpp:43-65: "the stream is modelled" replaces the ADX stream's real play
// position and state by a count of frames, so the machines of a session agree. 0: ask CRI.
extern "C" int HostStreamModelled(void) { return 0; }
