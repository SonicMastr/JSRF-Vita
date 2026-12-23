// jet2.cfg, the environment, and the program's own path.
#include <jet2_platform.h>
#include <windows.h>

#include <string>

#include "doctest.h"
#include "temp_tree.h"

using test_support::TempTree;

namespace {

std::string environment(const char* name) {
    char value[256] = {};
    const DWORD length = GetEnvironmentVariableA(name, value, sizeof value);
    return length ? std::string(value, length) : std::string("<unset>");
}

}  // namespace

TEST_CASE("jet2.cfg: one option a line, comments, a byte order mark and CR line ends") {
    TempTree tree;
    tree.write("jet2.cfg",
               "\xef\xbb\xbf--userdata host0:C:/some folder/save\r\n"
               "# a comment\r\n"
               "\r\n"
               "--data ux0:data/elsewhere\n"
               "--env JSRF_FILES=1\n"
               "--renderer gxm\n"
               "  --log host0:C:/logs/jet2.log  \n"
               "--flag\n");
    jet2::Config config;
    CHECK(jet2::read_config(tree.path("jet2.cfg").c_str(), config) == true);
    CHECK(config.userdata == "host0:C:/some folder/save");
    CHECK(config.data == "ux0:data/elsewhere");
    CHECK(config.log == "host0:C:/logs/jet2.log");
    CHECK(config.cache.empty());
    REQUIRE(config.environment.size() == 1);
    CHECK(config.environment[0].first == "JSRF_FILES");
    CHECK(config.environment[0].second == "1");
    REQUIRE(config.other.size() == 2);
    CHECK(config.other[0].first == "--renderer");
    CHECK(config.other[0].second == "gxm");
    CHECK(config.other[1].first == "--flag");
    CHECK(config.other[1].second.empty());
    CHECK(jet2::read_config(tree.path("none.cfg").c_str(), config) == false);
}

TEST_CASE("the folders follow jet2.cfg, and Jet2's variables are set only for folders it names") {
    TempTree tree;
    SetEnvironmentVariableA("JSRF_DATA", nullptr);
    SetEnvironmentVariableA("JSRF_SAVE", nullptr);
    jet2::Config config;
    config.base = tree.root;
    jet2::apply_config(config);
    // Jet2's host then uses <program folder>game\, save\ and cache\, which is what the letters map to.
    CHECK(environment("JSRF_DATA") == "<unset>");
    CHECK(environment("JSRF_SAVE") == "<unset>");

    config.userdata = tree.path("mine");
    config.data = tree.path("disc");
    config.environment = {{"JET2_TEST_VALUE", "on"}};
    jet2::apply_config(config);
    CHECK(environment("JSRF_SAVE") == tree.path("mine"));
    CHECK(environment("JSRF_DATA") == tree.path("disc"));
    CHECK(environment("JET2_TEST_VALUE") == "on");
    CHECK(HostNativePath(L"T:\\a") == tree.path("mine/a"));
    CHECK(HostNativePath(L"D:\\a") == tree.path("disc/a"));
    CHECK(HostNativePath(L"Z:\\a") == tree.path("cache/a"));   // the base's: never with the saves
    CHECK(environment("JSRF_CACHE") == tree.path("cache"));
    SetEnvironmentVariableA("JSRF_DATA", nullptr);
    SetEnvironmentVariableA("JSRF_SAVE", nullptr);
}

TEST_CASE("environment variables, narrow and wide") {
    CHECK(SetEnvironmentVariableA("JET2_X", "value") == TRUE);
    char tiny[3];
    CHECK(GetEnvironmentVariableA("JET2_X", tiny, sizeof tiny) == 6);  // the room needed
    wchar_t wide[16];
    CHECK(GetEnvironmentVariableW(L"JET2_X", wide, 16) == 5);
    CHECK(std::wstring(wide) == L"value");
    CHECK(SetEnvironmentVariableW(L"JET2_X", nullptr) == TRUE);
    CHECK(GetEnvironmentVariableW(L"JET2_X", wide, 16) == 0);
    CHECK(GetLastError() == ERROR_ENVVAR_NOT_FOUND);
}

TEST_CASE("the program's path is in the base folder, with backslashes") {
    jet2::Config config;
    config.base = "ux0:data/jsrf";
    jet2::apply_config(config);
    wchar_t wide[MAX_PATH];
    CHECK(GetModuleFileNameW(nullptr, wide, MAX_PATH) == 22);
    CHECK(std::wstring(wide) == L"ux0:data\\jsrf\\jet2.exe");
    char narrow[MAX_PATH];
    CHECK(GetModuleFileNameA(nullptr, narrow, MAX_PATH) == 22);
    CHECK(HostRealExecutable() == "ux0:data/jsrf/jet2.exe");
    CHECK(HostNativePath(wide) == "ux0:data/jsrf/jet2.exe");
    CHECK(GetTempPathW(MAX_PATH, wide) > 0);
    CHECK(std::wstring(wide) == L"ux0:data\\jsrf\\temp\\");
    char cut[5];
    CHECK(GetModuleFileNameA(nullptr, cut, sizeof cut) == 5);
    CHECK(std::string(cut) == "ux0:");
}
