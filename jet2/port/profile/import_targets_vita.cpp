// The list of import_targets.h on the Vita: the kernel library's functions this program calls often enough to
// matter in a profile, each with the address its stub jumps to.
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "host.h"
#include "import_targets.h"

namespace {

struct Import {
    const char * name;
    const void * stub;   // the function's address in this program is its stub's (ARM code)
};

#define JET2_IMPORT(function) { #function, reinterpret_cast<const void *>(&function) }

const Import kImports[] = {
    JET2_IMPORT(sceClibMemcpy),          JET2_IMPORT(sceClibMemmove),         JET2_IMPORT(sceClibMemset),
    JET2_IMPORT(sceClibMemcmp),          JET2_IMPORT(sceClibMspaceMemalign),  JET2_IMPORT(sceClibMspaceFree),
    JET2_IMPORT(sceClibMspaceMallocUsableSize),
    JET2_IMPORT(sceKernelLockLwMutex),   JET2_IMPORT(sceKernelUnlockLwMutex), JET2_IMPORT(sceKernelTryLockLwMutex),
    JET2_IMPORT(sceKernelLockMutex),     JET2_IMPORT(sceKernelUnlockMutex),
    JET2_IMPORT(sceKernelWaitSema),      JET2_IMPORT(sceKernelSignalSema),    JET2_IMPORT(sceKernelPollSema),
    JET2_IMPORT(sceKernelWaitEventFlag), JET2_IMPORT(sceKernelSetEventFlag),  JET2_IMPORT(sceKernelPollEventFlag),
    JET2_IMPORT(sceKernelGetProcessTimeWide), JET2_IMPORT(sceKernelGetProcessTimeLow),
    JET2_IMPORT(sceKernelGetThreadId),   JET2_IMPORT(sceKernelGetTLSAddr),    JET2_IMPORT(sceKernelDelayThread),
};

#undef JET2_IMPORT

}  // namespace

void jet2_log_import_targets(void) {
    const char * wanted = getenv("JET2_IMPORT_TARGETS");
    if (!wanted || !atoi(wanted)) return;
    for (const Import & import : kImports) {
        uint32_t words[3];
        // a Thumb address would have bit 0 set; a stub's has not, but the read must not depend on it
        memcpy(words, reinterpret_cast<const void *>(reinterpret_cast<uintptr_t>(import.stub) & ~uintptr_t(1)),
               sizeof words);
        if (const uint32_t target = jet2::profile::stub_target(words))
            HostLog("import target: %s %08lx", import.name, (unsigned long)target);
        else
            HostLog("import target: %s has a stub that reads otherwise: %08lx %08lx %08lx", import.name,
                    (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2]);
    }
}
