#pragma once
#include <string>

namespace native {
// M16 native-hierarchy: startup-only installation after the selected game rows.
// Missing helpers, another owner or a write observer keep the current entry.
// Owned helper mappings and dispatch storage stay fixed until clear_overrides;
// the resource query and object callbacks keep their current dynamic targets.
bool install_material_record(bool& installed, std::string& error);
}
