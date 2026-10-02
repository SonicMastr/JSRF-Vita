#include "io_namespace.h"

#include <xplat/xplat.h>

#include <algorithm>
#include <cctype>
#include <new>
#include <vector>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace detail {
namespace {

constexpr int kMaxLinkDepth = 8;

// Plausible sizes (spec M2 §4.5): a dual-layer DVD, a retail-sized partition 1, and 64 MB cache partitions.
constexpr uint64_t kDiscBytes = 7'825'162'240;
constexpr uint64_t kPartition1Bytes = 4'882'432'000;
constexpr uint64_t kCachePartitionBytes = 64ull << 20;

// `path` starts with `prefix` as whole components: equal, or followed by '\'. Both lower case.
bool has_component_prefix(const std::string& path, const std::string& prefix) {
    if (path.size() < prefix.size() || path.compare(0, prefix.size(), prefix) != 0) return false;
    return path.size() == prefix.size() || path[prefix.size()] == '\\';
}

// Splits on '\', dropping empty and "." components; fails on "..", which could leave the device's folder.
bool normalize(const std::string& path, std::string& out) {
    out.clear();
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('\\', start), path.size());
        const std::string part = path.substr(start, end - start);
        if (part == "..") return false;
        if (!part.empty() && part != ".") {
            if (!out.empty()) out += '\\';
            out += part;
        }
        start = end + 1;
    }
    return true;
}

std::string from_object_string(const OBJECT_STRING* s) {
    return s && s->Buffer ? std::string(s->Buffer, s->Length) : std::string();
}

}  // namespace

void destroy_link_object(void* body) {
    static_cast<LinkObject*>(body)->~LinkObject();
}

std::string lower_case(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Namespace::Namespace(const Config& config) {
    devices_.push_back({"\\Device\\CdRom0", config.data_dir, true, kDiscBytes, 0});
    devices_.push_back({"\\Device\\Harddisk0\\Partition1", config.userdata_dir + "/hdd", false, kPartition1Bytes,
                        kPartition1Bytes / 2});
    // Partitions 3-5 are the cache partitions (HalDiskCachePartitionCount = 3). Partition 2, the Xbox system
    // partition, is not mapped (ruling R6).
    for (int n = 3; n <= 5; ++n) {
        devices_.push_back({"\\Device\\Harddisk0\\Partition" + std::to_string(n),
                            config.userdata_dir + "/cache/" + std::to_string(n), false, kCachePartitionBytes,
                            kCachePartitionBytes});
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
            std::string relative;
            if (!normalize(path.substr(name.size()), relative)) return STATUS_OBJECT_NAME_INVALID;
            out = ResolvedPath{&d, relative};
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

NTSTATUS XBOXAPI IoCreateSymbolicLink(OBJECT_STRING* SymbolicLinkName, OBJECT_STRING* DeviceName) {
    const std::string name = detail::from_object_string(SymbolicLinkName);
    const std::string target = detail::from_object_string(DeviceName);
    const NTSTATUS status = detail::state().ns.create_link(name, target);
    detail::log(LogLevel::Info, "IoCreateSymbolicLink \"%s\" -> \"%s\": 0x%08X", name.c_str(), target.c_str(),
                unsigned(status));
    return status;
}

NTSTATUS XBOXAPI IoDeleteSymbolicLink(OBJECT_STRING* SymbolicLinkName) {
    return detail::state().ns.delete_link(detail::from_object_string(SymbolicLinkName));
}

NTSTATUS XBOXAPI NtOpenSymbolicLinkObject(HANDLE* LinkHandle, OBJECT_ATTRIBUTES* ObjectAttributes) {
    *LinkHandle = nullptr;
    detail::KernelState& k = detail::state();
    std::string target;
    if (!k.ns.link_target(detail::from_object_string(ObjectAttributes->ObjectName), target))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    void* body = k.ob.create(k.ob.symbolic_link_type, sizeof(detail::LinkObject));
    if (!body) return STATUS_INSUFFICIENT_RESOURCES;
    new (body) detail::LinkObject{target};
    const NTSTATUS status = k.ob.insert_handle(body, LinkHandle);
    k.ob.dereference(body);   // the handle holds the object now
    return status;
}

NTSTATUS XBOXAPI NtQuerySymbolicLinkObject(HANDLE LinkHandle, OBJECT_STRING* LinkTarget, ULONG* ReturnedLength) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    NTSTATUS status = k.ob.reference_by_handle(LinkHandle, k.ob.symbolic_link_type.guest, &body);
    if (!nt_success(status)) return status;
    const std::string& target = static_cast<detail::LinkObject*>(body)->target;
    if (ReturnedLength) *ReturnedLength = ULONG(target.size());
    if (target.size() > LinkTarget->MaximumLength) {
        status = STATUS_BUFFER_TOO_SMALL;
    } else {
        std::copy(target.begin(), target.end(), LinkTarget->Buffer);
        LinkTarget->Length = USHORT(target.size());
        status = STATUS_SUCCESS;
    }
    k.ob.dereference(body);
    return status;
}

}  // namespace xkrnl
