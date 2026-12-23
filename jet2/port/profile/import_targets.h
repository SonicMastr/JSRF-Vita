// Where the functions this program imports really are (env JET2_IMPORT_TARGETS=1 logs the list at the start).
// A sampling profile names a system module only as a whole: <SceLibKernel> was 9% of all samples in the title
// (Razor, 2026-12-23), the largest single entry, and its copies, locks and clock reads cannot be told apart. With
// the addresses its functions begin at, the profile's hits inside the module can be named.
#pragma once

#include <stdint.h>

namespace jet2::profile {

// The address a resolved import stub jumps to, or 0 when the words are not such a stub. The loader resolves a
// function import by writing three ARM instructions over its stub: movw ip, #low; movt ip, #high; bx ip (seen in
// the stubs of a loaded process; the log shows the words of a stub that reads otherwise).
uint32_t stub_target(const uint32_t words[3]);

}  // namespace jet2::profile

#ifdef __cplusplus
extern "C" {
#endif
// Logs the list once when JET2_IMPORT_TARGETS=1 (import_targets_vita.cpp); called by main.
void jet2_log_import_targets(void);
#ifdef __cplusplus
}
#endif
