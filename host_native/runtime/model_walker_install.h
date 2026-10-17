#pragma once
#include <string>

namespace native {
// M16 native-hierarchy: install the qualified animation walker after game rows.
// Missing/unselected helper mappings, another owner or a write observer leave
// the requested translation in place. An incompatible translation is an error.
// Startup only; owned helpers/recursion and the dispatch table stay fixed until
// clear_overrides. The angle helper and model handlers retain dynamic dispatch.
bool install_model_walker(bool& installed, std::string& error);
}
