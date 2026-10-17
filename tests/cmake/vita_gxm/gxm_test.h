// A minimal test registry for the libgxm shim project (plan Task 25), in the style of the other tests/cmake projects:
// no framework, a failed require() throws, and main() (run_tests.cpp) runs every registered test.
//
// A later task adds tests either to run_tests.cpp or to a new .cpp listed in GXM_TEST_SOURCES (see CMakeLists.txt):
//
//     GXM_TEST("a reservation comes before each draw that needs a default buffer") {
//         shim_reset();
//         ... drive the renderer under test, then inspect shim_calls() / shim_violations() ...
//         require(shim_violations().empty(), "no violations");
//     }
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

struct GxmTestCase {
    const char* name;
    void (*run)();
};

inline std::vector<GxmTestCase>& gxm_test_registry() {
    static std::vector<GxmTestCase> registry;
    return registry;
}

struct GxmTestRegistrar {
    GxmTestRegistrar(const char* name, void (*run)()) { gxm_test_registry().push_back({name, run}); }
};

inline void require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error(what);
}

#define GXM_TEST_CONCAT2(a, b) a##b
#define GXM_TEST_CONCAT(a, b) GXM_TEST_CONCAT2(a, b)
#define GXM_TEST(name)                                                                              \
    static void GXM_TEST_CONCAT(gxm_test_body_, __LINE__)();                                        \
    static GxmTestRegistrar GXM_TEST_CONCAT(gxm_test_registrar_, __LINE__)(                         \
        name, &GXM_TEST_CONCAT(gxm_test_body_, __LINE__));                                          \
    static void GXM_TEST_CONCAT(gxm_test_body_, __LINE__)()
