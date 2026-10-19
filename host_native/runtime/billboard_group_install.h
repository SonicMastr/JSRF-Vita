#pragma once
#include <string>

namespace native {
// Spec M18-D8, plan Task T6.2: installs the native billboard group (billboard_group.h) over the translations of
// 0x000C3A60, 0x000C2FE0 and 0x000C29C0 after the game rows and the four native hot paths of spec M16-D16, all three
// or none. Its six helpers (matrix::push, pop, translate_by, rotate_y, transform_point, math::absolute) are bound at
// compile time through run_unobserved_typed_game_row_on, so each must be the selected game row; on a first install, a
// write observer, an unselected helper or another owner of any of the three slots leaves every translation in place
// (installed = false, no error). A later call that finds one slot taken by another owner also reports installed =
// false, but leaves the bodies it installed earlier in the other two (each reads the other slots at every call, so
// they stay correct); clear_overrides removes them. An entry the three bodies cannot replace (missing, no slot, or a RET n other than the original's: 4, 0,
// 4) is an error. Startup only: the bodies read 0x000C2FE0's and 0x000C29C0's slots at each call, and the dispatch
// table stays fixed until clear_overrides.
bool install_billboard_group(bool& installed, std::string& error);
}  // namespace native
