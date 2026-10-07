#pragma once
// The console's EEPROM settings (ex_settings.cpp, spec M2 §4.6), for the kernel's own use.
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// The value of setting `index` (an XC_* index); false for a setting the table does not hold.
bool query_setting(ULONG index, ULONG& value);

}  // namespace xkrnl::detail
