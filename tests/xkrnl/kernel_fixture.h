#pragma once
// One fresh kernel per test case, current while the fixture lives, with its own temporary data and userdata
// folders (spec M2 §7: kernel tests call the kernel functions directly, with Xbox-layout structures).
#include <xkrnl/kernel.h>
#include <xkrnl/xbox_types.h>
#include <xmem/guest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <vector>

#include "guest_block.h"

using test_support::g;

struct KernelFixture {
    // Guest memory for the test's structures and the kernel's arena, at a non-zero base (spec M14 plan Task 2).
    test_support::GuestBlock block;
    std::filesystem::path root;
    std::unique_ptr<xkrnl::Kernel> kernel;

    // deterministic: spec M4b-D3's mode (virtual clock, run token). Never paced: a test must not sleep for pacing.
    // guest_code_end: Config::guest_code_end (spec M4b-D13); with it above 0, every function below it counts as guest code,
    // so the test's own functions run on the guest stack when called through call_guest.
    // guest_stack_blocks: Config::guest_stack_blocks, a native host's stack block for every guest thread (spec M14-D8).
    explicit KernelFixture(xkrnl::HostHooks hooks = {}, bool deterministic = false, uint32_t guest_code_end = 0,
                           test_support::GuestLayout layout = test_support::GuestLayout::Block,
                           bool guest_stack_blocks = false, uint32_t host_thread_stack_bytes = 0)
        : block(layout) {
        root = std::filesystem::temp_directory_path() / ("xkrnl_test_" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(root / "data");
        std::filesystem::create_directories(root / "userdata");
        xkrnl::Config config;
        config.data_dir = utf8(root / "data");
        config.userdata_dir = utf8(root / "userdata");
        config.deterministic = deterministic;
        config.paced = false;
        config.guest_code_begin = 0;
        config.guest_code_end = guest_code_end;
        config.arena = block.arena();
        config.guest_stack_blocks = guest_stack_blocks;
        config.host_thread_stack_bytes = host_thread_stack_bytes;
        kernel = std::make_unique<xkrnl::Kernel>(std::move(config), hooks);
        kernel->make_current();
    }
    ~KernelFixture() {
        kernel.reset();
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    KernelFixture(const KernelFixture&) = delete;
    KernelFixture& operator=(const KernelFixture&) = delete;

    static std::string utf8(const std::filesystem::path& p) {
        const auto s = p.u8string();
        return std::string(s.begin(), s.end());
    }
};

// Creates a host file with `text` in it, and the folders above it.
inline void write_host_file(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// The kernel's log lines, for tests that look at them: pass HostHooks{nullptr, &capture_log} to the fixture. Clear
// g_log first; every test case starts its own kernel but the buffer is shared.
inline std::mutex g_log_lock;
inline std::vector<std::string> g_log;
inline void capture_log(xkrnl::LogLevel, const char* line) {
    std::lock_guard<std::mutex> guard(g_log_lock);
    g_log.push_back(line);
}
inline int count_log_lines_starting_with(const std::string& prefix) {
    std::lock_guard<std::mutex> guard(g_log_lock);
    int n = 0;
    for (const std::string& line : g_log) n += line.rfind(prefix, 0) == 0;
    return n;
}

// An OBJECT_STRING over its own copy of `text`, both in the test's guest memory, for passing Xbox names to kernel
// functions.
struct XString {
    std::string text;
    xkrnl::OBJECT_STRING& str;
    explicit XString(std::string t)
        : text(std::move(t)), str(test_support::GuestBlock::current()->object<xkrnl::OBJECT_STRING>()) {
        str.Length = xkrnl::USHORT(text.size());
        str.MaximumLength = xkrnl::USHORT(text.size());
        str.Buffer = xmem::GuestPtr<char>::from(test_support::GuestBlock::current()->string(text));
    }
    XString(const XString&) = delete;
    XString& operator=(const XString&) = delete;
    xmem::GuestPtr<xkrnl::OBJECT_STRING> get() { return xmem::GuestPtr<xkrnl::OBJECT_STRING>::from(&str); }
};

// Relative timeouts are negative counts of 100 ns.
inline xkrnl::LARGE_INTEGER relative_ms(int64_t ms) {
    return xkrnl::LARGE_INTEGER{-ms * 10000};
}

// OBJECT_ATTRIBUTES for an absolute Xbox path, in the test's guest memory, for the file functions.
struct XPath {
    XString name;
    xkrnl::OBJECT_ATTRIBUTES& attributes;
    explicit XPath(std::string path)
        : name(std::move(path)),
          attributes(test_support::GuestBlock::current()->object(
              xkrnl::OBJECT_ATTRIBUTES{0, name.get(), xkrnl::OBJ_CASE_INSENSITIVE})) {}
    XPath(const XPath&) = delete;
    XPath& operator=(const XPath&) = delete;
    xmem::GuestPtr<xkrnl::OBJECT_ATTRIBUTES> get() { return xmem::GuestPtr<xkrnl::OBJECT_ATTRIBUTES>::from(&attributes); }
};
