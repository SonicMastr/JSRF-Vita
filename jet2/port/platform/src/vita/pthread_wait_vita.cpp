// A wait of VitaSDK's pthread library that also works on a thread the library did not make.
//
// The library keeps a record for every thread pthread_create makes, with the event flag that pthread_cancel sets.
// pte_osSemaphoreCancellablePend, the wait under pthread_cond_wait and sem_wait, reads that flag through the calling
// thread's record without asking whether there is one, and the threads made with sceKernelCreateThread (the device
// thread, the render thread, the game's own) have none: null is read and the program ends.
//
// No code of ours waits on a condition there, but the C++ runtime does: when two threads come to the same
// function-local static and one is still making it, the other waits for it that way (__cxa_guard_acquire). So the
// program ended in some starts only, when the device thread and another one met at the static of
// profile/cpu_counters_vita.cpp in their first frame (core dump of 2026-12-24).
//
// A thread without a record cannot be cancelled either, so the library's plain wait does all that is needed. The link
// sends every call of the function here (-Wl,--wrap, build/link.py).

extern "C" {

// Where the library keeps the thread's record (vitasdk/utils.h); thread 0 is the calling one.
void* vitasdk_get_pthread_data(int thread);

// The library's two waits (its pte_osal.h): the semaphore, and the longest time in milliseconds or null for no end.
int pte_osSemaphorePend(int semaphore, unsigned int* timeout_ms);
int __real_pte_osSemaphoreCancellablePend(int semaphore, unsigned int* timeout_ms);

int __wrap_pte_osSemaphoreCancellablePend(int semaphore, unsigned int* timeout_ms) {
    const bool has_record = *static_cast<void**>(vitasdk_get_pthread_data(0)) != nullptr;
    return has_record ? __real_pte_osSemaphoreCancellablePend(semaphore, timeout_ms)
                      : pte_osSemaphorePend(semaphore, timeout_ms);
}

}
