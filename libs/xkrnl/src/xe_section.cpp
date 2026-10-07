// XeLoadSection / XeUnloadSection (found by the trap loop, spec M2-D6 / §8 item 12): XBE sections that the game loads
// on demand. XAPI loads the "$$XTIMAGE" and "$$XSIMAGE" sections this way to write TitleImage.xbx and SaveImage.xbx
// when it mounts the title's save folder (xapi__FUN_0014A933, which XapiMapLetterToDirectory calls at 0x0014ACFB and
// 0x0014AD1E; its XeLoadSection wrapper call is at 0x0014A9CC and the unload at 0x0014A9F7). JSRF has no "$$XTINFO"
// section, so XapiMapLetterToDirectory's own load is skipped. The section header layout and its +0x18 reference
// count are documented at XBE_SECTION_HEADER in xbox_types.h.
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

NTSTATUS XBOXAPI XeLoadSection(xmem::GuestPtr<XBE_SECTION_HEADER> Section) {
    if (!Section) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(g_section_count_lock);
    ++Section->SectionReferenceCount;
    return STATUS_SUCCESS;
}

NTSTATUS XBOXAPI XeUnloadSection(xmem::GuestPtr<XBE_SECTION_HEADER> Section) {
    if (!Section) return STATUS_INVALID_PARAMETER;
    std::lock_guard<std::mutex> guard(g_section_count_lock);
    if (Section->SectionReferenceCount == 0) return STATUS_INVALID_PARAMETER;   // never loaded, or already unloaded
    --Section->SectionReferenceCount;
    return STATUS_SUCCESS;
}

}  // namespace xkrnl
