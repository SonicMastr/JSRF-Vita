#include "game/hybrid/ab.h"

namespace game {
namespace {

const AbServices* g_services = nullptr;
bool g_active = false;

}  // namespace

void set_ab_services(const AbServices* services) {
    g_services = services;
}

namespace detail {

const AbServices* ab_services() {
    return g_services;
}

bool& ab_active() {
    // One flag for the process: A/B runs in deterministic mode only (spec M7-D4), where one guest thread runs at a
    // time under the run token.
    return g_active;
}

}  // namespace detail
}  // namespace game
