// The log file, and the reason written when the process ends on an error.
#include <jet2_platform.h>
#include <sys/wait.h>
#include <unistd.h>
#include <windows.h>

#include <stdexcept>
#include <string>

#include "doctest.h"
#include "temp_tree.h"

using test_support::TempTree;

namespace {

size_t position(const std::string& text, const char* part) { return text.find(part); }

// Runs body in a child process (which must not return) and gives its exit status.
template <class Body>
int in_child(Body body) {
    jet2::log_flush();
    const pid_t child = fork();
    if (child == 0) {
        body();
        _exit(99);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// Not inline in a noexcept function, so that the compiler cannot see the throw goes nowhere.
__attribute__((noinline)) void throw_uncaught() { throw std::runtime_error("an exception nobody caught"); }
void call_noexcept(void (*body)()) noexcept { body(); }

}  // namespace

TEST_CASE("lines logged before the file is opened are written first, then each in order") {
    TempTree tree;
    jet2::log_line("early %d", 1);
    jet2::log_open(tree.path("jet2.log").c_str());
    jet2::log_line("after %s", "opening");
    OutputDebugStringA("from the game\n");
    jet2::log_flush();
    const std::string text = tree.read("jet2.log");
    CAPTURE(text);
    REQUIRE(position(text, "early 1") != std::string::npos);
    REQUIRE(position(text, "after opening") != std::string::npos);
    REQUIRE(position(text, "from the game") != std::string::npos);
    CHECK(position(text, "early 1") < position(text, "after opening"));
    CHECK(position(text, "after opening") < position(text, "from the game"));
    CHECK(text.find("from the game\n\n") == std::string::npos);
    jet2::log_close();
}

TEST_CASE("the writer thread writes without a flush") {
    TempTree tree;
    jet2::log_open(tree.path("jet2.log").c_str());
    jet2::log_line("written by itself");
    bool found = false;
    for (int i = 0; i < 2000 && !found; ++i) {
        Sleep(1);
        found = tree.read("jet2.log").find("written by itself") != std::string::npos;
    }
    CHECK(found);
    jet2::log_close();
}

TEST_CASE("fatal errors and ExitProcess write why before the process ends") {
    TempTree tree;
    jet2::log_open(tree.path("jet2.log").c_str());
    CHECK(in_child([] { jet2::fatal("broken: %d", 5); }) == 3);
    CHECK(tree.read("jet2.log").find("fatal: broken: 5") != std::string::npos);
    CHECK(in_child([] { ExitProcess(7); }) == 7);
    CHECK(tree.read("jet2.log").find("ExitProcess(7)") != std::string::npos);
    CHECK(in_child([] {
        jet2::install_fatal_handlers();
        call_noexcept(throw_uncaught);
    }) == 3);
    CHECK(tree.read("jet2.log").find("an exception nobody caught") != std::string::npos);
    CHECK(in_child([] {
        jet2::install_fatal_handlers();
        abort();
    }) == 3);
    CHECK(tree.read("jet2.log").find("abort") != std::string::npos);
    jet2::log_close();
}

TEST_CASE("a fatal error with no log open writes its reason to platform.log in the base folder") {
    TempTree tree;
    jet2::log_close();
    CHECK(in_child([] { jet2::fatal("nobody opened the log"); }) == 3);
    CHECK(tree.read("platform.log").find("fatal: nobody opened the log") != std::string::npos);
}
