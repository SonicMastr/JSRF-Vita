#include "replay.h"

#include "device_layer.h"

namespace jet2::calls {
namespace {

// Written by the thread that holds the device layer (spec M30-D7).
int32_t s_action = -1;
void* s_vtable = nullptr;
void* s_object = nullptr;
void* s_caller = nullptr;

}  // namespace

void play_context(int32_t action, void* vtable, void* object) {
    s_action = action;
    s_vtable = vtable;
    s_object = object;
}

void reset_played() {
    play_context(-1, nullptr, nullptr);
    s_caller = nullptr;
}

PlayedDraw::PlayedDraw(void* caller) { s_caller = caller; }   // draws do not nest
PlayedDraw::~PlayedDraw() { s_caller = nullptr; }
void* played_caller() { return s_caller; }

}  // namespace jet2::calls

// The device layer's HostCurrentDrawAction and HostDrawActionObject (renamed in its files): the game's answers as the
// game thread saw them when it recorded what is being played (spec M30-D6).
extern "C" int jet2dev_HostCurrentDrawAction(void** vtable) {
    *vtable = jet2::calls::s_vtable;
    return jet2::calls::s_action;
}

extern "C" void* jet2dev_HostDrawActionObject(void) { return jet2::calls::s_object; }
