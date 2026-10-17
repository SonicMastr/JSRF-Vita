#include <doctest/doctest.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "gles2/program_cache.h"
#include "gles2/shader_identity_log.h"
using namespace rhi::gles2;

namespace {
std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
}  // namespace

TEST_CASE("shader identity log: one file per identity, named by the identity alone, never rewritten") {
    const auto folder = std::filesystem::temp_directory_path() / "jsrf_shader_identity_log_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    // Identities hold arbitrary bytes, newlines and the record's length prefixes included.
    const std::string identity = std::string("JSRF GLES2 program v2 pair semantics\nbindings\n0 in_position\n") +
                                 "vertex 3\nabcfragment 2\n\x01z";
    const std::string name = shader_identity_file_name(identity);
    // The name is the identity's FNV-1a 64 key under a fixed label, so it does not depend on any driver.
    CHECK(name == program_cache_key("JSRF shader identity v1", identity) + ".identity");
    CHECK(name != shader_identity_file_name(identity + " "));
    std::string err;
    REQUIRE_MESSAGE(record_shader_identity(folder.string(), identity, err), err);
    CHECK(read_file(folder / name) == identity);
    // A second sighting of the same identity leaves the file alone.
    std::filesystem::resize_file(folder / name, 3);
    REQUIRE(record_shader_identity(folder.string(), identity, err));
    CHECK(read_file(folder / name).size() == 3);
    // Only the finished file is left behind: no temporary names.
    CHECK(std::distance(std::filesystem::directory_iterator(folder), std::filesystem::directory_iterator()) == 1);
    std::filesystem::remove_all(folder);
}

TEST_CASE("shader identity log: a folder that does not exist is an error") {
    std::string err;
    CHECK_FALSE(record_shader_identity("Z:/jsrf/no/such/folder", "identity", err));
    CHECK(err.find("cannot write") != std::string::npos);
}
