// The hybrid host's kernel services (spec M11-D2): install_kernel_services() fills every entry of game::kernel's table,
// and its fatal entry is the host's own handler.
#include <doctest/doctest.h>

#include <stdexcept>
#include <string>

#include "game/hybrid/kernel_services.h"
#include "game/kernel.h"

namespace {

void throw_fatal(const char* message) {
    throw std::runtime_error(message);
}

}  // namespace

TEST_CASE("kernel services: the hybrid host fills every entry, and fatal is the host's handler") {
    game::hybrid::install_kernel_services(throw_fatal);
    const game::kernel::Services* s = game::kernel::services();
    REQUIRE(s != nullptr);
    CHECK(s->allocate_virtual_memory != nullptr);
    CHECK(s->free_virtual_memory != nullptr);
    CHECK(s->initialize_critical_section != nullptr);
    CHECK(s->enter_critical_section != nullptr);
    CHECK(s->leave_critical_section != nullptr);
    CHECK(s->set_last_error != nullptr);
    CHECK(s->set_last_nt_error != nullptr);
    CHECK(s->fatal == throw_fatal);
    std::string message;
    try {
        game::unreachable("a test path");
    } catch (const std::runtime_error& e) {
        message = e.what();
    }
    CHECK(message.find("a test path") != std::string::npos);
    game::kernel::set_services(nullptr);
}
