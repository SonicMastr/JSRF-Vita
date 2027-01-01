// The port's side of the stage's list job (stage_list_glue.h, M35): its thread on core 2 (role StageList,
// platform/src/placement.cpp), its count and check modes and its line in the log. Without the fourth core (no CapUnlocker) there is
// no thread and the job runs on the game thread, where the old code would have run.
#include <psp2/kernel/processmgr.h>
#include <windows.h>

#include <stdlib.h>
#include <string.h>

#include <jet2_platform.h>

#include <atomic>
#include <string>

#include "../gxm/wake_vita.h"
#include "../profile/ab_switch.h"
#include "host.h"
#include "stage_list_glue.h"
#include "stage_list_known.h"
#include "stage_list_worker.h"

Jet2KnownMeshes jet2_known_meshes;

namespace {

jet2::gxm::SemaWake s_work, s_finished;
jet2::stage_list::HandOver s_hand_over(s_work, s_finished);
bool s_tried;      // whether the thread was asked for
bool s_threaded;   // ... and it runs

// The FPSCR holds the rounding and flush-to-zero modes of the VFP's sums (NEON's are always flush-to-zero).
uint32_t float_control() {
    uint32_t value;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(value));
    return value;
}

DWORD WINAPI worker(void *) {
    s_hand_over.serve([](uint32_t value) { __asm__ volatile("vmsr fpscr, %0" : : "r"(value)); });
    return 0;
}

bool start_worker() {
    if (!jet2::cpu3_usable()) {
        HostLog("stage list: no fourth core: the job runs on the game thread");
        return false;
    }
    std::string err;
    if (!s_work.create("stage list job", err) || !s_finished.create("stage list done", err)) {
        HostLog("stage list: %s: the job runs on the game thread", err.c_str());
        return false;
    }
    jet2::set_next_thread_role(jet2::Role::StageList);
    const HANDLE thread = CreateThread(nullptr, 0, &worker, nullptr, 0, nullptr);
    if (!thread) {
        HostLog("stage list: no thread: the job runs on the game thread");
        return false;
    }
    CloseHandle(thread);   // it lives as long as the program
    return true;
}

// a mesh whose box is outside the view is not drawn, though its sphere is seen (M68, mesh_boxes.h)
jet2::ab::Switch s_boxes("JET2_M68_BOXES");

bool env_on(const char * name) {
    const char * value = getenv(name);
    return value != nullptr && strcmp(value, "0") != 0;
}

// An option of the environment, read when it is first asked for: the options file is read after the static objects are
// made. Two threads may both read it. A function's static would be as good, but every ask of one passes a barrier,
// which waits for all the core's loads and stores (0.09 ms a frame in 99th Street).
class Option {
public:
    explicit constexpr Option(const char * name) : name_(name) {}
    bool on() {
        int on = on_.load(std::memory_order_relaxed);
        if (on == kUnread) on_.store(on = env_on(name_), std::memory_order_relaxed);
        return on != 0;
    }

private:
    static constexpr int kUnread = -1;
    const char * name_;
    std::atomic<int> on_{kUnread};
};
Option s_counting("JET2_M35_COUNT"), s_checking("JET2_M35_CHECK");

}  // namespace

extern "C" void jet2_list_post(void (*run)(void *), void * argument) {
    if (!s_tried) {
        s_tried = true;
        s_threaded = start_worker();
    }
    if (s_threaded) {
        s_hand_over.post(run, argument, float_control());
    } else {
        run(argument);
    }
}

extern "C" void jet2_list_wait(void) {
    if (s_threaded) s_hand_over.wait([] { return (uint64_t)sceKernelGetProcessTimeWide(); });
}

extern "C" void jet2_list_publish(unsigned * cell, unsigned value) { __atomic_store_n(cell, value, __ATOMIC_RELEASE); }
extern "C" unsigned jet2_list_published(const unsigned * cell) { return __atomic_load_n(cell, __ATOMIC_ACQUIRE); }

extern "C" unsigned long long jet2_list_now_us(void) { return sceKernelGetProcessTimeWide(); }

extern "C" int jet2_list_counting(void) { return s_counting.on(); }

extern "C" int jet2_list_checking(void) { return s_checking.on(); }

extern "C" int jet2_list_boxes(void) { return s_boxes.on(); }

extern "C" void jet2_list_report(const Jet2ListNumbers * n) {
    const double lists = n->lists ? n->lists : 1;
    HostLog("stage list: %u lists (%u no job, %u stage, %u matrix, %u regions, %u volume, %u full, %u not asked); "
            "a list: %.1f objects, %.1f none visible, %.1f meshes, %.1f hidden; job %.0f us (most %u), waited %.1f us "
            "(most %u); left out %.1f; static %.1f objects, %.1f none visible, %.1f meshes, %.1f hidden, left out "
            "%.1f, %u other inputs, %u late; boxes hid %.1f meshes (%.1f parts), %.1f seen meshes have no box; "
            "differ %u lists, %u matrices, %u meshes, %u hidden",
            n->lists, n->not_started, n->other_stage, n->other_matrix, n->other_regions, n->other_volume, n->too_many,
            n->not_asked, n->objects / lists, n->hidden_objects / lists, n->meshes / lists, n->hidden_meshes / lists,
            n->job_us / lists, n->job_us_most, n->wait_us / lists, n->wait_us_most, n->skipped / lists,
            n->static_objects / lists, n->static_hidden / lists, n->static_meshes / lists,
            n->static_hidden_meshes / lists, n->static_skipped / lists, n->static_other, n->static_late,
            n->box_hidden / lists, n->box_parts / lists, n->no_box / lists, n->differ_list,
            n->differ_matrix, n->differ_mesh, n->differ_hidden);
}
