// The kernel functions xkrnl implements (spec M2 §3.3). The host registers each row; every other function import
// keeps its trap stub. Rows are grouped by function family and kept in ordinal order within a group.
#include "implementation_entry.h"
#include "xkrnl/functions.h"
#include "xkrnl/kernel.h"

namespace xkrnl {

const std::vector<Implementation>& implementations() {
    static const std::vector<Implementation> table = {
        // Objects, events, waits, IRQL (task 5)
        detail::implementation_entry(129, &KeRaiseIrqlToDpcLevel),
        detail::implementation_entry(145, &KeSetEvent),
        detail::implementation_entry(159, &KeWaitForSingleObject),
        detail::implementation_entry(160, &KfRaiseIrql),
        detail::implementation_entry(161, &KfLowerIrql),
        detail::implementation_entry(186, &NtClearEvent),
        detail::implementation_entry(187, &NtClose),
        detail::implementation_entry(189, &NtCreateEvent),
        detail::implementation_entry(225, &NtSetEvent),
        detail::implementation_entry(233, &NtWaitForSingleObject),
        detail::implementation_entry(234, &NtWaitForSingleObjectEx),
        detail::implementation_entry(235, &NtWaitForMultipleObjectsEx),
        detail::implementation_entry(246, &ObReferenceObjectByHandle),
        detail::implementation_entry(250, &ObfDereferenceObject),
        // Threads (task 6)
        detail::implementation_entry(124, &KeQueryBasePriorityThread),
        detail::implementation_entry(143, &KeSetBasePriorityThread),
        detail::implementation_entry(144, &KeSetDisableBoostThread),
        detail::implementation_entry(224, &NtResumeThread),
        detail::implementation_entry(231, &NtSuspendThread),
        detail::implementation_entry(255, &PsCreateSystemThreadEx),
        detail::implementation_entry(258, &PsTerminateSystemThread),
    };
    return table;
}

}  // namespace xkrnl
