#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "xkrnl/host_table.h"
#include "xkrnl/kernel.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

// One Xbox storage device and the host folder behind it (spec M2 §4.5).
struct Device {
    std::string name;        // "\Device\CdRom0"; compared without regard to case
    std::string host_root;   // UTF-8 host folder, '/' separators, no trailing '/'
    bool read_only = false;
    uint64_t total_bytes = 0;   // what NtQueryVolumeInformationFile and the disk IOCTLs report
    uint64_t free_bytes = 0;
    uint32_t partition_number = 0;   // N of "Partition<N>"; 0 for the disc and the whole disk
    // The whole disk (Partition0) has no file system: only the raw device can be opened, and host_root is the host
    // file that holds its bytes rather than a folder.
    bool raw_only = false;
};

// Where an Xbox path ends up: a device and the path below it.
struct ResolvedPath {
    const Device* device = nullptr;
    std::string relative;    // '\' separators, no leading or trailing '\'; empty for the device root
    // The path names the device itself, with nothing after it, not even a trailing '\': the raw volume that disk
    // tools open (xapi__FUN_0014AF17 opens "\Device\Harddisk0\Partition3"). With a trailing '\' the same device
    // is its root directory (xapi__FUN_0014A8D0 opens "\Device\Harddisk0\Partition3\").
    bool raw_volume = false;
};

// FATX allocation unit: 32 sectors of 512 bytes.
constexpr uint32_t kBytesPerSector = 512;
constexpr uint32_t kSectorsPerCluster = 32;
constexpr uint32_t kClusterSize = kBytesPerSector * kSectorsPerCluster;

// The object namespace (spec M2 §4.5): the devices, and the \??\ symbolic links the guest creates (XAPI makes
// \??\D: itself, XapiInitProcess at 0x0014AE77). Names compare without regard to case, like the Xbox kernel's object names.
// Thread-safe.
class Namespace {
public:
    explicit Namespace(const Config& config);

    NTSTATUS create_link(const std::string& name, const std::string& target);   // COLLISION if it exists
    NTSTATUS delete_link(const std::string& name);                              // NAME_NOT_FOUND if missing
    bool link_target(const std::string& name, std::string& target) const;
    // Follows links (at most 8 deep) to a device. Fails with OBJECT_NAME_INVALID for relative paths and for name
    // components a host could misread (".." or any '/', ':' and reserved host device names, see io_namespace.cpp),
    // and OBJECT_PATH_NOT_FOUND for paths that reach no device.
    NTSTATUS resolve(const std::string& xbox_path, ResolvedPath& out) const;
    // The host path of a resolved path (case resolved through xplat_resolve_case).
    std::string host_path(const ResolvedPath& p) const;
    // The canonical Xbox path: the device's name, then the relative path.
    std::string xbox_path(const ResolvedPath& p) const;

private:
    std::vector<Device> devices_;
    std::map<std::string, std::string> links_;   // lower-case link name -> target as given
    mutable std::mutex lock_;
};

std::string lower_case(std::string s);

// The host state of a SymbolicLink object (NtOpenSymbolicLinkObject): a copy of the link's target. The object's
// body in the pool is a fixed placeholder record of kLinkBodySize bytes, and this is kept in link_objects() under the
// body's guest address (spec M14-D4), like a File object's.
struct LinkObject {
    std::string target;
};
constexpr size_t kLinkBodySize = 4;
HostTable<LinkObject>& link_objects();
// The SymbolicLink type's destroy procedure (installed by the KernelState constructor): frees the host state.
void destroy_link_object(void* body);

}  // namespace xkrnl::detail
