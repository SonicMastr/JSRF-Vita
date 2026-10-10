// xplat input on SDL3 (spec M4a §4.1, M4a-D5 to D8). Gamepads and keys are read on the window's thread by the event
// pump; the game's thread reads the snapshot published at the end of each pump (M4a-D7).
#include <SDL3/SDL.h>

#include <array>
#include <mutex>

#include "sdl/input_internal.h"
#include "sdl/input_map.h"
#include "xplat/xplat.h"

#if defined(__vita__)
#include "vita/pad.h"
#endif

namespace {

// The Xbox keeps a motor speed until the game sets another, but SDL rumbles for a duration and caps it at
// SDL_MAX_RUMBLE_DURATION_MS (0xFFFF ms, external/SDL/src/joystick/SDL_sysjoystick.h). Ask for that cap; the game sends
// a new value whenever its rumble changes (the DirectInput shim's Poll, 0x00167180, survey §1.2).
constexpr Uint32 kRumbleDurationMs = 0xFFFF;

// State only the window's thread touches: xplat_input_init, xplat_input_shutdown and the event pump.
struct PumpState {
    bool started = false;    // xplat_input_init ran: the keyboard is a device from then on
    bool gamepads = false;   // SDL's gamepad subsystem is running
    std::array<SDL_Gamepad*, XPLAT_INPUT_PORTS> pads{};        // the gamepad on each port, or null
    std::array<SDL_JoystickID, XPLAT_INPUT_PORTS> pad_ids{};   // its SDL instance id; 0 (never valid in SDL) for none
    std::array<uint32_t, XPLAT_INPUT_PORTS> generation{};      // xplat_input_port_generation (plan ruling R2)
    std::array<bool, SDL_SCANCODE_COUNT> keys{};               // keys held, from key events
};
PumpState g_pump;

// What other threads read (M4a-D7). input_publish writes it under g_shared_lock; xplat_input_rumble adds requests.
struct SharedState {
    uint32_t connected_mask = 0;
    std::array<uint32_t, XPLAT_INPUT_PORTS> generation{};
    std::array<xplat_pad_state, XPLAT_INPUT_PORTS> pads{};
    // Rumble requests, applied by the next pump: SDL gamepad calls stay on the window's thread (plan ruling R7).
    std::array<bool, XPLAT_INPUT_PORTS> rumble_pending{};
    std::array<uint16_t, XPLAT_INPUT_PORTS> rumble_left{};
    std::array<uint16_t, XPLAT_INPUT_PORTS> rumble_right{};
};
std::mutex g_shared_lock;
SharedState g_shared;

bool valid_port(int port) {
    return port >= 0 && port < XPLAT_INPUT_PORTS;
}

// M4a-D6: gamepads take ports in connection order, so a new one gets the lowest port without a gamepad. -1 when all
// four have one.
int free_gamepad_port() {
    for (int port = 0; port < XPLAT_INPUT_PORTS; ++port)
        if (!g_pump.pads[size_t(port)]) return port;
    return -1;
}

void add_gamepad(SDL_JoystickID id) {
    for (SDL_JoystickID open : g_pump.pad_ids)
        if (open == id) return;   // already open: xplat_input_init found it, then SDL announced it too
    const int port = free_gamepad_port();
    if (port < 0) return;         // the Xbox has four ports; a fifth gamepad is not used
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) return;
    g_pump.pads[size_t(port)] = pad;
    g_pump.pad_ids[size_t(port)] = id;
    ++g_pump.generation[size_t(port)];
}

void remove_gamepad(SDL_JoystickID id) {
    for (size_t port = 0; port < g_pump.pads.size(); ++port) {
        if (g_pump.pad_ids[port] != id) continue;
        SDL_CloseGamepad(g_pump.pads[port]);
        g_pump.pads[port] = nullptr;
        g_pump.pad_ids[port] = 0;
        ++g_pump.generation[port];
    }
}

xplat_sdl::GamepadReading read_gamepad(SDL_Gamepad* pad) {
    xplat_sdl::GamepadReading reading;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b)
        reading.buttons[b] = SDL_GetGamepadButton(pad, SDL_GamepadButton(b));
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a) reading.axes[a] = SDL_GetGamepadAxis(pad, SDL_GamepadAxis(a));
    return reading;
}

}  // namespace

namespace xplat_sdl {

void input_handle_event(const SDL_Event& event) {
    if (!g_pump.started) return;
    switch (event.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
            if (g_pump.gamepads) add_gamepad(event.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            remove_gamepad(event.gdevice.which);
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const size_t code = size_t(event.key.scancode);
            if (code < g_pump.keys.size()) g_pump.keys[code] = event.type == SDL_EVENT_KEY_DOWN;
            break;
        }
        default:
            break;
    }
}

void input_publish() {
    if (!g_pump.started) return;
    uint32_t mask = 0;
    std::array<xplat_pad_state, XPLAT_INPUT_PORTS> pads{};
    for (size_t port = 0; port < pads.size(); ++port) {
#if defined(__vita__)
        if (port == 0) {
            pads[0] = xplat_vita::pad_state();   // M15-D7: physical shoulders and both touch panels, not SDL's map.
            mask |= 1u;
            continue;
        }
#endif
        if (g_pump.pads[port]) {
            pads[port] = gamepad_pad_state(read_gamepad(g_pump.pads[port]));
            mask |= 1u << port;
        } else if (port == 0) {
            pads[0] = keyboard_pad_state(g_pump.keys.data());   // M4a-D6: the keyboard is port 0 when no gamepad is
            mask |= 1u;
        }
    }
    std::array<bool, XPLAT_INPUT_PORTS> rumble_pending{};
    std::array<uint16_t, XPLAT_INPUT_PORTS> left{}, right{};
    {
        std::lock_guard<std::mutex> guard(g_shared_lock);
        g_shared.connected_mask = mask;
        g_shared.generation = g_pump.generation;
#if defined(__vita__)
        g_shared.generation[0] = 1;   // the built-in pad is permanently attached, regardless of SDL discovery.
#endif
        g_shared.pads = pads;
        rumble_pending = g_shared.rumble_pending;
        left = g_shared.rumble_left;
        right = g_shared.rumble_right;
        g_shared.rumble_pending = {};
    }
    for (size_t port = 0; port < pads.size(); ++port)
        if (rumble_pending[port] && g_pump.pads[port])
            SDL_RumbleGamepad(g_pump.pads[port], left[port], right[port], kRumbleDurationMs);
}

}  // namespace xplat_sdl

extern "C" int xplat_input_init(void) {
#if defined(__vita__)
    if (g_pump.started) return 1;
    if (!xplat_vita::init_pad()) return 0;
#else
    if (g_pump.started) return g_pump.gamepads ? 1 : 0;
#endif
    g_pump = PumpState{};
    g_pump.started = true;
    // SDL drops joystick input while the app has windows and none of them has keyboard focus
    // (SDL_PrivateJoystickShouldIgnoreEvent, external/SDL/src/joystick/SDL_joystick.c). --hidden-window runs and the
    // tests never have focus, and a player may click away from the window: gamepads should still drive the game
    // (plan ruling R8). Keys reach a window only while it has focus anyway.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    g_pump.gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (g_pump.gamepads) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; ++i) add_gamepad(ids[i]);
        SDL_free(ids);
    }
    xplat_sdl::input_publish();   // the keyboard, and gamepads already plugged in, are visible before the first pump
#if defined(__vita__)
    return 1;   // the physical Vita pad works even if SDL cannot start gamepad discovery.
#else
    return g_pump.gamepads ? 1 : 0;
#endif
}

extern "C" void xplat_input_shutdown(void) {
    if (!g_pump.started) return;
    for (SDL_Gamepad* pad : g_pump.pads)
        if (pad) SDL_CloseGamepad(pad);
    if (g_pump.gamepads) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    g_pump = PumpState{};
    std::lock_guard<std::mutex> guard(g_shared_lock);
    g_shared = SharedState{};
}

extern "C" uint32_t xplat_input_connected_mask(void) {
    std::lock_guard<std::mutex> guard(g_shared_lock);
    return g_shared.connected_mask;
}

extern "C" uint32_t xplat_input_port_generation(int port) {
    if (!valid_port(port)) return 0;
    std::lock_guard<std::mutex> guard(g_shared_lock);
    return g_shared.generation[size_t(port)];
}

extern "C" int xplat_input_pad_state(int port, xplat_pad_state* out) {
    *out = xplat_pad_state{};
    if (!valid_port(port)) return 0;
    std::lock_guard<std::mutex> guard(g_shared_lock);
    if ((g_shared.connected_mask & (1u << port)) == 0) return 0;
    *out = g_shared.pads[size_t(port)];
    return 1;
}

extern "C" void xplat_input_rumble(int port, uint16_t left, uint16_t right) {
    if (!valid_port(port)) return;
    std::lock_guard<std::mutex> guard(g_shared_lock);
    g_shared.rumble_left[size_t(port)] = left;
    g_shared.rumble_right[size_t(port)] = right;
    g_shared.rumble_pending[size_t(port)] = true;
}
