// No mixer thread in the tests (windows.h).
#pragma once
#include <stdint.h>
inline uintptr_t _beginthreadex(void *, unsigned, unsigned (*)(void *), void *, unsigned, unsigned *) { return 1; }
