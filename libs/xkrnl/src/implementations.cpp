// The kernel functions xkrnl implements (spec M2 §3.3). The host registers each row; every other function import
// keeps its trap stub. Rows are grouped by the task that added them and kept in ordinal order within a group.
#include "implementation_entry.h"
#include "xkrnl/kernel.h"

namespace xkrnl {

const std::vector<Implementation>& implementations() {
    static const std::vector<Implementation> table = {
    };
    return table;
}

}  // namespace xkrnl
