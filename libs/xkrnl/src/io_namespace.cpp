#include "io_namespace.h"

#include <xplat/xplat.h>

#include <algorithm>
#include <cctype>
#include <vector>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

constexpr int kMaxLinkDepth = 8;

// Plausible sizes (spec M2 §4.5): a dual-layer DVD, an 8 GB retail disk, a retail-sized partition 1, and 64 MB
// cache partitions.
constexpr uint64_t kDiscBytes = 7'825'162'240;
constexpr uint64_t kDiskBytes = 8ull << 30;
constexpr uint64_t kPartition1Bytes = 4'882'432'000;
constexpr uint64_t kCachePartitionBytes = 64ull << 20;

// `path` starts with `prefix` as whole components: equal, or followed by '\'. Both lower case.
bool has_component_prefix(const std::string& path, const std::string& prefix) {
    if (path.size() < prefix.size() || path.compare(0, prefix.size(), prefix) != 0) return false;
    return path.size() == prefix.size() || path[prefix.size()] == '\\';
}

// Windows device names that name a host device in any folder, with or without an extension ("nul.txt" is NUL).
bool is_reserved_host_name(const std::string& component) {
    std::string base = lower_case(component.substr(0, component.find('.')));
    while (!base.empty() && base.back() == ' ') base.pop_back();   // Windows ignores trailing spaces: "aux " is AUX
    if (base == "nul" || base == "con" || base == "prn" || base == "aux" || base == "conin$" || base == "conout$")
        return true;
    return base.size() == 4 && (base.compare(0, 3, "com") == 0 || base.compare(0, 3, "lpt") == 0) && base[3] >= '1' &&
           base[3] <= '9';
}

// Whether one component of a guest path may name a file on the host. The guest sees FATX, which forbids '/', ':',
// '*', '?', '"', '<', '>', '|' and control characters, but the host is Windows: there '/' also separates components
// ("Media/../../x" would leave the device's folder), ':' starts an NTFS alternate data stream ("save.dat:x"), and
// the reserved device names open the host's NUL, CON, COM1, ... A name made of only dots and spaces ("..", "...")
// is rejected too, because the host strips the trailing dots and spaces and may treat it as a parent folder.
bool is_valid_component(const std::string& part) {
    if (part.find_first_of("/:*?\"<>|") != std::string::npos) return false;
    for (unsigned char c : part) {
        if (c < 0x20) return false;
    }
    if (part.find_first_not_of(". ") == std::string::npos) return false;
    return !is_reserved_host_name(part);
}

// Splits on '\', dropping empty and "." components; fails on any component is_valid_component() refuses.
bool normalize(const std::string& path, std::string& out) {
    out.clear();
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('\\', start), path.size());
        const std::string part = path.substr(start, end - start);
        if (part != "." && !part.empty() && !is_valid_component(part)) return false;
        if (!part.empty() && part != ".") {
            if (!out.empty()) out += '\\';
            out += part;
        }
        start = end + 1;
    }
    return true;
}

std::string from_object_string(xmem::GuestPtr<OBJECT_STRING> s) {
    return s && s->Buffer ? std::string(s->Buffer.get(), s->Length) : std::string();
}

}  // namespace

HostTable<LinkObject>& link_objects() {
    static HostTable<LinkObject> table;
    return table;
}

void destroy_link_object(void* body) {
    link_objects().remove(xmem::guest(body));
}

std::string lower_case(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Namespace::Namespace(const Config& config) {
    // A device whose host folder is not configured is left out. With an empty root its host paths would start at
    // "/" (the drive root), which the guest must never reach.
    if (!config.data_dir.empty()) devices_.push_back({"\\Device\\CdRom0", config.data_dir, true, kDiscBytes, 0});
    if (config.userdata_dir.empty()) return;
    // The whole disk, a raw device only: XapiSelectCachePartition (0x00146562) keeps the cache-partition table at
    // offset 0x800 of it. Its bytes live in one host file.
    devices_.push_back({"\\Device\\Harddisk0\\Partition0", config.userdata_dir + "/partition0.bin", false,
                        kDiskBytes, 0, 0, /*raw_only=*/true});
    devices_.push_back({"\\Device\\Harddisk0\\Partition1", config.userdata_dir + "/hdd", false, kPartition1Bytes,
                        kPartition1Bytes / 2, 1});
    // Partitions 3-5 are the cache partitions (HalDiskCachePartitionCount = 3). Partition 2, the Xbox system
    // partition, is not mapped (spec M2 §4.5).
    for (int n = 3; n <= 5; ++n) {
        devices_.push_back({"\\Device\\Harddisk0\\Partition" + std::to_string(n),
                            config.userdata_dir + "/cache/" + std::to_string(n), false, kCachePartitionBytes,
                            kCachePartitionBytes, uint32_t(n)});
    }
}

NTSTATUS Namespace::create_link(const std::string& name, const std::string& target) {
    std::lock_guard<std::mutex> guard(lock_);
    const auto inserted = links_.emplace(lower_case(name), target);
    return inserted.second ? STATUS_SUCCESS : STATUS_OBJECT_NAME_COLLISION;
}

NTSTATUS Namespace::delete_link(const std::string& name) {
    std::lock_guard<std::mutex> guard(lock_);
    return links_.erase(lower_case(name)) ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

bool Namespace::link_target(const std::string& name, std::string& target) const {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = links_.find(lower_case(name));
    if (it == links_.end()) return false;
    target = it->second;
    return true;
}

NTSTATUS Namespace::resolve(const std::string& xbox_path, ResolvedPath& out) const {
    std::lock_guard<std::mutex> guard(lock_);
    std::string path = xbox_path;
    for (int depth = 0; depth < kMaxLinkDepth; ++depth) {
        if (path.empty() || path[0] != '\\') return STATUS_OBJECT_NAME_INVALID;
        const std::string low = lower_case(path);
        // The longest link that covers the start of the path: replace that part with the link's target.
        const std::pair<const std::string, std::string>* best = nullptr;
        for (const auto& link : links_) {
            if (has_component_prefix(low, link.first) && (!best || link.first.size() > best->first.size())) best = &link;
        }
        if (best) {
            path = best->second + path.substr(best->first.size());
            continue;
        }
        for (const Device& d : devices_) {
            const std::string name = lower_case(d.name);
            if (!has_component_prefix(low, name)) continue;
            // What follows the device name decides raw or directory: nothing at all is the raw volume.
            const std::string rest = path.substr(name.size());
            std::string relative;
            if (!normalize(rest, relative)) return STATUS_OBJECT_NAME_INVALID;
            const bool raw = rest.empty();
            if (d.raw_only && !raw) return STATUS_OBJECT_PATH_NOT_FOUND;   // the whole disk has no file system
            out = ResolvedPath{&d, relative, raw};
            return STATUS_SUCCESS;
        }
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    return STATUS_OBJECT_PATH_NOT_FOUND;   // too many links: most likely a loop
}

std::string Namespace::host_path(const ResolvedPath& p) const {
    std::string path = p.device->host_root;
    if (!p.relative.empty()) {
        std::string relative = p.relative;
        std::replace(relative.begin(), relative.end(), '\\', '/');
        path += "/" + relative;
    }
    // FATX names are found without regard to case; on a case-sensitive host the real case must be looked up.
    std::vector<char> resolved(path.size() + 256);
    if (xplat_resolve_case(path.c_str(), resolved.data(), resolved.size())) path = resolved.data();
    return path;
}

std::string Namespace::xbox_path(const ResolvedPath& p) const {
    return p.relative.empty() ? p.device->name : p.device->name + "\\" + p.relative;
}

}  // namespace detail

NTSTATUS XBOXAPI IoCreateSymbolicLink(xmem::GuestPtr<OBJECT_STRING> SymbolicLinkName,
                                      xmem::GuestPtr<OBJECT_STRING> DeviceName) {
    const std::string name = detail::from_object_string(SymbolicLinkName);
    const std::string target = detail::from_object_string(DeviceName);
    const NTSTATUS status = detail::state().ns.create_link(name, target);
    detail::log(LogLevel::Info, "IoCreateSymbolicLink \"%s\" -> \"%s\": 0x%08X", name.c_str(), target.c_str(),
                unsigned(status));
    return status;
}

NTSTATUS XBOXAPI IoDeleteSymbolicLink(xmem::GuestPtr<OBJECT_STRING> SymbolicLinkName) {
    return detail::state().ns.delete_link(detail::from_object_string(SymbolicLinkName));
}

NTSTATUS XBOXAPI NtOpenSymbolicLinkObject(xmem::GuestPtr<HANDLE> LinkHandle,
                                          xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes) {
    *LinkHandle = 0;
    detail::KernelState& k = detail::state();
    std::string target;
    if (!k.ns.link_target(detail::from_object_string(ObjectAttributes->ObjectName), target))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    void* body = k.ob.create(k.ob.symbolic_link_type, detail::kLinkBodySize);
    if (!body) return STATUS_INSUFFICIENT_RESOURCES;
    detail::link_objects().add(xmem::guest(body)).target = target;
    const NTSTATUS status = k.ob.insert_handle(body, LinkHandle.get());
    k.ob.dereference(body);   // the handle holds the object now
    return status;
}

NTSTATUS XBOXAPI NtQuerySymbolicLinkObject(HANDLE LinkHandle, xmem::GuestPtr<OBJECT_STRING> LinkTarget,
                                           xmem::GuestPtr<ULONG> ReturnedLength) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    NTSTATUS status = k.ob.reference_by_handle(LinkHandle, k.ob.symbolic_link_type.guest, &body);
    if (!nt_success(status)) return status;
    const std::string target = detail::link_objects().find(xmem::guest(body))->target;
    if (ReturnedLength) *ReturnedLength = ULONG(target.size());
    if (target.size() > LinkTarget->MaximumLength) {
        status = STATUS_BUFFER_TOO_SMALL;
    } else {
        std::copy(target.begin(), target.end(), LinkTarget->Buffer.get());
        LinkTarget->Length = USHORT(target.size());
        status = STATUS_SUCCESS;
    }
    k.ob.dereference(body);
    return status;
}

}  // namespace xkrnl
