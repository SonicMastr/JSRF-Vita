// The wait of VitaSDK's pthread library (platform/src/vita/pthread_wait_vita.cpp) for a thread the library made and for
// one it did not make. The library's functions are stand-ins here.
#include "doctest.h"

namespace {

struct Library {
    void* record = nullptr;     // the calling thread's
    int cancellable = 0, plain = 0;
    int semaphore = 0;
    unsigned* timeout = nullptr;
} g_library;

}  // namespace

extern "C" {

void* vitasdk_get_pthread_data(int thread) {
    CHECK(thread == 0);   // the calling thread
    return &g_library.record;
}

int pte_osSemaphorePend(int semaphore, unsigned* timeout) {
    g_library.plain++;
    g_library.semaphore = semaphore;
    g_library.timeout = timeout;
    return 3;
}

int __real_pte_osSemaphoreCancellablePend(int semaphore, unsigned* timeout) {
    REQUIRE(g_library.record != nullptr);   // the library reads it unchecked: the crash
    g_library.cancellable++;
    g_library.semaphore = semaphore;
    g_library.timeout = timeout;
    return 4;
}

int __wrap_pte_osSemaphoreCancellablePend(int semaphore, unsigned* timeout);
}

#include "../../platform/src/vita/pthread_wait_vita.cpp"

TEST_CASE("a thread the pthread library did not make waits without its record") {
    g_library = {};
    unsigned timeout = 20;
    CHECK(__wrap_pte_osSemaphoreCancellablePend(77, &timeout) == 3);
    CHECK(g_library.plain == 1);
    CHECK(g_library.cancellable == 0);
    CHECK(g_library.semaphore == 77);
    CHECK(g_library.timeout == &timeout);
}

TEST_CASE("a pthread waits as before and can be cancelled") {
    g_library = {};
    int record = 0;
    g_library.record = &record;
    CHECK(__wrap_pte_osSemaphoreCancellablePend(78, nullptr) == 4);
    CHECK(g_library.cancellable == 1);
    CHECK(g_library.plain == 0);
    CHECK(g_library.semaphore == 78);
    CHECK(g_library.timeout == nullptr);
}
