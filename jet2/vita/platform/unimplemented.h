// The stop every platform function the port does not implement ends in. Any unit, C or C++, may declare it.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Logs that the game reached `name` and ends the process.
__attribute__((noreturn)) void jet2_unimplemented(const char *name);

#ifdef __cplusplus
}
#endif
