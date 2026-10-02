#pragma once
#include <cstdint>
#include <map>
#include <mutex>

#include "low_pool.h"
#include "ob.h"

namespace xkrnl::detail {

// Ordinals of the kernel's data exports (libs/xkrnl/src/exports.cpp), for the code that reads or writes them.
namespace data_ordinal {
constexpr uint32_t ExEventObjectType = 16;
constexpr uint32_t HalDiskCachePartitionCount = 40;
constexpr uint32_t KeTickCount = 156;
constexpr uint32_t LaunchDataPage = 164;
constexpr uint32_t PsThreadObjectType = 259;
constexpr uint32_t XboxHardwareInfo = 322;
constexpr uint32_t XboxHDKey = 323;
constexpr uint32_t XboxSignatureKey = 325;
constexpr uint32_t XboxAlternateSignatureKeys = 354;
constexpr uint32_t HalBootSMCVideoMode = 356;
}  // namespace data_ordinal

// The kernel's exported variables (spec M2 §4.4). The host points the XBE's data thunk slots at this storage, which is
// in the low pool and created on first use. Thread-safe.
class DataExports {
public:
    DataExports(LowPool& pool, ObjectManager& ob) : pool_(pool), ob_(ob) {}
    // Storage for data export `ordinal`, or nullptr if `ordinal` is not a data export JSRF imports.
    void* get(uint32_t ordinal);

private:
    LowPool& pool_;
    ObjectManager& ob_;
    std::mutex lock_;
    std::map<uint32_t, void*> storage_;
};

}  // namespace xkrnl::detail
