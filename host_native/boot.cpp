#include "boot.h"

#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>
#include <game/x87.h>
#include <game/render_sink.h>
#include <game_overrides.h>
#include <game_services.h>
#include <guest_service.h>
#include <guest_calls.h>
#include <guest_memory.h>
#include <kernel_imports.h>
#include <model_walker_install.h>
#include <collision_gather_install.h>
#include <material_record_install.h>
#include <attachment_install.h>
#include <task_walk.h>
#include <task_walk_install.h>
#include <billboard_group_install.h>
#include <draw_overlap.h>
#include <early_visibility.h>
#include <page_census.h>
#include <object_snapshot.h>
#include <pose_snapshot.h>
#include <draw_thread.h>
#include <split_updates.h>
#include <overrides.h>
#include <scratch_lock.h>
#include <rhi/rhi.h>
#include <rhi/frame_census.h>
#include <rhi/gxm_renderer.h>
#include <xapi/input.h>
#include <xapi/time.h>
#include <xapi/xpp.h>
#include <xd3d8/xd3d8.h>
#include <xdsound/xdsound.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "frame_recorder.h"
#include "frame_replay.h"
#include "frame_stats.h"
#include "gxm_identities.h"
#include "gxm_options.h"
#include "lockstep/cri_glue.h"
#include "lockstep/frame_lockstep.h"
#include "lockstep/header.h"
#include "lockstep/watchdog.h"
#include "lockstep/zcache.h"
#include "log.h"
#include "pacing/draw_tick.h"
#include "pacing/game_tick.h"
#include "pacing/stall_watch.h"
#include "patch/row_choice.h"
#include "patch/xdk_policy.h"
#include "platform.h"
#include "render_loop.h"
#include "render_stall.h"
#include "run_measurements.h"
#include "vita_capture_control.h"
#include "run_setup.h"
#include "vita/budget.h"   // constants only, unless on the Vita
#include "frame_arena_plan.h"
#if defined(__vita__)
#include "vita/frame_arenas.h"
#endif
#include "symbols/csv.h"
#include "symbols/symbol_db.h"
#include "util/file.h"
#include "xbe/xbe.h"

#if defined(__vita__)
#include <psp2/kernel/processmgr.h>
#endif

#if defined(JSRF_HAVE_RECOMP)
// The generated translation of the user's XBE (game_recomp, spec M13-D1), built with the native call macros.
namespace game::recomp::generated {
void register_translation();
}
#endif

namespace host::native_host {
namespace {

constexpr uint32_t kExpectedTitleId = 0x5345000A;   // Jet Set Radio Future (NTSC-U), spec §4
constexpr uint32_t kExpectedVersion = 1;            // certificate version, spec §4
std::atomic<xkrnl::Kernel*> g_kernel{nullptr};   // set after construction, lives until process exit

// Spec M19: the serial draw thread. A job's worker takes the D3D front for the job and gives it back (the front checks
// the thread that enters it), through these hooks: the runtime itself depends on no D3D library.
bool g_draw_thread_on = false;
xd3d8::FrontOwner g_front_before_job;
void draw_job_begin() { g_front_before_job = xd3d8::take_front(); }
void draw_job_end() { xd3d8::restore_front(g_front_before_job); }

// Spec M19-D2's amendment: --draw-thread overlap (host_native/runtime/draw_overlap.h). Only the game thread writes the
// front's owner: the draw thread's before each post, its own again after each join. The draw thread names itself once,
// before the game thread's first post (which waits for it), so g_draw_front is written before the game thread reads it.
bool g_overlap_on = false;
xd3d8::FrontOwner g_draw_front;
xd3d8::FrontOwner g_game_front;
void overlap_draw_started() { g_draw_front = xd3d8::this_thread_as_front(); }
void overlap_front_to_draw() {
    g_game_front = xd3d8::take_front();   // the owner until now: the game thread itself
    xd3d8::restore_front(g_draw_front);
}
void overlap_front_to_game() { xd3d8::restore_front(g_game_front); }
// The joins the open job needs before the game thread goes on (spec M19-D4): a D3D entry (the front is the game
// thread's after the join; another thread's entry stays a foreign one), a task deletion, a transform scratch user.
// (The run lists' join, which the draw needs most, is the overlap's own: install_draw_overlap.)
bool overlap_foreign_entry() { return native::join_draw_job(native::JoinReason::Direct3D); }
void overlap_join_for_delete() { native::join_draw_job(native::JoinReason::Delete); }
void overlap_join_for_scratch() { native::join_draw_job(native::JoinReason::Scratch); }
// The draw thread's matrix stack is the decompiled matrix rows' (game::matrix::stack_global): a translated matrix
// function would use the game thread's.
bool matrix_rows_selected() {
    for (const native::GameOverride& row : native::game_overrides())
        if (std::strncmp(row.name, "matrix::", 8) == 0 && !native::game_row_matches(row.address, row.entry, row.shape))
            return false;
    return true;
}

// Ends the process with `code` after logging `line`. Guest threads may still be running, so nothing is torn down.
[[noreturn]] void end_process(unsigned code, const char* line) {
    if (code == 0) {
        const auto counts = game::x87::portable_counts();
        for (size_t i = 0; i < counts.size(); ++i)
            log::write(log::Level::Info, "portable x87: %s %llu calls",
                       game::x87::portable_sequence_name(game::x87::PortableSequence(i)),
                       static_cast<unsigned long long>(counts[i]));
        // Spec M20-D2: decompiled code's calls through the guest-call registry, by how they ran.
        const native::GuestServiceCounts guest = native::guest_service_counts();
        log::write(log::Level::Info, "guest calls: %llu direct, %llu through the translation",
                   static_cast<unsigned long long>(guest.direct), static_cast<unsigned long long>(guest.translated));
        if (g_draw_thread_on)
            log::write(log::Level::Info, "draw thread: serial, %llu jobs",
                       static_cast<unsigned long long>(native::draw_jobs()));
        if (native::split_updates_on()) {
            // Spec M25-D3: how often the native update walk split a run, and how long the game thread waited.
            const native::SplitCounts s = native::split_counts();
            log::write(log::Level::Info,
                       "split updates: %llu runs, %llu tasks (%llu on the worker); %llu short runs and %llu refused "
                       "ran serially; the game thread waited %.1f ms",
                       static_cast<unsigned long long>(s.runs), static_cast<unsigned long long>(s.tasks),
                       static_cast<unsigned long long>(s.worker_tasks), static_cast<unsigned long long>(s.short_runs),
                       static_cast<unsigned long long>(s.refused), double(s.waited_ns) / 1e6);
        }
        if (g_overlap_on) {
            const native::OverlapCounts c = native::overlap_counts();
            const auto joins = [&c](native::JoinReason r) { return static_cast<unsigned long long>(c.joins[size_t(r)]); };
            const auto ms = [&c](native::JoinReason r) { return double(c.waited_ns[size_t(r)]) / 1e6; };
            using R = native::JoinReason;
            log::write(log::Level::Info,
                       "draw thread: overlap, %llu jobs, %llu skipped, %llu inline; joins: turn %llu (%.1f ms), delete %llu (%.1f ms), "
                       "run list %llu (%.1f ms), d3d %llu (%.1f ms), scratch %llu (%.1f ms); a scratch join began %.2f ms after its post; "
                       "%llu deferred frees, %llu deferred calls; emitter gate: %llu jobs, %llu waited %.1f ms; before it %.2f ms a job, after it %.2f ms; "
                       "ticks: %llu, %.2f a job, %llu asked to skip but did not fit the frame; boundary joins %llu (%.1f ms)",
                       static_cast<unsigned long long>(c.jobs), static_cast<unsigned long long>(c.skipped_draws),
                       static_cast<unsigned long long>(c.inline_tails),
                       joins(R::Turn), ms(R::Turn), joins(R::Delete), ms(R::Delete), joins(R::RunList),
                       ms(R::RunList), joins(R::Direct3D), ms(R::Direct3D), joins(R::Scratch), ms(R::Scratch),
                       c.joins[size_t(R::Scratch)] ? double(c.since_post_ns[size_t(R::Scratch)]) / 1e6 / double(c.joins[size_t(R::Scratch)]) : 0.0,
                       static_cast<unsigned long long>(c.deferred_frees),
                       static_cast<unsigned long long>(c.deferred_calls), static_cast<unsigned long long>(c.part2_gates),
                       static_cast<unsigned long long>(c.part2_waits), double(c.part2_wait_ns) / 1e6,
                       c.part2_gates ? double(c.part1_ns) / 1e6 / double(c.part2_gates) : 0.0,
                       c.part2_gates ? double(c.part2_ns) / 1e6 / double(c.part2_gates) : 0.0,
                       static_cast<unsigned long long>(c.ticks), c.jobs ? double(c.ticks) / double(c.jobs) : 0.0,
                       static_cast<unsigned long long>(c.not_fitting), joins(R::Boundary), ms(R::Boundary));
        }
        if (g_overlap_on) {
            const native::PoseSnapshotCounts pose = native::pose_snapshot_counts();
            log::write(log::Level::Info, "draw thread: pose copies: %llu posts, %.1f models and %.0f bytes copied a post, %llu registered at the last, %llu refused",
                       static_cast<unsigned long long>(pose.posts), pose.posts ? double(pose.models) / double(pose.posts) : 0.0,
                       pose.posts ? double(pose.bytes) / double(pose.posts) : 0.0, static_cast<unsigned long long>(pose.registered),
                       static_cast<unsigned long long>(pose.refused));
            const native::ObjectSnapshotCounts snap = native::object_snapshot_counts();
            log::write(log::Level::Info, "draw thread: object copies: %llu posts, %.1f objects and %.0f bytes copied a post, %llu registered at the last, %llu past the arena; %.1f model proxies and %.1f chain copies a post (spec M19-D18), %llu models and %llu chain fields refused in all",
                       static_cast<unsigned long long>(snap.posts), snap.posts ? double(snap.copied) / double(snap.posts) : 0.0,
                       snap.posts ? double(snap.bytes) / double(snap.posts) : 0.0,
                       static_cast<unsigned long long>(snap.registered), static_cast<unsigned long long>(snap.overflow),
                       snap.posts ? double(snap.models) / double(snap.posts) : 0.0,
                       snap.posts ? double(snap.chains) / double(snap.posts) : 0.0, static_cast<unsigned long long>(snap.models_refused),
                       static_cast<unsigned long long>(snap.chains_refused));
            const native::OverlapCounts oc = native::overlap_counts();
            log::write(log::Level::Info, "draw thread: reverse gate (the H, G, X, E, W and 0x290 classes' methods wait for their draw): %llu calls, %llu waited for %.2f ms in all, %llu timeouts; the H draw ran in passes 0x%X",
                       static_cast<unsigned long long>(oc.reverse_calls), static_cast<unsigned long long>(oc.reverse_waits),
                       double(oc.reverse_wait_ns) / 1e6, static_cast<unsigned long long>(oc.reverse_timeouts), native::h_draw_pass_mask());
            {
                // By class, in kReverseClasses' order (reverse_classes.h), each with the pass whose start releases it.
                constexpr const char* kClassNames[] = {"H", "G", "X", "E", "W", "0x290"};
                static_assert(sizeof kClassNames / sizeof kClassNames[0] == native::kReverseClassCount, "a name for each reverse class");
                std::string by_class;
                for (size_t i = 0; i < native::kReverseClassCount; ++i) {
                    char part[96];
                    std::snprintf(part, sizeof part, "%s%s (after 0x%X) %llu waits %.1f ms", i ? ", " : "", kClassNames[i],
                                  unsigned(native::kReverseClasses[i].draw_pass), static_cast<unsigned long long>(oc.class_waits[i]),
                                  double(oc.class_wait_ns[i]) / 1e6);
                    by_class += part;
                }
                std::string passes;
                for (size_t i = 0; i < native::kDrawPassCount; ++i) {
                    if (!oc.pass_starts[i]) continue;
                    char part[48];
                    std::snprintf(part, sizeof part, "%s0x%X %.2f", passes.empty() ? "" : ", ", unsigned(native::kDrawPassOrder[i]),
                                  double(oc.pass_start_ns[i]) / 1e6 / double(oc.pass_starts[i]));
                    passes += part;
                }
                if (native::early_visibility_installed()) {
                    // Spec M19-D17: the pre-walks, the pass's checks and every count that says the early words were not the pass's.
                    const native::EarlyVisibilityCounts ev = native::early_visibility_counts();
                    std::string early, arguments, unwalked;
                    for (size_t i = 0; i < native::kReverseClassCount; ++i) {
                        char part[64];
                        std::snprintf(part, sizeof part, "%s%s %llu", i ? ", " : "", kClassNames[i], static_cast<unsigned long long>(ev.unwalked[i]));
                        unwalked += part;
                        std::snprintf(part, sizeof part, "%s%s %llu", i ? ", " : "", kClassNames[i], static_cast<unsigned long long>(oc.class_early[i]));
                        early += part;
                        std::snprintf(part, sizeof part, "%s%s 0x%llX", i ? ", " : "", kClassNames[i], static_cast<unsigned long long>(ev.arguments[i]));
                        arguments += part;
                    }
                    log::write(log::Level::Info,
                               "draw thread: early visibility: %llu viewport passes pre-walked, %llu calls; the pass's own calls %llu checked, "
                               "%llu differed, %llu out of order, %llu unmatched; %llu never reached; %llu later-view calls; gates let through "
                               "early by class: %s; draw arguments by class: %s; calls in jobs not pre-walked by class: %s; %llu viewport "
                               "passes not pre-walked; %llu calls on objects not copied (their gates kept)",
                               static_cast<unsigned long long>(ev.prewalks), static_cast<unsigned long long>(ev.calls),
                               static_cast<unsigned long long>(ev.checked), static_cast<unsigned long long>(ev.differed),
                               static_cast<unsigned long long>(ev.out_of_order), static_cast<unsigned long long>(ev.unmatched),
                               static_cast<unsigned long long>(ev.not_reached), static_cast<unsigned long long>(ev.later_views),
                               early.c_str(), arguments.c_str(), unwalked.c_str(), static_cast<unsigned long long>(ev.skipped),
                               static_cast<unsigned long long>(ev.uncopied));
                }
                log::write(log::Level::Info, "draw thread: reverse gate by class: %s; from the last waited gate to the post %.2f ms (%llu posts)",
                           by_class.c_str(), oc.gated_posts ? double(oc.gate_to_post_ns) / 1e6 / double(oc.gated_posts) : 0.0,
                           static_cast<unsigned long long>(oc.gated_posts));
                log::write(log::Level::Info, "draw thread: a job runs %.2f ms (%llu jobs); its passes begin, ms after its start: %s",
                           oc.job_runs ? double(oc.job_run_ns) / 1e6 / double(oc.job_runs) : 0.0,
                           static_cast<unsigned long long>(oc.job_runs), passes.c_str());
            }
            log::write(log::Level::Info,
                       "draw thread: between two jobs %.3f ms (%llu gaps): the join's epilogue %.3f ms (merge %.3f), the post's preparation %.3f ms, the wait for the draw's first read %.3f ms (%llu timeouts), the copies made beside the draw %.3f ms (poses %.3f, objects %.3f)",
                       oc.gaps ? double(oc.gap_ns) / 1e6 / double(oc.gaps) : 0.0, static_cast<unsigned long long>(oc.gaps),
                       oc.jobs ? double(oc.epilogue_ns) / 1e6 / double(oc.jobs) : 0.0, oc.jobs ? double(oc.merge_ns) / 1e6 / double(oc.jobs) : 0.0,
                       oc.jobs ? double(oc.post_prep_ns) / 1e6 / double(oc.jobs) : 0.0, oc.jobs ? double(oc.read_wait_ns) / 1e6 / double(oc.jobs) : 0.0,
                       static_cast<unsigned long long>(oc.read_timeouts), oc.jobs ? double(oc.copy_ns) / 1e6 / double(oc.jobs) : 0.0,
                       oc.jobs ? double(oc.pose_post_ns) / 1e6 / double(oc.jobs) : 0.0, oc.jobs ? double(oc.object_post_ns) / 1e6 / double(oc.jobs) : 0.0);
            log::write(log::Level::Info, "draw thread: object registry culled %llu unreadable, %llu by vtable; merged %llu words, %llu conflicts, %llu merges refused (the block no longer the one copied)",
                       static_cast<unsigned long long>(snap.culled_unreadable), static_cast<unsigned long long>(snap.culled_vtable),
                       static_cast<unsigned long long>(snap.merged_words), static_cast<unsigned long long>(snap.merge_conflicts),
                       static_cast<unsigned long long>(snap.merge_dead));
            std::string by_class;
            for (size_t i = 0; i < std::size(native::kSnapshotClasses); ++i)
                by_class += (i ? ", " : "") + std::to_string(snap.posts ? double(snap.copied_by_class[i]) / double(snap.posts) : 0.0).substr(0, 4);
            log::write(log::Level::Info, "draw thread: object copies a post by class (vtable order of kSnapshotClasses): %s", by_class.c_str());
        }
        uintptr_t low = 0, high = 0;
        size_t committed = 0;
        if (xplat_thread_host_stack_range(&low, &high) && xplat_stack_committed_bytes(low, high, &committed))
            log::write(log::Level::Info, "host stack: main %llu bytes reserved, %llu committed",
                       static_cast<unsigned long long>(high - low), static_cast<unsigned long long>(committed));
        if (const auto peak = platform::heap_high_water())
            log::write(log::Level::Info, "host heap: high water %llu bytes (runtime allocation payloads)",
                       static_cast<unsigned long long>(*peak));
        if (auto* kernel = g_kernel.load()) {
            for (const auto& stack : kernel->host_stack_usage())
                log::write(log::Level::Info, "host stack: guest thread %u %llu bytes reserved, %llu committed (%s)",
                           unsigned(stack.id), static_cast<unsigned long long>(stack.reserved_bytes),
                           static_cast<unsigned long long>(stack.committed_bytes),
                           stack.exited ? "exited" : "live");
            const auto usage = kernel->arena_usage();
            log::write(log::Level::Info,
                       "arena budget: peak %llu bytes reserved, %llu bytes committed, highest end 0x%08X (pool included)",
                       static_cast<unsigned long long>(usage.peak_reserved_bytes),
                       static_cast<unsigned long long>(usage.peak_committed_bytes), unsigned(usage.peak_end));
        }
    }
    log::write(code == 0 ? log::Level::Info : log::Level::Error, "%s", line);
    log::flush();
    std::fflush(nullptr);
#if defined(__vita__)
    sceKernelExitProcess(int(code));   // VitaSDK processmgr.h; M15-D9: guest threads must not survive this run.
#endif
    platform::exit_process_now(int(code));
}

// M17-D3: the block --gxm-headroom-bytes holds for the whole run. Ordinary cached memory from the heap, every 4 KiB page
// touched so the pages are really backed, held until the process ends: the threads the game creates later must fit beside it.
// Gate D15.2 uses it to check that the GXM process leaves room for them; it is the host's own, whichever renderer runs.
std::unique_ptr<uint8_t[]> g_headroom;

void hold_headroom(uint64_t bytes) {
    if (bytes == 0) return;
    // The option is a 64-bit number and the Vita's size_t 32 bits: a larger block cannot be held, and casting it would
    // allocate less (or nothing) while the log claimed the whole size.
    size_t size = 0;
    if (!headroom_block_size(bytes, SIZE_MAX, size)) {
        log::write(log::Level::Error, "headroom: %llu bytes do not fit this build's address space (--gxm-headroom-bytes)",
                   static_cast<unsigned long long>(bytes));
        end_process(1, "headroom: the block does not fit this build's address space");
    }
    g_headroom.reset(new (std::nothrow) uint8_t[size]);
    if (!g_headroom) {
        log::write(log::Level::Error, "headroom: cannot hold %llu bytes (--gxm-headroom-bytes)",
                   static_cast<unsigned long long>(bytes));
        end_process(1, "headroom: the block does not fit beside the GPU pools");
    }
    constexpr size_t kPage = 4096;
    for (size_t offset = 0; offset < size; offset += kPage) g_headroom[offset] = uint8_t(offset >> 12);
    g_headroom[size - 1] = 1;
    log::write(log::Level::Info, "headroom: holding %llu bytes, every page touched (--gxm-headroom-bytes)",
               static_cast<unsigned long long>(bytes));
}

void kernel_log(xkrnl::LogLevel level, const char* message) {
    log::Level l = log::Level::Info;
    if (level == xkrnl::LogLevel::Warn) l = log::Level::Warn;
    if (level == xkrnl::LogLevel::Error) l = log::Level::Error;
    log::write(l, "%s", message);
}

void on_lockstep_failed(const char*) {
    end_process(4, "lockstep: stopped (exit code 4)");
}

// Translated code reached something nothing runs: an address with no translation and no host function, a kernel
// function with no implementation, or a trapped XDK function. Exit code 0x7A, as the hybrid host's traps (README).
constexpr unsigned kTrapExitCode = 0x7A;

void on_native_stop(const char* line) {
    end_process(kTrapExitCode, line);
}

void on_xdk_trap(const char* name, uint32_t address) {
    char line[256];
    std::snprintf(line, sizeof line, "TRAP xdk %s (0x%08X)", name, unsigned(address));
    end_process(kTrapExitCode, line);
}

// game::kernel's fatal service (spec M11-D2, D4), as on the hybrid host: decompiled code reached a path its survey
// showed was dead, or a kernel service was missing. Logs `game: <message>` and ends the run with exit code 6.
void on_game_fatal(const char* message) {
    log::write(log::Level::Error, "game: %s", message);
    end_process(6, "game: stopped (exit code 6)");
}

// RDTSC in translated code (spec M13-D12), and the frame stats' game clock: the kernel's virtual clock on
// QueryPerformanceCounter's 733 MHz scale in deterministic mode, host time otherwise (spec M3a-D6).
uint64_t game_ticks() {
    return xapi::performance_ticks_from_ns(xkrnl::virtual_clock_now_ns().value_or(xplat_monotonic_ns()));
}

lockstep::FrameLockstep* g_frame_lockstep = nullptr;
void on_frame_presented(uint64_t frame) {
    g_frame_lockstep->on_frame(frame);
}

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string describe_cert(const xbe::Certificate& c) {
    return "title " + symbols::hex8(c.title_id) + " version " + std::to_string(c.version) + " region " +
           std::to_string(c.region);
}

// Maps the XBE into guest memory as its loader would: the headers at the base (native XAPI reads the certificate
// pointer at 0x10118 and CreateThread's default stack size at 0x10130, spec M2-D3), then every section at its virtual
// address, the part the file does not hold zero-filled.
bool map_xbe(const xbe::Image& img, native::GuestMemory& memory, std::string& err) {
    if (!memory.commit_image(img.base, img.size_of_image)) {
        err = "the XBE's image (" + symbols::hex8(img.base) + " + " + symbols::hex8(img.size_of_image) +
              ") does not fit below the arena";
        return false;
    }
    const uint32_t headers = std::min<uint32_t>(img.size_of_headers, uint32_t(img.file.size()));
    std::memcpy(xmem::host<void>(img.base), img.file.data(), headers);
    for (const xbe::Section& s : img.sections) {
        if (s.virtual_address < img.base || s.virtual_address + s.virtual_size > img.base + img.size_of_image) {
            err = "section " + s.name + " lies outside the XBE's image";
            return false;
        }
        const uint32_t n = std::min(s.raw_size, s.virtual_size);
        std::memcpy(xmem::host<void>(s.virtual_address), img.file.data() + s.raw_address, n);
        std::memset(xmem::host<uint8_t>(s.virtual_address) + n, 0, s.virtual_size - n);
    }
    return true;
}

// Every XDK function a library replaces, by its xdk.csv name.
std::map<std::string, xkrnl::XdkReplacement> xdk_replacements() {
    std::map<std::string, xkrnl::XdkReplacement> rows;
    for (const auto* table : {&xd3d8::replacements(), &xdsound::replacements(), &xapi::input_replacements(),
                              &xapi::time_replacements(), &xapi::xpp_replacements()})
        for (const xkrnl::XdkReplacement& r : *table) rows[r.name] = r;
    return rows;
}

struct XdkCounts {
    size_t registered = 0;
    size_t trapped = 0;
    size_t native = 0;
};

// The XDK policy (host_common/patch/xdk_policy.h), applied as overrides of the translation (spec M14-D11): a replaced
// function runs its library's adapter, a trapped one stops the run naming it, and the rest run their translation.
// Spec M22-R8: the render library's constant dispatcher calls D3DDevice_SetVertexShaderConstant (0x001905F0) as a C++
// function when the XDK replacement owns that address here, in place of the guest-call registry. The sink is the same
// function the registry's word invoker calls (xd3d8/replacements.cpp row), so the call has the same effect.
void vertex_constant_sink(int32_t first_register, xmem::GuestAddr data, uint32_t count) {
    xd3d8::D3DDevice_SetVertexShaderConstant(first_register, xmem::GuestPtr<const float>::at(data), count);
}

void install_vertex_constant_sink(const std::vector<native::GuestServiceRow>& xdk_direct, bool front) {
    constexpr uint32_t kSetVertexShaderConstant = 0x001905F0;
    game::render::g_vertex_constant_sink = nullptr;
    // Spec M26: with the front on its own core the call must go through its front entry, which the registry reaches.
    if (front) return;
    for (const native::GuestServiceRow& row : xdk_direct)
        if (row.address == kSetVertexShaderConstant && row.direct) game::render::g_vertex_constant_sink = &vertex_constant_sink;
}

// Spec M26: the call log's size (a power of two). It holds the front thread's lag, not a tick (a heavy tick logs about
// 1.2 MiB on the device, mostly index lists), and it is small so that it stays in the cache the two cores share: a
// 1 MiB ring that every record passes through missed on nearly every line written (devkit session s83). A front thread
// that falls more than the ring behind makes the game thread wait (the room waits of the d3d front line).
constexpr uint32_t kFrontLogBytes = 128u << 10;

// Spec M26-D5: the XGRAPHC functions run translated, and the header setters among them rewrite resource headers a
// logged call may still read; each drains the log first. A fixed set of thunks, one per function, each calling the
// translation it replaced.
constexpr size_t kMaxXgraphcDrains = 32;
game::recomp::Function g_xgraphc_translations[kMaxXgraphcDrains] = {};
template <size_t I>
void xgraphc_drain(game::recomp::Cpu& c) {
    xd3d8::front_drain();
    g_xgraphc_translations[I](c);
}
template <size_t... I>
constexpr std::array<game::recomp::Function, sizeof...(I)> xgraphc_thunks(std::index_sequence<I...>) {
    return {&xgraphc_drain<I>...};
}

bool install_xgraphc_drains(const symbols::SymbolDb& syms, size_t& count, std::string& err) {
    static constexpr std::array<game::recomp::Function, kMaxXgraphcDrains> thunks =
        xgraphc_thunks(std::make_index_sequence<kMaxXgraphcDrains>{});
    count = 0;
    for (const symbols::XdkSym& x : syms.xdk()) {
        if (x.library != "XGRAPHC" || x.redirect) continue;
        // XGCompressRect's seven DXT helpers (0x00182C97-0x00183E10) touch no resource header and run once per block:
        // only their entry, XGCompressRect, drains (the whole-branch review, 2026-11-05).
        if (x.address >= 0x00182C97 && x.address <= 0x00183E10) continue;
        const game::recomp::Function translation = game::recomp::find_function(x.address);
        if (!translation) continue;
        if (count == kMaxXgraphcDrains) {
            err = "--d3d-front: more XGRAPHC functions than drain thunks";
            return false;
        }
        g_xgraphc_translations[count] = translation;
        if (!native::override_with_function(x.address, thunks[count])) {
            err = "--d3d-front: cannot override " + x.name;
            return false;
        }
        ++count;
    }
    return true;
}

// `front` (spec M26, --d3d-front deferred|thread): each D3D row's front entry goes in its slot instead of its adapter,
// and its front word invoker in the direct registry, so decompiled code's calls of it reach the front too.
bool override_xdk(const symbols::SymbolDb& syms, XdkCounts& counts, std::vector<native::GuestServiceRow>& direct,
                  bool front, std::string& err) {
    const std::map<std::string, xkrnl::XdkReplacement> rows = xdk_replacements();
    size_t used = 0;
    for (const symbols::XdkSym& x : syms.xdk()) {
        const symbols::FunctionSym* f = syms.function_containing(x.address);
        const auto row = rows.find(x.name);
        const patch::XdkOutcome outcome = patch::decide_xdk(x, f ? f->section : std::string(), row != rows.end());
        if (outcome == patch::XdkOutcome::Registered) {
            if (!native::pops_like_original(x.address, row->second.shape, err)) {
                err = "XDK replacement " + x.name + " at " + symbols::hex8(x.address) + " " + err;
                return false;
            }
            const bool front_entry = front && row->second.front != nullptr;
            if (!native::override_with_adapter(x.address, front_entry ? row->second.front : row->second.native)) {
                err = "XDK replacement " + x.name + ": no translated function at " + symbols::hex8(x.address);
                return false;
            }
            ++used;
            ++counts.registered;
            // Spec M20-D3: decompiled code's calls of it run it from dwords, while its slot holds this adapter.
            direct.push_back(native::GuestServiceRow{x.address, game::recomp::find_function(x.address),
                                                     front_entry ? row->second.front_direct : row->second.direct,
                                                     row->second.conv,
                                                     row->second.shape.stack_bytes, true});
        } else if (outcome == patch::XdkOutcome::Trapped) {
            // A function nothing translated reaches has no entry to override; nothing can call it either.
            native::override_with_trap(x.address, x.name.c_str());
            ++counts.trapped;
        } else if (outcome == patch::XdkOutcome::Native) {
            ++counts.native;
        }
    }
    if (used != rows.size()) {
        std::string names;
        for (const auto& [name, r] : rows) {
            bool found = false;
            for (const symbols::XdkSym& x : syms.xdk()) found = found || (x.name == name && x.redirect);
            if (!found) names += " " + name;
        }
        err = "registered XDK functions that no redirect=yes xdk.csv row matches:" + names;
        return false;
    }
    return true;
}

// The game patches (spec M4b-D6, symbols/game_patches.csv), as overrides: each row's bytes are checked in the mapped
// XBE first, then its replacement's adapter takes the translation's place.
bool override_game_patches(const symbols::SymbolDb& syms, const std::vector<lockstep::GameReplacement>& replacements,
                           std::string& err) {
    for (const lockstep::GameReplacement& r : replacements) {
        const symbols::GamePatchSym* row = nullptr;
        for (const symbols::GamePatchSym& p : syms.game_patches())
            if (p.name == r.name) row = &p;
        if (!row) {
            err = std::string("game_patches.csv has no row ") + r.name;
            return false;
        }
        if (std::memcmp(xmem::host<uint8_t>(row->address), row->bytes.data(), row->bytes.size()) != 0) {
            err = "game patch " + row->name + " at " + symbols::hex8(row->address) + ": the XBE's bytes differ";
            return false;
        }
        if (!native::pops_like_original(row->address, r.shape, err)) {
            err = "game patch " + row->name + " at " + symbols::hex8(row->address) + " " + err;
            return false;
        }
        if (!native::override_with_adapter(row->address, r.native)) {
            err = "game patch " + row->name + ": no translated function at " + symbols::hex8(row->address);
            return false;
        }
    }
    return true;
}

// The decompiled game functions (spec M14-D11): those --replacements chooses (every one by default, none with `none`)
// override their translations, each after its original's first bytes are checked in the mapped XBE, as the hybrid
// host checks them before it patches. `count` receives how many are on.
bool override_game_functions(const std::string& replacements, size_t& count, std::string& err) {
    const std::vector<native::GameOverride>& rows = native::game_overrides();
    std::vector<patch::RowRef> refs;
    for (const native::GameOverride& r : rows) refs.push_back(patch::RowRef{r.name, r.address, false});
    std::vector<size_t> chosen;
    if (replacements.empty()) {
        chosen = patch::default_rows(refs);
    } else if (replacements != "none") {
        std::string text;
        if (!read_text_file(replacements, text, err)) {
            err = "replacements: " + err;
            return false;
        }
        const std::optional<std::vector<size_t>> picked = patch::choose_rows(text, refs, err);
        if (!picked) {
            err += " (" + replacements + ")";
            return false;
        }
        chosen = *picked;
    }
    for (size_t i : chosen) {
        const native::GameOverride& r = rows[i];
        const std::string row = std::string("game replacement ") + r.name + " at " + symbols::hex8(r.address);
        const std::vector<uint8_t> expected = patch::parse_hex(r.bytes);
        const uint8_t* found = xmem::host<const uint8_t>(r.address);
        if (expected.size() < 5 || std::memcmp(found, expected.data(), expected.size()) != 0) {
            err = row + ": expected " + r.bytes + ", found " + patch::hex_bytes(found, expected.size());
            return false;
        }
        if (!native::pops_like_original(r.address, r.shape, err)) {
            err = row + " " + err;
            return false;
        }
        if (!r.bridge) {
            err = row + ": no compile-time bridge";   // make_game_override (game_overrides.h) always gives one
            return false;
        }
        if (!native::override_with_game_row(r.address, r.entry, r.shape, r.bridge)) {
            err = row + ": no translated function there";
            return false;
        }
        ++count;
    }
    return true;
}

}  // namespace

int boot(const Options& o) {
    xplat_request_precise_timers();
    // The thread census (spec M18-D1) names the threads xplat creates; on a desktop the render loop runs on the process
    // main thread, which it did not. On the Vita this is the render thread `main` created (spec M18-D5), named again.
    xplat_thread_register_current("main (render)");
    std::string err;
    if (!log::init(o.log_file, err)) {
        std::fprintf(stderr, "jsrf-native: %s\n", err.c_str());
        return 1;
    }
#if defined(__vita__)
    vita::install_allocation_failure_handler();
#endif
    auto fail = [](const std::string& msg) {
        log::write(log::Level::Error, "%s", msg.c_str());
        log::flush();
        return 1;
    };
    log::write(log::Level::Info, "checking native thread-local storage");
    game::x87::reset_portable_counts();
    game::x87::set_portable_counting(true);
    if (!native::check_thread_local_storage()) return fail("native thread-local storage check failed");
    log::write(log::Level::Info, "native thread-local storage: two-thread CPU isolation passed");
    if (!o.hybrid_only_options.empty()) {
        std::string names;
        for (const std::string& name : o.hybrid_only_options) names += " " + name;
        log::write(log::Level::Error, "jsrf-native runs the translation and patches no x86 code; not available here:%s",
                   names.c_str());
        log::flush();
        return 2;
    }
    // M17-D18: replaying recorded frames loads no game, so it comes before the XBE, the translation and the kernel.
    if (!o.replay_dir.empty()) return native_host::run_frame_replay(o);
    std::error_code data_error;
    if (!std::filesystem::is_directory(o.data, data_error))
        return fail("--data folder " + o.data.string() + " does not exist or is not a folder");

    // The guest block (spec M14-D1): guest addresses 0 to 0x0A100000, anywhere in this process.
    static native::GuestMemory memory;   // lives until the process ends, like the guest threads that use it
#if defined(__vita__)
    vita::log_free_memory("before guest block");
#endif
    if (!memory.reserve(err)) return fail("guest memory: " + err);
#if defined(__vita__)
    vita::log_free_memory("after guest block");
#endif
    log::write(log::Level::Info, "guest block: %u MB, arena at guest %s", unsigned(native::kGuestBlockEnd >> 20),
               symbols::hex8(native::kArenaBase).c_str());

    // The XBE, its certificate and symbols.
    static std::vector<uint8_t> xbe_file;   // the kernel's TLS template points into it
    if (!read_file(o.xbe, xbe_file, err)) return fail(err);
    static xbe::Image img;
    if (!xbe::parse(xbe_file, img, err)) return fail("XBE: " + err);
    const std::string cert = describe_cert(img.cert);
    log::write(log::Level::Info, "XBE %s: %s, entry %s, kernel thunks %s", o.xbe.string().c_str(), cert.c_str(),
               symbols::hex8(img.entry_point).c_str(), symbols::hex8(img.kernel_thunk_address).c_str());
    if (img.cert.title_id != kExpectedTitleId || img.cert.version != kExpectedVersion)
        return fail("unsupported XBE (" + cert + "); this host targets JSRF NTSC-U, title 0x5345000A version 1");
    static symbols::SymbolDb syms;
    if (!syms.load(o.symbols, err)) return fail("symbols: " + err);
    if (!map_xbe(img, memory, err)) return fail(err);

    // The translation (spec M13-D1): built from the user's XBE, and only the one it was made from may run.
    const std::string xbe_sha1 = lockstep::sha1_hex(xbe_file);
#if defined(JSRF_HAVE_RECOMP)
    game::recomp::generated::register_translation();
#endif
    size_t translated = 0;
    game::recomp::dispatch_entries(&translated);
    if (translated == 0) return fail("this jsrf-native has no translation of the game (build it with -Xbe, spec M13-D1)");
    if (xbe_sha1 != game::recomp::translation_xbe_sha1())
        return fail(std::string("this jsrf-native's translation was made from another XBE (SHA-1 ") +
                    game::recomp::translation_xbe_sha1() + ", loaded " + xbe_sha1 + ")");

    // The kernel, on the guest block's arena, with a stack block for every guest thread (spec M14-D8).
    xkrnl::Config kernel_config;
    kernel_config.deterministic = o.deterministic;
    kernel_config.paced = !o.unpaced;
    kernel_config.data_dir = utf8(o.data);
    kernel_config.userdata_dir = utf8(o.userdata);
    kernel_config.arena = memory.arena();
    kernel_config.guest_stack_blocks = true;
    // A guest thread's one host stack holds the translation's C++ frames and all host code (spec M14-D8).
#if defined(__vita__)
    kernel_config.host_thread_stack_bytes = vita::kGuestHostStackBytes;
    log::write(log::Level::Info, "Vita budget: %u bytes heap, %u main stack, %u guest host stack",
               unsigned(vita::kHeapBytes), unsigned(vita::kMainStackBytes), unsigned(vita::kGuestHostStackBytes));
#else
    kernel_config.host_thread_stack_bytes = 1u << 20;
#endif
    if (img.tls) {
        kernel_config.tls.raw = img.bytes_at(img.tls->raw_start, img.tls->raw_end - img.tls->raw_start);
        kernel_config.tls.zero_fill = img.tls->zero_fill;
    }
    static xkrnl::Kernel kernel(std::move(kernel_config), xkrnl::HostHooks{nullptr, &kernel_log, &on_lockstep_failed});
    g_kernel.store(&kernel);
    kernel.make_current();

    // How translated code meets the host (spec M14-D6, D7, D11).
    native::Options native_options;
    native_options.timestamp = &game_ticks;
    native::install(native_options);
    native::set_stop_handler(&on_native_stop);
    native::set_trap_handler(&on_xdk_trap);
    const native::DataExportStorage data_storage = [](const xkrnl::KernelExport& e) {
        return xmem::guest(kernel.data_export(e.ordinal));
    };
    native::KernelImportCounts kernel_counts;
    if (!native::install_kernel_imports(img.kernel_thunk_address, xkrnl::implementations(), data_storage, kernel_counts,
                                        err))
        return fail(err + " (" + cert + ")");

    // The XPP replacements report errors through the game's own SetLastError (host/boot.cpp says why it must be the
    // one stdcall row), which runs as its translation here.
    const symbols::XdkSym* set_last_error = nullptr;
    for (const symbols::XdkSym& x : syms.xdk())
        if (x.name == "SetLastError") set_last_error = &x;
    if (!set_last_error) return fail("symbols: xdk.csv has no SetLastError row for the XPP stubs");
    {
        // As the hybrid host checks (host/boot.cpp): the stubs need the game's own function, so a policy that replaced
        // or trapped it would break every XPP error.
        const symbols::FunctionSym* f = syms.function_containing(set_last_error->address);
        if (!patch::runs_original(patch::decide_xdk(*set_last_error, f ? f->section : std::string(), false)))
            return fail("policy: SetLastError (0x00146429) is not run as the game's code, but the XPP stubs call it");
    }
    xapi::set_services(xapi::Services{set_last_error->address});

    // Lockstep (spec M4b-D8, D9, D11), as on the hybrid host.
    lockstep::LockstepHeader lockstep_header;
    if (o.deterministic || !o.record.empty()) {
        lockstep_header.xbe_sha1 = xbe_sha1;
        lockstep_header.arena_base = native::kArenaBase;
        lockstep_header.deterministic = o.deterministic;
        lockstep_header.host = lockstep::HostKind::Native;   // comparable with the hybrid host's logs (spec M14-D10)
        std::string build_error;
        lockstep_header.host_sha1 = lockstep::host_build_sha1(build_error);
        if (lockstep_header.host_sha1.empty()) return fail("lockstep: cannot identify this build: " + build_error);
        std::string cache_error;
        lockstep_header.zcache_warm = lockstep::zcache_warm(o.userdata, &cache_error);
        if (o.deterministic && !lockstep_header.zcache_warm)
            log::write(log::Level::Warn, "lockstep: cold Z: cache, this run is not comparable");
    }
    lockstep::LockstepOptions lockstep_options;
    lockstep_options.hash_log = o.hash_log;
    lockstep_options.hash_compare = o.hash_compare;
    lockstep_options.pokes = o.pokes;
    lockstep_options.dump_frame = o.dump_frame;
    lockstep_options.dump_dir = o.dump_dir;
    if (lockstep_options.any()) {
        lockstep::LockstepEnv env;
        env.bytes = [](uint32_t address, uint32_t) { return xmem::host<const uint8_t>(address); };
        env.writable_dword = [](uint32_t address) { return xmem::host<uint32_t>(address); };
        env.heap_runs = [] { return kernel.committed_virtual_memory(); };
        env.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
        env.stop = [](unsigned code, const std::string& line) { end_process(code, line.c_str()); };
        g_frame_lockstep = lockstep::FrameLockstep::create(lockstep_options, lockstep_header, env, err).release();
        if (!g_frame_lockstep) return fail(err);
    }

    // Direct3D: the shadow globals and the default-state tables are the mapped XBE's (spec M3a-D5, M3b-D7).
    // M15 memory note: rotating fresh arenas fragments the fixed newlib heap. The Vita warms three recordings, then
    // waits for the renderer's cleared storage; a desktop never waits unless --recording-budget asks for the Vita's
    // queue.
#if defined(__vita__)
    constexpr uint32_t kDefaultRecordingBudget = 3;
    constexpr uint32_t kDefaultRecordingArenaMib = vita::kRecordingArenaMib;
#else
    constexpr uint32_t kDefaultRecordingBudget = 0;
    constexpr uint32_t kDefaultRecordingArenaMib = 0;
#endif
    // Fixed recordings (rhi::FrameReservation): see vita/budget.h for the sizes and the reason.
    const uint32_t recording_arena_mib = o.recording_arena_mib.value_or(kDefaultRecordingArenaMib);
    const uint32_t recording_budget = o.recording_budget.value_or(kDefaultRecordingBudget);
    rhi::FrameReservation recording_reservation;
    if (recording_arena_mib != 0) recording_reservation = {size_t(recording_arena_mib) << 20, vita::kRecordingDraws};
    // Spec M17-D5a: on the Vita each recording's arena is a memblock of its own, allocated now, before the queue and any
    // guest thread, and lent to one recording for the run (never freed). The gxm renderer maps them and draws the runs
    // in place; GLES2's are cached. Desktop hosts and the observers keep heap arenas (host_common/frame_arena_plan.h).
    host::FrameArenaRequest arena_request;
#if defined(__vita__)
    arena_request.vita = true;
#endif
    arena_request.renderer = o.renderer == Renderer::Gxm     ? host::FrameArenaRenderer::Gxm
                             : o.renderer == Renderer::Gles2 ? host::FrameArenaRenderer::Gles2
                                                             : host::FrameArenaRenderer::Other;
    arena_request.recording_budget = recording_budget;
    arena_request.arena_mib = recording_arena_mib;
    arena_request.observer = !o.rhi_census.empty() || !o.gxm_identity_dir.empty();
    const host::FrameArenaPlan arena_plan = host::plan_frame_arenas(arena_request);
    std::vector<rhi::ArenaBlock> frame_arenas;
#if defined(__vita__)
    if (arena_plan.blocks != 0 && !vita::allocate_frame_arenas(arena_plan, frame_arenas, err)) return fail(err);
#endif
    recording_reservation.blocks = frame_arenas;
    static rhi::FrameQueue frames(2, recording_budget, recording_reservation);
    // A probed frame is never dropped, so it is the frame asked for (spec M5-D8); nor is a frame being recorded
    // (M17-D18); with --keep-every-frame no frame is (M17-D16).
    const std::optional<RecordRange> record_range = record_range_of(o);
    keep_frames_for_run(frames, o, recording_budget != 0);
    if (!o.rhi_census.empty() || !o.gxm_identity_dir.empty()) frames.preserve_all();
    xd3d8::set_services(xd3d8::Services{&frames, xmem::host<uint8_t>(xd3d8::kD3DGlobalsBase),
                                        xmem::host<const uint8_t>(xd3d8::kD3DTablesBase),
                                        g_frame_lockstep ? &on_frame_presented : nullptr});
    if (!set_up_measurements(o, err)) return fail(err);   // spec M18-D1, D10: --d3d-discard, --frame-digest-log
    // Spec M18-D5: the kernel's threads by role, before start_services creates the timer/DPC and tick threads and the
    // entry thread starts the guest (no policy, and so no change, with --thread-layout default).
    install_thread_layout(o.thread_layout, o.game_cpu, kGameThreadStartRoutine, o.draw_thread == DrawThread::Overlap,
                          o.cpu3_in_use);
    // Spec M18-D5, the CPU3 amendment: say whether the fourth core is used, and why not when it is not.
    if (o.thread_layout == ThreadLayout::M18)
        log::write(log::Level::Info, "thread layout: CPU3 %s",
                   o.cpu3_in_use       ? "in use: the timer/DPC thread and the D3D recorder (--cpu3)"
                   : o.cpu3 == Cpu3::Off ? "not used (--cpu3 off)"
                                         : "not used: the kernel refuses it to this application (no CapUnlocker)");

    // The XDK policy and the game patches, as overrides of the translation.
    bool draw_tick_hook = false;   // installed by logic catch-up: the pacing line then adds game ticks/s
    bool overlap_decides = false;  // --overlap-skip-draw: the overlap's tail runs the catch-up policy (draw_tick.h)
    XdkCounts xdk_counts;
    std::vector<native::GuestServiceRow> xdk_direct;
    if (!override_xdk(syms, xdk_counts, xdk_direct, o.d3d_front != D3dFront::Inline, err))
        return fail(err + " (" + cert + ")");
    {
        std::optional<lockstep::CriGlueServices> glue = lockstep::jsrf_cri_glue_services(syms, err);
        if (!glue) return fail("lockstep: " + err);
#if defined(__vita__)
        // M16-D5: only 0x0013B180 reads its idle statistic at 0x0025EFA8.
        // Keep it at its suspended start gate, as M4b-D6 already does in
        // deterministic mode. Normal lock priorities and audio server stay active.
        glue->resume_idle_counter = false;
        if (!o.deterministic) log::write(log::Level::Info, "CRI unused idle counter remains dormant");
#endif
        lockstep::set_cri_glue_services(*glue);
        // Deterministic mode replaces the glue that would spin with the run token held; normal mode keeps CRI's lock
        // hooks per thread (host_common/lockstep/cri_glue.h).
        std::vector<lockstep::GameReplacement> game_patches =
            o.deterministic ? lockstep::deterministic_game_replacements() : lockstep::normal_game_replacements();
        // Spec M16-D12: logic catch-up (--catch-up above 1; the Vita's default) installs the draw-tick hook in normal
        // mode. The developer options that also install it are hybrid-only, so nothing else does here.
        const pacing::DrawTickConfig draw_tick = pacing::draw_tick_config(o);
        pacing::install_draw_tick(draw_tick, game_patches);
        draw_tick_hook = draw_tick.active();
        overlap_decides = draw_tick.overlap_decides;
        if (!override_game_patches(syms, game_patches, err))
            return fail("lockstep: " + err + " (" + cert + ")");
    }
    // Spec M19-D6's page census (a diagnostic). A serial census wants every translation to run, so its hooks go in before
    // the native hot paths and the overrides check for a write observer; an overlap census needs the hot paths (it joins
    // on their walks), so its hooks go in after them, below.
    if (!o.overlap_page_census.empty()) {
        if (!native::enable_page_census(o.overlap_page_census.string(), o.overlap_census_first, o.overlap_census_last,
                                        err))
            return fail(err);
        if (o.draw_thread == DrawThread::Serial) native::page_census_activate_hooks();
    }
    // The decompiled game functions, which reach the kernel through game::kernel's services (spec M11-D2).
    native::install_game_kernel_services(&on_game_fatal);
    size_t game_rows = 0;
    if (!override_game_functions(o.replacements, game_rows, err)) return fail(err + " (" + cert + ")");
    // Their virtual calls, callbacks, XDK calls and calls of code not yet decompiled: directly to a selected row or
    // XDK replacement, otherwise the translation (spec M20-D2, D3).
    native::install_guest_service_for_game_rows(xdk_direct);
    install_vertex_constant_sink(xdk_direct, o.d3d_front != D3dFront::Inline);
    bool model_walker_on = false;
    if (!native::install_model_walker(model_walker_on, err)) return fail(err + " (" + cert + ")");
    if (model_walker_on) {
        // Read-only XBE/Ghidra 0x0005E9B0: SUB ESP,24; PUSH EBP; MOV EBP,[ESP+30].
        // This raw Cpu entry owns its original cdecl residue, unlike a game row.
        constexpr uint8_t expected[] = {0x83, 0xEC, 0x24, 0x55, 0x8B, 0x6C, 0x24, 0x30};
        if (std::memcmp(xmem::host<const uint8_t>(0x5E9B0), expected, sizeof expected) != 0)
            return fail("native model walker: original entry bytes differ (" + cert + ")");
        log::write(log::Level::Info, "native model walker: 0x0005E9B0 with eight selected typed helpers");
    }
    bool collision_gather_on = false;
    if (!native::install_collision_gather(collision_gather_on, err)) return fail(err + " (" + cert + ")");
    if (collision_gather_on) {
        // Read-only XBE/Ghidra 0x000163D0: PUSH EBP; MOV EBP,ESP; AND ESP,-8; SUB ESP,50h. The native body rebuilds
        // this aligned frame and ends with the original's bare RET (0x000169C2).
        constexpr uint8_t expected[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x50};
        if (std::memcmp(xmem::host<const uint8_t>(0x163D0), expected, sizeof expected) != 0)
            return fail("native collision gather: original entry bytes differ (" + cert + ")");
        log::write(log::Level::Info, "native collision gather: 0x000163D0 with six retained helpers");
    }
    bool material_record_on = false;
    if (!native::install_material_record(material_record_on, err)) return fail(err + " (" + cert + ")");
    if (material_record_on) {
        // Read-only XBE/Ghidra 0x0005C840: SUB ESP,20; PUSH EDI; MOV EDI,[ESP+2C].
        // This entry retains the original cdecl stack residue and tail pop.
        constexpr uint8_t expected[] = {0x83, 0xEC, 0x20, 0x57, 0x8B, 0x7C, 0x24, 0x2C};
        if (std::memcmp(xmem::host<const uint8_t>(0x5C840), expected, sizeof expected) != 0)
            return fail("native material record: original entry bytes differ (" + cert + ")");
        log::write(log::Level::Info, "native material record: 0x0005C840 with four selected typed helpers");
    }
    bool attachment_on = false;
    if (!native::install_attachment(attachment_on, err)) return fail(err + " (" + cert + ")");
    if (attachment_on) {
        // Read-only XBE/Ghidra 0x00015520: PUSH EBP; MOV EBP,ESP; AND ESP,-32; SUB ESP,94h. The native body rebuilds
        // this 32-byte aligned frame and ends with the original's bare RET (0x00015B9A).
        constexpr uint8_t expected[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xE0, 0x81, 0xEC, 0x94, 0x00, 0x00, 0x00};
        if (std::memcmp(xmem::host<const uint8_t>(0x15520), expected, sizeof expected) != 0)
            return fail("native attachment: original entry bytes differ (" + cert + ")");
        log::write(log::Level::Info, "native attachment: 0x00015520 with nineteen selected typed helpers");
    }
    native::TaskWalks task_walks;
    if (!native::install_task_walks(task_walks, err)) return fail(err + " (" + cert + ")");
    {
        // Read-only XBE/Ghidra, plan M18 T6.5. Each native body pushes what its original pushes and ends with its RET.
        struct Entry {
            bool on;
            uint32_t address;
            uint8_t bytes[11];
            size_t size;
            const char* name;
            const char* helpers;
        };
        const Entry entries[] = {
            // 0x000110A0: PUSH EBX; MOV EBX,[ESP+8]; TEST EBX,0x1110 (RET 0x1C at 0x0001119E and 0x00011211).
            {task_walks.draw, 0x110A0, {0x53, 0x8B, 0x5C, 0x24, 0x08, 0xF7, 0xC3, 0x10, 0x11, 0x00, 0x00}, 11,
             "native task draw walk", "seven selected typed helpers"},
            // 0x00011070: PUSH ESI; MOV ESI,ECX; TEST ESI,ESI; JE 0x0001109D (RET at 0x0001109E).
            {task_walks.update, 0x11070, {0x56, 0x8B, 0xF1, 0x85, 0xF6, 0x74, 0x26}, 7, "native task update walk",
             "one selected typed helper"},
            // 0x00011D00: PUSH ECX; PUSH EBP; MOV EBP,ECX; TEST EBP,EBP; PUSH EDI; MOV EDI,EBP (RET at 0x00011D9C).
            {task_walks.late_update, 0x11D00, {0x51, 0x55, 0x8B, 0xE9, 0x85, 0xED, 0x57, 0x8B, 0xFD}, 9,
             "native task late update walk", "one selected typed helper and 0x00011B90 through its slot"},
        };
        for (const Entry& e : entries) {
            if (!e.on) continue;
            if (std::memcmp(xmem::host<const uint8_t>(e.address), e.bytes, e.size) != 0)
                return fail(std::string(e.name) + ": original entry bytes differ (" + cert + ")");
            log::write(log::Level::Info, "%s: 0x%08X with %s", e.name, static_cast<unsigned>(e.address), e.helpers);
        }
        if (task_walks.late_update_others > 0) {
            // The four other late walks (spec M19-D4, task_walk::kLateWalks): 0x00011D00's entry bytes, CALL
            // [EAX+method] (FF 50 xx) at +0x67 and RET (C3) at +0x9C, read-only from the XBE.
            for (size_t i = 1; i < 5; ++i) {
                const uint32_t a = native::task_walk::kLateWalks[i];
                const uint8_t call[] = {0xFF, 0x50, static_cast<uint8_t>(native::task_walk::kLateMethods[i])};
                if (std::memcmp(xmem::host<const uint8_t>(a), entries[2].bytes, entries[2].size) != 0 ||
                    std::memcmp(xmem::host<const uint8_t>(a + 0x67), call, sizeof call) != 0 ||
                    *xmem::host<const uint8_t>(a + 0x9C) != 0xC3)
                    return fail("native task late walks: original bytes differ (" + cert + ")");
            }
            log::write(log::Level::Info,
                       "native task late walks: %d of 0x00011DA0, 0x00011E40, 0x00011EE0, 0x00011F80",
                       task_walks.late_update_others);
        }
    }
    if (o.split_updates) {
        // Spec M25-D3: the update walk's runs of split classes over the game thread and a worker. The worker's state is
        // the decompiled rows' (game/src/split/split.h): the matrix stack, the math library's result dwords, the
        // collision world's appends; a translated one would reach the game thread's. Its guest block lies in the image
        // area after the XBE, which no allocation hands out, so the guest layout is the one a run without it has.
        if (!task_walks.update) return fail("--split-updates on needs the native update walk (" + cert + ")");
        // The rows that hold the worker's private state, and the rows that stop the run when the worker reaches them
        // (split::refuse_on_worker: the random-number generator and the task manager's mutators); a translated one
        // would run on the worker unchecked, beside the game thread (the whole-branch review, 2026-11-05).
        for (const native::GameOverride& row : native::game_overrides()) {
            const bool needed = std::strncmp(row.name, "matrix::", 8) == 0 || std::strncmp(row.name, "math::", 6) == 0 ||
                                std::strncmp(row.name, "collision::add_", 15) == 0 ||
                                std::strncmp(row.name, "rng_", 4) == 0 || std::strncmp(row.name, "task::", 6) == 0;
            if (needed && !native::game_row_matches(row.address, row.entry, row.shape))
                return fail(std::string("--split-updates on needs the decompiled row ") + row.name +
                            ": the split worker's private state and its stops are the decompiled rows' (" + cert + ")");
        }
        const uint32_t block = native::split_block_address(img.base + img.size_of_image, native::kImageEnd);
        if (block == 0 || !memory.commit_image(block, native::kSplitBlockBytes))
            return fail("--split-updates on: no room for the worker's guest block after the XBE image");
        native::SplitConfig split;
        split.block = block;
        split.deterministic = o.deterministic;
        split.host_stack_bytes = kernel_config.host_thread_stack_bytes;
        split.placement = placement_of(ThreadRole::Split, o.thread_layout, o.game_cpu, 0, false, o.cpu3_in_use);
        if (!native::start_split_updates(split, &native::update_one_task, err)) return fail(err);
        native::set_split_updates(true);
        log::write(log::Level::Info, "split updates: on, %u class(es), runs of %u to %u tasks; %s; the worker's block at 0x%08X",
                   unsigned(std::size(native::kSplitClasses)), unsigned(native::kSplitMinimumRun),
                   unsigned(native::kSplitMaximumRun),
                   o.deterministic ? "both halves on the game thread (deterministic mode)" : "the second half on a worker",
                   unsigned(block));
    }
    if (o.d3d_front != D3dFront::Inline) {
        // Spec M26: the log lies in the image area after the XBE, past the split worker's block (used or not), which no
        // allocation hands out, so the guest layout is the one a run without it has.
        const uint32_t split_at = native::split_block_address(img.base + img.size_of_image, native::kImageEnd);
        const uint32_t log_at = split_at == 0 ? 0 : (split_at + native::kSplitBlockBytes + 0xFFFFu) & ~0xFFFFu;
        if (log_at == 0 || uint64_t(log_at) + kFrontLogBytes > native::kImageEnd ||
            !memory.commit_image(log_at, kFrontLogBytes))
            return fail("--d3d-front: no room for the log's " + std::to_string(kFrontLogBytes >> 10) +
                        " KiB after the XBE image (the image area ends at " + symbols::hex8(native::kImageEnd) + ")");
        xd3d8::FrontLogConfig front;
        front.mode = o.d3d_front == D3dFront::Thread ? xd3d8::FrontMode::Thread : xd3d8::FrontMode::Deferred;
        front.block = log_at;
        front.bytes = kFrontLogBytes;
        // The split worker's CPU (CPU2 with --thread-layout m18): the front runs in the draw phase, the worker in the
        // update phase. Four levels below it on the Vita, so that a worker posted while the front still spins after a
        // Swap's drain preempts it: the Vita does not time-slice equal priorities on one CPU.
        front.placement = placement_of(ThreadRole::Split, o.thread_layout, o.game_cpu, 0, false, o.cpu3_in_use);
        if (front.placement.vita_priority != 0) front.placement.vita_priority += 4;
        // With --draw-thread overlap the draw thread has CPU2 to itself (spec M19, the overlap layout), and the recorder
        // CPU3: the front goes to the game thread's CPU, where the update leaves room (s102), four levels above the game
        // thread. The update is off the critical path under overlap, the draw thread is not, and below the game thread
        // the front kept the draw thread's fast Locks waiting 2.85 ms a frame (s104; 0.32 above it, s105). On the
        // recorder's CPU (s102's first arm) the front and the recorder, consecutive stages of every frame, ran one after
        // the other and the title fell to 20.3 fps.
        if (o.draw_thread == DrawThread::Overlap) {
            const xplat_placement game = placement_of(ThreadRole::Game, o.thread_layout, o.game_cpu, 0, true,
                                                      o.cpu3_in_use);
            front.placement.vita_cpu_mask = game.vita_cpu_mask;
            if (game.vita_priority != 0) front.placement.vita_priority = game.vita_priority - 4;
        }
        front.may_spin = o.thread_layout == ThreadLayout::M18;
        xd3d8::set_front_log(front);
        // The translation's stores into the D3D shadow region become store records (spec M26-D6).
        game::recomp::g_shadow_store_hook = &xd3d8::front_shadow_store;
        size_t drains = 0;
        if (!install_xgraphc_drains(syms, drains, err)) return fail(err + " (" + cert + ")");
        log::write(log::Level::Info, "d3d front: %s; the log's %u KiB at 0x%08X; %zu XGRAPHC functions drain it first",
                   o.d3d_front == D3dFront::Thread ? "thread" : "deferred", unsigned(kFrontLogBytes >> 10),
                   unsigned(log_at), drains);
    }
    bool billboard_group_on = false;
    if (!native::install_billboard_group(billboard_group_on, err)) return fail(err + " (" + cert + ")");
    if (billboard_group_on) {
        // Read-only XBE/Ghidra (spec M18-D8, plan Task T6.2): 0x000C3A60 PUSH EBP; MOV EBP,ESP; CMP DWORD PTR
        // [EBP+8],7; PUSH EDI; MOV EDI,ECX. 0x000C2FE0 PUSH ESI; MOV ESI,ECX; LEA ECX,[ESI+4]. 0x000C29C0 SUB ESP,10h;
        // MOV EAX,[ESP+14h]; PUSH ESI; MOV ESI,ECX. The native bodies rebuild these frames and end with the originals'
        // RET 4, RET and RET 4.
        constexpr uint8_t group[] = {0x55, 0x8B, 0xEC, 0x83, 0x7D, 0x08, 0x07, 0x57, 0x8B, 0xF9};
        constexpr uint8_t child[] = {0x56, 0x8B, 0xF1, 0x8D, 0x4E, 0x04};
        constexpr uint8_t level[] = {0x83, 0xEC, 0x10, 0x8B, 0x44, 0x24, 0x14, 0x56, 0x8B, 0xF1};
        if (std::memcmp(xmem::host<const uint8_t>(0xC3A60), group, sizeof group) != 0 ||
            std::memcmp(xmem::host<const uint8_t>(0xC2FE0), child, sizeof child) != 0 ||
            std::memcmp(xmem::host<const uint8_t>(0xC29C0), level, sizeof level) != 0)
            return fail("native billboard group: original entry bytes differ (" + cert + ")");
        log::write(log::Level::Info,
                   "native billboard group: 0x000C3A60, 0x000C2FE0, 0x000C29C0 with six selected typed helpers");
    }
    if (o.draw_thread == DrawThread::Overlap) {
        // Spec M19-D2's amendment: the turn's tail on a draw thread of its own. Last, as serial: the tail runs the
        // translations with every other override in place. Its joins need the five native late walks and every matrix
        // row.
        if (!task_walks.late_update || task_walks.late_update_others != 4)
            return fail("--draw-thread overlap needs the five native late walks, whose deletions join the draw (" +
                        cert + ")");
        if (!matrix_rows_selected())
            return fail("--draw-thread overlap needs every matrix row: the draw thread's matrix stack is theirs (" +
                        cert + ")");
        const native::OverlapHooks hooks{&overlap_draw_started, &overlap_front_to_draw, &overlap_front_to_game,
                                         overlap_decides ? &pacing::draw_tick_overlap_decision
                                                                         : nullptr,
                                         // Spec M19-D8, adaptive ticks: two vblank periods (30 fps) are the frame the ticks share.
                                         !overlap_decides ? 0 : o.overlap_tick_budget_ms < 0 ? 2 * pacing::CatchUpPolicy::kTickPeriodNs : uint64_t(o.overlap_tick_budget_ms) * 1000000ull,
                                         [](const char* message) { log::write(log::Level::Error, "%s", message); }};
        if (!model_walker_on)
            return fail("--draw-thread overlap needs the native model walker: it reads the poses' copies (" + cert + ")");
        if (o.overlap_copies && !native::install_pose_snapshot(err)) return fail(err + " (" + cert + ")");   // spec M19-D8 step 3: the poses' copies
        if (!native::install_draw_overlap(native::OverlapAddresses{}, hooks, err)) return fail(err + " (" + cert + ")");
        if (!native::install_scratch_hook(native::kScratchUsers, std::size(native::kScratchUsers),
                                          &overlap_join_for_scratch, err))
            return fail(err + " (" + cert + ")");
        // SetRenderState_FogColor (0x0018EB80, stdcall, one dword): the update's fog setter 0x001504A0 calls it every
        // frame (the D3D joins of the first PC runs), so it is kept and made at the join instead.
        const native::DeferredCall deferred[] = {{0x0018EB80, 1}};
        if (!native::install_deferred_calls(deferred, std::size(deferred), err)) return fail(err + " (" + cert + ")");
        native::set_task_delete_hook(&overlap_join_for_delete);
        native::set_draw_gate_hook(&native::draw_part2_gate);   // spec M19-D8 checkpoint 1b
        // Spec M19-D10, D13, D14: the classes whose update methods read what their draw writes wait for it, on every call of the method.
        const size_t gated = native::install_reverse_gates(native::kReverseClasses, native::kReverseClassCount);
        log::write(log::Level::Info, "draw thread: reverse gates on %u methods of %u classes", unsigned(gated), unsigned(native::kReverseClassCount));
        native::set_draw_pass_start_hook(&native::draw_pass_start);
        if (o.overlap_copies && !native::install_object_snapshot(err)) return fail(err + " (" + cert + ")");
        size_t classes_with_draw = 0;
        for (const native::SnapshotClass& cls : native::kSnapshotClasses) classes_with_draw += cls.draw != 0;
        if (o.overlap_copies && native::object_snapshot_draw_wrappers() != classes_with_draw)
            return fail("--draw-thread overlap: a copied class's draw method has no slot to wrap (" + cert + ")");   // spec M19-D8: the animated objects' copies
        // Spec M19-D17: the map objects' visibility calls made at each viewport pass's start, over the copies' draw wrappers (the classes'
        // update methods then run beside the pass's rendering, which reads the copies).
        if (o.overlap_copies) {
            // JSRF_EARLY_VISIBILITY_AUDIT=1 (a developer check on the PC): the pre-walk without opening the gates early, so that the E draw's
            // own stores check the native record computation.
            bool audit = false;
#if defined(_WIN32)
            {
                char* value = nullptr;
                size_t length = 0;
                audit = _dupenv_s(&value, &length, "JSRF_EARLY_VISIBILITY_AUDIT") == 0 && value && value[0] == '1';
                std::free(value);
            }
#else
            if (const char* value = std::getenv("JSRF_EARLY_VISIBILITY_AUDIT")) audit = value[0] == '1';
#endif
            if (!native::install_early_visibility(native::kReverseClasses, native::kReverseClassCount, err, native::EarlyVisibilityLayout{},
                                                  audit))
                return fail(err + " (" + cert + ")");
            log::write(log::Level::Info, "draw thread: early visibility on the H, G, E, W and 0x290 classes' draws (spec M19-D17)%s",
                       audit ? "; audit: the gates do not open early" : "");
        }
        xd3d8::set_foreign_entry_hook(&overlap_foreign_entry);
        g_overlap_on = true;
        native::page_census_activate_hooks();
        if (o.overlap_skip_draw)
            log::write(log::Level::Info, draw_tick_hook
                           ? "draw thread: overlap skips the draw of a tick catch-up leaves unpresented while the draw runs (spec M19-D5)"
                           : "draw thread: --overlap-skip-draw on has no effect without --catch-up above 1");
        log::write(log::Level::Info, "draw thread: overlap over 0x00013B24 (the turn's tail), with 0x00013F1C and "
                                     "0x00013F5C; the five late walks, the run lists, 19 scratch users and D3D entries join it");
    }
    if (o.draw_thread == DrawThread::Serial) {
        // Spec M19-D2 (and its amendment): the turn's tail on a worker that impersonates the game thread while it
        // waits. Last: the jobs run the translation with every other override already in place.
        const native::DrawJobHooks hooks{&draw_job_begin, &draw_job_end};
        if (!native::start_draw_worker(kernel_config.host_thread_stack_bytes, hooks, err)) return fail(err);
        if (!native::install_draw_thread(native::DrawThreadMode::Serial, g_draw_thread_on, err))
            return fail(err + " (" + cert + ")");
        // The census of the overlap's concurrency (spec M19-D8): in overlap the draw thread's accesses from the first emitter draw on
        // run beside nothing, so the serial census counts the worker's as nobody's from the same point.
        native::set_draw_gate_hook([] { native::page_census_mark_draw_thread(false); });
        log::write(log::Level::Info, "draw thread: serial over 0x00013B24 (the turn's tail)");
    }
    // The counts as unsigned long long, which every host reads the same way. (%zu works on the Vita too: VitaSDK's newlib
    // reads no C99 length modifier, and xplat rewrites them for it, libs/xplat/src/vita/printf_wrap.cpp.)
    log::write(log::Level::Info, "translation: %llu entries; XDK: %llu replaced, %llu trapped, %llu translated; kernel: "
               "%llu implemented, %llu trapped; game: %llu decompiled functions on",
               static_cast<unsigned long long>(translated), static_cast<unsigned long long>(xdk_counts.registered),
               static_cast<unsigned long long>(xdk_counts.trapped), static_cast<unsigned long long>(xdk_counts.native),
               static_cast<unsigned long long>(kernel_counts.implemented + kernel_counts.data),
               static_cast<unsigned long long>(kernel_counts.trapped), static_cast<unsigned long long>(game_rows));
    if (o.deterministic) log::write(log::Level::Info, "lockstep: deterministic mode, %s", o.unpaced ? "unpaced" : "paced");

    // The window and the renderer, on this (the main) thread, before any guest code runs.
    const bool null_renderer = o.renderer == Renderer::Null;
    const bool gles2 = o.renderer == Renderer::Gles2;
    uint32_t window_flags = o.hidden_window ? uint32_t(XPLAT_WINDOW_HIDDEN) : 0u;
    if (gles2) window_flags |= XPLAT_WINDOW_OPENGL_ES;
#if defined(__vita__)
    // Vita's window is only an event-pump record (xplat/src/vita/window.cpp), without a display or GPU context.
    // Start it even with the null renderer: pad/touch initialization and the real quit chord must run with scripts.
    const bool needs_event_pump = true;
#else
    const bool needs_event_pump = !null_renderer;
#endif
    xplat_window* window = needs_event_pump ? xplat_window_create_ex("JSRF", 640, 480, window_flags) : nullptr;
    if (!window && needs_event_pump) return fail(std::string("window: ") + xplat_last_error());
    rhi::GpuOptions gpu_options;
#if defined(__vita__)
    gpu_options.vita_free_ram_bytes = vita::kRendererFreeRamBytes;
    // GPU-only vertices: ordinary gameplay compiles a cold pair once on the
    // render owner. Deterministic guest-token runs require startup-warmed pairs.
    gpu_options.defer_vertex_compilation = o.gpu_vertices && o.deterministic;
    vita::log_free_memory("before renderer");
    // vitaGL's 8 MiB free-RAM floor is vitaGL's: a GXM process never initializes it, and its own "gxm memory:" lines
    // report the pools and the free bytes instead (M17-D3).
    if (gles2)
        log::write(log::Level::Info, "Vita renderer: leaving %u bytes free user RAM outside vitaGL pools",
                   unsigned(vita::kRendererFreeRamBytes));
#endif
    gpu_options.probe_frames = o.probe_frames;
    gpu_options.experimental_gpu_vertices = o.gpu_vertices;
    gpu_options.probe_dir = o.probe_dir;
    gpu_options.shader_identity_dir = o.shader_identity_dir;
    apply_gxm_options(o, gpu_options);
    // The gxm renderer maps the uncached arenas and draws from them in place (spec M17-D5a); the others copy.
    if (arena_plan.uncached) gpu_options.frame_arenas = frame_arenas;
    // Spec M18-D4.11: the gxm renderer maps the guest arena READ and draws resident runs where they lie.
    if (o.d3d_resident)
        gpu_options.resident_memory =
            rhi::ArenaBlock{static_cast<uint8_t*>(kernel_config.arena.base), kernel_config.arena.size, 0};
    // M18-D1's GPU-limit signal: the part of the gxm renderer's GPU waits during which a frame was queued.
    gpu_options.frame_queued_for_ns = [] { return frames.queued_for_ns(); };
    gpu_options.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    std::unique_ptr<rhi::Backend> backend;
    if (o.renderer == Renderer::Gxm) {
        // The bank is checked before libgxm initializes (M17-D11): a refused or absent bank is this error, never a
        // fallback to a renderer the user did not ask for.
        backend = rhi::create_gxm_renderer(window, gpu_options, err);
    } else if (null_renderer) {
        backend = !o.gxm_identity_dir.empty() ? create_gxm_identity_backend(o.gxm_identity_dir, err) :   // M17 Task 22
                  o.rhi_census.empty() ? std::unique_ptr<rhi::Backend>(rhi::create_null_backend())
                                       : rhi::create_census_backend(o.rhi_census, err, o.rhi_census_windows);
    } else if (gles2) {
        backend = rhi::create_gles2_backend(window, gpu_options, err);
    } else {
#if defined(_WIN32)
        backend = rhi::create_sdlgpu_backend(window, gpu_options, err);
#else
        err = "the SDL GPU renderer needs Windows; use --renderer gles2 or null";
#endif
    }
    if (!backend) return fail("rhi: " + err);
    if (record_range) {
        backend = create_recording_backend(std::move(backend), o.record_dir, *record_range,
                                           [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                                           err);
        if (!backend) return fail(err);
        log::write(log::Level::Info, "frame record: frames %llu-%llu go to %s",
                   static_cast<unsigned long long>(record_range->first), static_cast<unsigned long long>(record_range->last),
                   o.record_dir.string().c_str());
    }
#if defined(__vita__)
    // Spec M16-D10: the Vita's highest standard clocks, unless asked to keep the device's. After the renderer, because
    // the GPU clock reads 0 until vitaGL has powered the GPU. The log line records the clocks in effect either way.
    if (!o.stock_clocks) vita::raise_clocks();
    vita::log_free_memory("after renderer");
#endif
    // The GPU pools are held now (gxm: create_device's budget; gles2: vitaGL's): hold the headroom block next to them
    // before the guest block's threads start (M17-D3).
    hold_headroom(o.gxm_headroom_bytes);
    // The collector reads the NV2A programs, so recording is on from the first frame (M17-D10).
    xd3d8::set_gpu_vertex_recording(backend->supports_nv2a_vertices() || !o.rhi_census.empty() ||
                                    !o.gxm_identity_dir.empty());
    set_up_resident_vertices(o, kernel_config.arena);   // spec M18-D4.11
    if (!o.gxm_identity_dir.empty()) log::write(log::Level::Info,
        "gxm identities: raw snapshots, all frames retained; collecting program keys into %s",
        o.gxm_identity_dir.string().c_str());
    if (!o.rhi_census.empty()) log::write(log::Level::Info,
        "RHI census: raw snapshots, all frames retained; observer run excluded from performance baselines");
    if (o.gpu_vertices)
        log::write(log::Level::Info,"NV2A GPU vertices: experimental driver/domain qualification run");
    log::write(log::Level::Info, "rhi: %s renderer", backend->name());

    RunInput input;
    if (!set_up_input(o, lockstep_header, input, err)) return fail(err);
    std::vector<std::unique_ptr<xdsound::AudioOutput>> audio_outputs;
    if (!set_up_audio(o, audio_outputs, err)) return fail(err);

    // The entry point's translation on the main guest thread (spec M14-D8).
    kernel.start_services();
    const uint64_t boot_start_ns = xplat_monotonic_ns();
    if (!kernel.start_entry_thread(img.entry_point, img.stack_size, err)) return fail("entry thread: " + err);
    if (o.deterministic) lockstep::start_watchdog(kernel, syms, &end_process);

#if defined(__vita__)
    // M15 criterion 5: 600 presents take several minutes on the current device path.
    FrameStats stats([] { return game_ticks(); }, 30);
#else
    FrameStats stats([] { return game_ticks(); });
#endif
    if (draw_tick_hook) stats.set_tick_counter([] { return pacing::draw_tick_count(); });
    stats.set_game_tick([] { return pacing::read_game_tick(); });   // spec M18-D10: ", tick <k>"
    VitaCaptureControl capture_control;
    // M18's instruments (spec M18-D1): the render thread's part, at every presented frame and at the end.
    static RunMeasurements measurements(o, frames);
    RenderLoopHooks hooks;
    hooks.pump_events = [window] { return !window || xplat_pump_events() == 1; };
    hooks.poll_exit = [] { return kernel.wait_for_exit_for(0); };
    hooks.now_ns = [] { return xplat_monotonic_ns(); };
    hooks.counters = measurements.counters();
    // Spec M18-D5: under --thread-layout m18 (the Vita) the render thread was created at 160 and raises itself to its
    // row's 96 at the first frame after SDL's audio thread has made its first callback, so that SDL thread, which takes
    // its priority from its creator's, was never created from a thread at 96 (in the individual queue, unpinned).
    bool render_raise_pending = o.thread_layout == ThreadLayout::M18;
    hooks.frame_presented = [window, &stats, &o, &capture_control, &audio_outputs,
                             &render_raise_pending](uint64_t frames_presented, uint64_t now_ns) {
        if (render_raise_pending && audio_threads_started(audio_outputs)) {
            render_raise_pending = false;
            const xplat_placement raised = placement_of(ThreadRole::Render, o.thread_layout, o.game_cpu, 0);
            if (xplat_thread_set_own_placement(raised))
                log::write(log::Level::Info, "render thread: priority %d from frame %llu (spec M18-D5)",
                           raised.vita_priority, static_cast<unsigned long long>(frames_presented));
            else
                log::write(log::Level::Warn, "render thread: could not raise its priority to %d", raised.vita_priority);
        }
        measurements.frame_presented(frames_presented, now_ns);
        if (capture_control.frame_presented(frames_presented))
            log::write(log::Level::Info, "Razor GPU capture requested after %llu successful frames for next actual frame: host0:jsrf-razor-gpu.sgx",
                       static_cast<unsigned long long>(frames_presented));
        if (window && frames_presented % 60 == 0) {
            const std::string title = "JSRF - frame " + std::to_string(frames_presented);
            xplat_window_set_title(window, title.c_str());
        }
        if (o.rhi_census.empty()) {
            if (const std::optional<std::string> line = stats.on_frame(frames_presented, now_ns))
                log::write(log::Level::Info, "%s", line->c_str());
        }
    };
    hooks.warn = [](const std::string& line) { log::write(log::Level::Warn, "%s", line.c_str()); };
    // Spec M19-D15 part 2: the render loop wakes about every frame time even when the game thread and the draw thread are stuck, so it
    // watches the game's tick counter. The device's s65 hang left no line behind; a counter that stands still for 5 s now logs where
    // the overlap and the frame queue stand (again after 10 s more, three lines at most). The first load of a stage can take seconds
    // without a tick on a slow card, so this is a warning to read beside the log, not a verdict.
    static host::pacing::StallWatch stall_watch(5'000'000'000ull, 10'000'000'000ull);
    hooks.idle = [](uint64_t now_ns) {
        if (!stall_watch.update(now_ns, host::pacing::read_game_tick())) return;
        const rhi::FrameQueue::WaitStats waits = frames.wait_stats();
        log::write(log::Level::Warn,
                   "STALL: game tick %u has not moved for %.1f s (report %u of %u); %s; frame queue: dropped %llu, acquire waits %llu (%llu ms), "
                   "render pop waits %llu, a frame queued for %llu ms",
                   stall_watch.tick(), double(stall_watch.stalled_ns(now_ns)) / 1e9, stall_watch.reports(), host::pacing::StallWatch::kMaxReports,
                   native::overlap_state_line().c_str(), static_cast<unsigned long long>(frames.dropped()),
                   static_cast<unsigned long long>(waits.acquire_waits), static_cast<unsigned long long>(waits.acquire_total_ns() / 1'000'000),
                   static_cast<unsigned long long>(waits.pop_waits), static_cast<unsigned long long>(frames.queued_for_ns() / 1'000'000));
    };
    std::function<void(const char*)> heap_logger;   // the Vita logs newlib's heap around a stall
#if defined(__vita__)
    heap_logger = [](const char* phase) { vita::log_heap(phase); };
#endif
    hooks.frame_executed = make_frame_executed_hook(
        o.render_stall,
        RenderStallHooks{[](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                         [](uint32_t milliseconds) { xplat_sleep_ns(uint64_t(milliseconds) * 1'000'000); },
                         heap_logger});
    if (o.deterministic) hooks.deadline_now_ns = [] { return kernel.virtual_time_ns().value_or(0); };
    const uint64_t run_for_ns = uint64_t(o.run_for_seconds) * 1'000'000'000;
    const uint64_t deadline = !o.run_for_seconds ? 0 : o.deterministic ? run_for_ns : boot_start_ns + run_for_ns;
    const LoopResult result = run_render_loop(*backend, frames, hooks, deadline);
    xd3d8::stop_recorder();   // spec M18-D10: the recorder's lines at exit (this thread does not record: it only logs)
    // Spec M17-D5a: how the recordings circulated. Parked: held by the render loop until the GPU's vertex notification
    // (gxm); fence waits: the render thread waiting for one with nothing to execute; the game thread's waits for a
    // recording to come back. Only a queue with a recording budget (the Vita's) waits, so a desktop logs nothing.
    const rhi::FrameQueue::StorageWaits storage_waits = frames.storage_waits();
    if (result.recordings_parked != 0 || storage_waits.count != 0)
        log::write(log::Level::Info,
                   "render: recordings parked %llu (at most %llu at once), arena fence waits %llu (%llu ms); the game "
                   "thread waited %llu times (%llu ms) for a recording",
                   static_cast<unsigned long long>(result.recordings_parked),
                   static_cast<unsigned long long>(result.parked_peak),
                   static_cast<unsigned long long>(result.fence_waits),
                   static_cast<unsigned long long>(result.fence_wait_ns / 1'000'000),
                   static_cast<unsigned long long>(storage_waits.count),
                   static_cast<unsigned long long>(storage_waits.ns / 1'000'000));
    measurements.run_ended();
    // Spec M17-D16: a probe comparison's queue drops nothing; the line lets the comparison check that it did not.
    if (o.keep_every_frame)
        log::write(log::Level::Info, "render: --keep-every-frame: the frame queue dropped %llu frames",
                   static_cast<unsigned long long>(frames.dropped()));
#if defined(__vita__)
    vita::log_exit_memory();   // M17-D3: the heap and the free bytes at the end of the run
#endif
    switch (result.end) {
        case LoopEnd::GuestStopped: end_process(0, (std::string("guest stopped: ") + xkrnl::describe(result.reason)).c_str());
        case LoopEnd::WindowClosed:
#if defined(__vita__)
            end_process(0, "user quit");
#else
            end_process(0, "window closed");
#endif
        case LoopEnd::RunForElapsed: end_process(0, "run-for elapsed");
        case LoopEnd::BackendFailed: end_process(1, ("rhi: " + result.error).c_str());
    }
    end_process(1, "render loop ended for an unknown reason");
}

}  // namespace host::native_host
