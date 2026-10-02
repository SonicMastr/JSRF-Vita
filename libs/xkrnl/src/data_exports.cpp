#include "data_exports.h"

#include <cstring>

#include "xkrnl/exports.h"

namespace xkrnl::detail {
namespace {

// The values the Xbox kernel's variables start with; anything not listed starts at zero.
void set_initial_value(uint32_t ordinal, void* storage) {
    switch (ordinal) {
        case data_ordinal::HalDiskCachePartitionCount: {
            const ULONG partitions = 3;   // \Device\Harddisk0\Partition3..5 (spec M2 §4.5)
            std::memcpy(storage, &partitions, sizeof partitions);
            break;
        }
        default: break;
    }
}

}  // namespace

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
    if (storage) set_initial_value(ordinal, storage);
    storage_[ordinal] = storage;
    return storage;
}

}  // namespace xkrnl::detail
