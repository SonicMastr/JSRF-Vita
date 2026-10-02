// XeLoadSection / XeUnloadSection (spec M2 §4.6): XBE sections that the game loads on demand (XAPI reads the
// "$$XTINFO" title-info section this way when it mounts the title's save folder).
// The host already maps every XBE section at its original address (M1 map_sections, spec §6.2 step 6), so there is
// nothing to read from disk here. Both functions keep the section header's reference count, which is the only state
// a real kernel exposes to the guest, and the guest reads the section data at XBE_SECTION_HEADER.VirtualAddress.
// The real kernel also counts users of a section's first and last pages when they are shared with a neighbouring
// section (HeadSharedPageReferenceCountAddress); that only decides when a page may be freed, so it is not kept.
#include <mutex>

#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

// Two guest threads may load the same section handle at once; the header is plain guest memory, so serialise the
// read-modify-write here. Neither function waits on anything while holding it.
std::mutex g_section_count_lock;

}  // namespace

NTSTATUS XBOXAPI XeLoadSection(XBE_SECTION_HEADER* Section) {
    if (!Section) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(g_section_count_lock);
    ++Section->SectionReferenceCount;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI XeUnloadSection(XBE_SECTION_HEADER* Section) {
    if (!Section) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(g_section_count_lock);
    if (Section->SectionReferenceCount == 0) return STATUS_INVALID_PARAMETER;   // never loaded, or already unloaded
    --Section->SectionReferenceCount;
    return STATUS_SUCCESS;
}

}  // namespace xkrnl
