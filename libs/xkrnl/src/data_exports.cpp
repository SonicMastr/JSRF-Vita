#include "data_exports.h"

#include "xkrnl/exports.h"

namespace xkrnl::detail {

void* DataExports::get(uint32_t ordinal) {
    const KernelExport* e = find_kernel_export(ordinal);
    if (!e || e->kind != ExportKind::Data) return nullptr;
    // The two object types are the object manager's own type objects: their address is the type's identity.
    if (ordinal == data_ordinal::ExEventObjectType) return ob_.event_type.guest;
    if (ordinal == data_ordinal::PsThreadObjectType) return ob_.thread_type.guest;
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = storage_.find(ordinal);
    if (it != storage_.end()) return it->second;
    void* storage = pool_.alloc(e->data_size);   // zeroed, like the Xbox kernel's variables at boot
    storage_[ordinal] = storage;
    return storage;
}

}  // namespace xkrnl::detail
