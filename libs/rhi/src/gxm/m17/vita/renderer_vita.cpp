// The M17 native libgxm renderer (spec M17-D0 to D4a, D11, D16, D22; plan Task 31). Vita only.
//
// This file only ties together what Tasks 6-30 decide and do. Every decision is a portable planner's (frame_walk,
// pass_plan, slot_ring, program_keys, miss_policy, ...); every libgxm call is in a Vita core part (device_vita,
// display_vita, scene_vita, render_targets_vita, draw_vita, program_cache_vita, texture_arena_vita). What is here is the
// ORDER, the ownership and the places where those parts meet:
//
//   create_gxm_renderer: the bank file is read and every program checked BEFORE sceGxmInitialize (a refused bank leaves
//     libgxm untouched, so vitaGL can start normally, M17-D11); then create_device holds every pool (M17-D3), the bank is
//     copied into its resident CDRAM block, the display starts, and the program cache, texture arena, render-target
//     surfaces, draw emitter and scene runner are built over the device.
//
//   execute(frame), M17-D4's order:
//     1  rhi::validate, the point-size check (M17-D1), the arena's frame-level texture checks;
//     2  retirement: texture revisions, parked targets (slot retirement happens in DrawEmitter::begin_frame);
//     3  the frame's resources, as the GLES2 backend orders them: every create, then every upload;
//     4  the KeyDeriver sees the uploads (each draw's keys are derived in the draw, once its vertex run is in the frame
//        slot, so a deferred FVL lowering is decided while the run is copied: draw_vita.h);
//     5  plan_passes, and the frame's last scene serial, so the slot ring knows when the frame's slots are free;
//     6  per pass: begin_scene, clears at their positions, draws, end_scene; each end_scene tells the arena what was
//        submitted;
//     7  the probe, when one is due: a copy of the back buffer, waited on before anything can draw into it again
//        (M17-D16);
//     8  the present, the frame's last scene (M17-D13);
//     9  the destroys, the miss file, statistics.
//
// sceGxmFinish runs only in finish_device, at teardown (M17-D2). Every wait names the newest submitted serial.
#include <rhi/gxm_renderer.h>

#include <psp2/gxm.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "gxm/m17/bank_format.h"
#include "gxm/m17/gpu_limit.h"
#include "gxm/m17/gpu_live.h"
#include "gxm/m17/miss_policy.h"
#include "gxm/m17/pass_plan.h"
#include "gxm/m17/present_plan.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/statistics.h"
#include "gxm/m17/texture_arena.h"
#include "gxm/m17/vertex_inputs.h"
#include "gxm/m17/vita/device_vita.h"
#include "gxm/m17/vita/display_vita.h"
#include "gxm/m17/vita/draw_vita.h"
#include "gxm/m17/vita/gpu_live_vita.h"
#include "gxm/m17/vita/gpu_waits_vita.h"
#include "gxm/m17/vita/program_cache_vita.h"
#include "gxm/m17/vita/render_targets_vita.h"
#include "gxm/m17/vita/scene_vita.h"
#include "gxm/m17/vita/target_sizes.h"
#include "gxm/m17/vita/texture_arena_vita.h"
#include "probe_report.h"

namespace rhi {
namespace {

using namespace rhi::gxm::m17;
using namespace rhi::gxm::m17::vita;
using Clock = std::chrono::steady_clock;

// The notification word of the probe and read-back copies: region entry 1 (entry 0 is the scenes' fragment word,
// Device::serials.word; entry 2 their vertex word, kVertexWordOffset).
constexpr size_t kCopyWordOffset = 1;
static_assert(kCopyWordOffset != kVertexWordOffset, "the copies and the scenes' vertex notifications have their own words");

// Indices of the time scopes (M17-D4's "the backend's time scopes"); the names are what statistic_lines() prints.
enum Scope : size_t { kScopeExecute, kScopeValidate, kScopeKeys, kScopeScenes, kScopePresent, kScopeCount };
const char* const kScopeNames[kScopeCount] = {"execute", "validation and texture commands", "keys and plans",
                                             "scenes and draws", "present"};

// The 16-byte aligned copy of a file the bank check works on before libgxm exists.
struct BankFile {
    std::vector<uint8_t> storage;
    size_t offset = 0;
    size_t size = 0;
    const uint8_t* data() const { return storage.data() + offset; }
    ByteView view() const { return {data(), size}; }
};

bool read_bank_file(const std::string& path, BankFile& out, std::string& err) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        err = "GXM bank " + path + ": cannot open the file (build one with tools/gxmbank, README \"The GXM program bank\")";
        return false;
    }
    const std::streamoff length = file.tellg();
    if (length <= 0) {
        err = "GXM bank " + path + ": the file is empty";
        return false;
    }
    out.storage.assign(size_t(length) + kBankAlignment, 0);
    const uintptr_t base = reinterpret_cast<uintptr_t>(out.storage.data());
    out.offset = (kBankAlignment - base % kBankAlignment) % kBankAlignment;
    out.size = size_t(length);
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(out.storage.data() + out.offset), std::streamsize(out.size));
    if (size_t(file.gcount()) != out.size) {
        err = "GXM bank " + path + ": read " + std::to_string(file.gcount()) + " of " + std::to_string(out.size) + " bytes";
        return false;
    }
    return true;
}

// The colour targets a draw may sample (draw_vita.h): TargetSurfaces' records plus a generation number that is new for each
// target's memory, so a control word made for one target is never reused for another that took its place.
class TargetView final : public ColorTargetSource {
public:
    TargetView(TargetSurfaces& targets, Device& device) : targets_(targets), device_(device) {}
    void created(TextureId id) { generations_[id] = ++counter_; }
    void destroyed(TextureId id) { generations_.erase(id); }
    bool color_target(TextureId id, ColorTargetView& view) const override {
        const ColorTarget* target = targets_.color(id);
        if (!target) return false;
        const auto generation = generations_.find(id);
        view = ColorTargetView{target->pixels, target->width, target->height,
                               generation == generations_.end() ? 0 : generation->second};
        // The scene about to be submitted samples this target: its memory must not be reused under it (render_targets_vita.h).
        targets_.note_use(id, device_.serials.next);
        return true;
    }

private:
    TargetSurfaces& targets_;
    Device& device_;
    std::unordered_map<TextureId, uint64_t> generations_;
    uint64_t counter_ = 0;
};

// Where a clear's three vertices go (scene_vita.h): the current frame slot, with the waits that implies.
class SlotVertices final : public ClearVertexSlot {
public:
    explicit SlotVertices(DrawEmitter& emitter) : emitter_(emitter) {}
    void* reserve(size_t bytes, size_t align, std::string& err) override {
        SlotBlock block;
        return emitter_.reserve(bytes, align, block, err) ? block.data : nullptr;
    }

private:
    DrawEmitter& emitter_;
};

class GxmRenderer final : public Backend {
public:
    explicit GxmRenderer(const GpuOptions& options)
        : options_(options), pending_probes_(options.probe_frames),
          scope_windows_(options.gxm_scope_windows, std::vector<std::string>(kScopeNames, kScopeNames + kScopeCount)),
          gpu_limit_(options.gxm_scope_windows),
          gpu_live_windows_(options.gxm_scope_windows, uint32_t(std::max(options.gxm_gpu_live, 0))) {
        std::sort(pending_probes_.begin(), pending_probes_.end());
        for (size_t i = 0; i < kScopeCount; ++i) stats_.time_scopes.push_back(TimeScope{kScopeNames[i], 0, 0});
        set_frame_queued_probe(options.frame_queued_for_ns);   // M18-D1: the waits' queued part (gpu_waits_vita.h)
    }
    ~GxmRenderer() override { shutdown(); }

    bool initialize(std::string& err) {
        // 1. The bank, before libgxm exists (M17-D11). A refusal here never touches sceGxmInitialize.
        BankFile file;
        if (!read_bank_file(options_.gxm_bank_path, file, err)) return false;
        std::string why;
        const BuildIdentity identity = current_build_identity();
        const std::optional<BankView> host_view = BankView::open(file.view(), identity, why);
        if (!host_view) {
            err = "GXM bank " + options_.gxm_bank_path + " refused: " + why;
            return false;
        }
        std::string check_error;
        host_view->for_each_program([&](const std::string& what, const BankProgram& program) {
            if (!check_error.empty()) return;
            const int status = sceGxmProgramCheck(reinterpret_cast<const SceGxmProgram*>(program.gxp));
            if (status < 0) {
                char text[32];
                std::snprintf(text, sizeof text, "0x%08X", unsigned(status));
                check_error = what + ": sceGxmProgramCheck failed " + text;
            }
        });
        if (!check_error.empty()) {
            err = "GXM bank " + options_.gxm_bank_path + " refused: " + check_error;
            return false;
        }

        // 2. The device: every pool held, once (M17-D3).
        DeviceOptions device_options;
        device_options.budget.bank_bytes = uint32_t(file.size);
        device_options.budget.probe = !options_.probe_frames.empty();
        device_options.display_queue_depth = options_.gxm_display_queue;
        device_options.frame_arenas = options_.frame_arenas;   // the recordings' blocks, drawn in place (M17-D5a)
        device_options.resident_memory = options_.resident_memory;   // the guest block, read in place (M18-D4.11)
        // Spec M18-D4.13: the resident runs' copies, in CDRAM (the GPU reads the cached guest block slowly). 24 MiB of
        // the 32 MiB of CDRAM the renderer leaves free; heavy names about 5 MiB of runs a frame.
        if (options_.gxm_resident_mirror && options_.resident_memory.data)
            device_options.budget.resident_mirror_bytes = 24u << 20;
        device_options.log = [this](const std::string& line) { log(line); };
        if (!create_device(device_, device_options, err)) return false;
        device_created_ = true;

        // 3. The bank, resident for the run: registered programs must stay in memory until they are unregistered.
        std::memcpy(device_.bank.base, file.data(), file.size);
        std::optional<BankView> resident = BankView::open(
            ByteView{static_cast<const uint8_t*>(device_.bank.base), file.size}, identity, why);
        if (!resident) {
            err = "GXM bank copy in CDRAM refused: " + why;
            return false;
        }
        bank_ = std::make_unique<BankView>(*resident);

        // 4. Everything that draws.
        if (!start_display(device_, err)) return false;
        ProgramCacheConfig cache_config;
        cache_config.fail_on_miss = options_.gxm_strict_bank || options_.gxm_deterministic;
        cache_config.max_vertex_programs = options_.gxm_patched_vertex_programs;
        cache_config.max_fragment_programs = options_.gxm_patched_fragment_programs;
        cache_ = std::make_unique<ProgramCache>(device_, *bank_, deriver_.table(), cache_config, stats_, misses_,
                                                [this](const std::string& line) { log(line); });
        if (!cache_->initialize(err)) return false;
        notifications_ = std::make_unique<GxmNotifications>(device_.serials.word);
        arena_ = std::make_unique<TextureArena>(device_.texture_arena_base(), device_.texture_arena_bytes(), *notifications_);
        targets_ = std::make_unique<TargetSurfaces>(device_, *notifications_, [this](const std::string& line) { log(line); });
        target_view_ = std::make_unique<TargetView>(*targets_, device_);
        DrawEmitterConfig emitter_config;
        emitter_config.compat = options_.gxm_gles2_compat;
        deriver_.set_native_vertex_math(options_.gxm_native_vertex_math);   // spec M27-D2
        emitter_ = std::make_unique<DrawEmitter>(device_, *cache_, *arena_, stats_, emitter_config,
                                                 [this](const std::string& line) { log(line); });
        emitter_->set_color_targets(target_view_.get());
        if (!emitter_->initialize(err)) return false;
        scenes_ = std::make_unique<SceneRunner>(device_, *targets_, emitter_->shadow(), stats_,
                                                [this](const std::string& line) { log(line); });
        clear_vertices_ = std::make_unique<SlotVertices>(*emitter_);
        log_patcher("boot");
        // 5. Razor GPU live metrics (--gxm-gpu-live; gpu_live_vita.h), after sceGxmInitialize as the SDK requires. A build
        //    or HUD setting that cannot run them logs why and the run goes on.
        if (options_.gxm_gpu_live >= 0) {
            std::string note;
            (void)gpu_live_.start(uint32_t(options_.gxm_gpu_live), note);
            log(note);
        }
        ready_ = true;
        return true;
    }

    const char* name() const override { return "gxm"; }
    bool supports_nv2a_vertices() const override { return true; }   // GXM is GPU-only (M17-D0)

    // Spec M17-D5a item 4: a frame whose runs were drawn in place is read by the GPU until the vertex notification of
    // its last scene, the present, whose serial is the newest submitted. A frame that drew nothing in place is read no
    // more once execute() returned.
    uint32_t arena_fence() override { return arena_read_after_execute_ ? device_.serials.submitted : 0; }
    bool arena_fence_passed(uint32_t fence) override {
        return !ready_ || !serial_pending(*device_.serials.vertex_word, fence);
    }
    void wait_arena_fence(uint32_t fence) override {
        if (!ready_ || !serial_pending(*device_.serials.vertex_word, fence)) return;
        // A wait names the newest submitted serial (M17-D2): the word cannot pass it while this thread, the only one that
        // submits scenes, waits, and once it is reached every older fence has passed too. A failed wait returns; the
        // render loop asks again.
        SceGxmNotification notification;
        notification.address = device_.serials.vertex_word;
        notification.value = device_.serials.submitted;
        (void)sceGxmNotificationWait(&notification);
    }

    void report_statistics() override {
        if (final_reported_) return;
        final_reported_ = true;
        report();
        for (const std::string& line : scope_windows_.lines()) log(line);
        if (!gpu_limit_.empty()) {
            drain_fragments();
            for (const std::string& line : gpu_limit_.lines()) log(line);
        }
        if (gpu_live_.running()) {
            for (const std::string& line : gpu_live_windows_.lines()) log(line);
            if (gpu_live_.errors() != 0) log("gxm gpu live: " + std::to_string(gpu_live_.errors()) + " failed collections");
        }
        log_patcher("exit");
        flush_misses();
    }

    // M17-D18: the back buffer's or a colour target's pixels, rows top first, as the frames executed so far left them.
    // Waits for the newest submitted scene, copies the surface into the probe buffer with the 2D engine and waits for
    // that copy (never sceGxmFinish); it changes no state a later frame depends on. Needs the probe buffer, which exists
    // when --probe-frames lists at least one frame (a test lists one that is never reached).
    bool read_color_image(TextureId target, ColorImage& image, std::string& err) override {
        if (!ready_) {
            err = "the gxm renderer is not running";
            return false;
        }
        const void* pixels = device_.back_color.base;
        uint32_t width = kBackBufferWidth, height = kBackBufferHeight, stride = kBackBufferWidth;
        if (target != 0) {
            const ColorTarget* color = targets_->color(target);
            if (!color) {
                err = "texture " + std::to_string(target) + " is not a live colour target";
                return false;
            }
            pixels = color->pixels;
            width = color->width;
            height = color->height;
            stride = color->stride_pixels;
        }
        std::vector<uint8_t> rgba;
        if (!copy_surface(pixels, stride, width, height, rgba, err)) return false;
        image.width = width;
        image.height = height;
        image.rgba = std::move(rgba);
        return true;
    }

    bool execute(const FrameList& frame, std::string& err) override {
        if (!ready_) {
            err = "the gxm renderer is not running";
            return false;
        }
        const Clock::time_point frame_start = Clock::now();
        const bool ok = run_frame(frame, err);
        // The frame's resident-mirror copies are read until its newest scene passes (resident_mirror.h).
        emitter_->frame_submitted(device_.serials.submitted);
        // Whatever the GPU still reads of this frame's arena after it returns (arena_fence).
        arena_read_after_execute_ = emitter_->runs_in_place() != 0;
        add_time(kScopeExecute, frame_start);
        // The miss file is written whatever happened: a strict-bank failure is the run that most needs it.
        flush_misses();
        // The render loop's frame number is the count of successful executes (render_loop.cpp), which is this one.
        if (ok) ++executed_frames_;
        if (ok && frame.frame_number() % 600 == 0) report();
        if (ok && !scope_windows_.empty()) note_scope_windows();
        if (ok) note_gpu_limit();
        if (ok) gpu_live_.collect(gpu_live_windows_, executed_frames_);   // once a frame (gpu_live_vita.h)
        return ok;
    }

private:
    // ---- the frame ------------------------------------------------------------------------------------------------

    bool run_frame(const FrameList& frame, std::string& err) {
        // 1. Validation: the RHI's rules, the point-size rule (M17-D1) before any resource changes, and the arena's frame-level
        //    texture checks (apply_texture_commands on its own table).
        Clock::time_point t = Clock::now();
        if (options_.gxm_validate) {
            err = validate(frame);
            if (!err.empty()) return false;
        }
        if (!check_point_sizes(frame, err)) return false;
        if (!arena_->validate_frame(frame, err)) return false;
        add_time(kScopeValidate, t);

        // 2-3. Retirement, then the frame's resources in the GLES2 backend's order: every create, then every upload.
        arena_->retire();
        targets_->retire();
        for (const TextureCreate& create : frame.texture_creates())
            if (!create_texture(create, err)) return false;
        for (const TextureUpdate& update : frame.texture_updates())
            if (!arena_->update(update.id, update.mip, frame.texture_bytes(update), update.data.size, err)) return false;

        // 4-5. The texture state the draws' keys read (the state the renderer will really have), and the passes.
        t = Clock::now();
        deriver_.apply_uploads(frame);
        const std::vector<PassPlan> plans = plan_passes(frame, history_);
        bool presents = false;
        for (const Command command : frame.commands()) presents = presents || command == Command::Present;
        const uint32_t scene_count = uint32_t(plans.size()) + (presents ? 1u : 0u);
        // The serial of the frame's last scene: the slot ring frees the frame's slots when the notification word reaches it.
        const uint32_t last_serial = device_.serials.next + scene_count - 1;
        add_time(kScopeKeys, t);

        // 6. The scenes.
        t = Clock::now();
        if (!emitter_->begin_frame(last_serial, err)) return false;
        scenes_->begin_frame();
        bool ok = true;
        for (const PassPlan& plan : plans) {
            ok = run_pass(frame, plan, err);
            if (!ok) break;
        }
        add_time(kScopeScenes, t);

        // 7. The probe: after the last pass, before the present, so the copy is done before anything draws again.
        if (ok && detail::take_due_probes(pending_probes_, frame.frame_number())) ok = probe(frame, err);

        // 8. The present.
        t = Clock::now();
        if (ok && presents) ok = run_present(err);
        add_time(kScopePresent, t);
        emitter_->end_frame();
        if (!ok) return false;

        // 9. The destroys, after the last draw that could sample them.
        deriver_.apply_destroys(frame);
        deriver_.release_unused_programs();
        for (const TextureId id : frame.texture_destroys())
            if (!destroy_texture(id, err)) return false;
        return true;
    }

    bool create_texture(const TextureCreate& create, std::string& err) {
        switch (create.desc.usage) {
            case TextureUsage::Sampled:
                return arena_->create(create.id, create.desc, err);
            case TextureUsage::ColorTarget:
                if (!targets_->create_color(create.id, create.desc.width, create.desc.height, err)) return false;
                target_view_->created(create.id);
                return true;
            case TextureUsage::DepthTarget:
                return targets_->create_depth(create.id, create.desc.width, create.desc.height, err);
        }
        err = "GXM: texture " + std::to_string(create.id) + " has an unknown usage";
        return false;
    }

    bool destroy_texture(TextureId id, std::string& err) {
        if (targets_->color(id)) {
            target_view_->destroyed(id);
            return targets_->destroy(id, err);
        }
        if (targets_->depth(id)) return targets_->destroy(id, err);
        return arena_->destroy(id, err);
    }

    // One pass is one scene: begin, the clears and draws in command order, end. The scene is ended even when a draw failed,
    // because libgxm wants BeginScene and EndScene paired and the present follows.
    bool run_pass(const FrameList& frame, const PassPlan& plan, std::string& err) {
        if (!scenes_->begin_scene(plan, err)) return false;
        emitter_->scene_began();
        size_t next_clear = 0;
        const auto clears_up_to = [&](uint32_t draw_index) {
            while (next_clear < plan.clear_draws.size() && plan.clear_draws[next_clear].before_draw <= draw_index) {
                const SyntheticPrograms& programs = cache_->clear();
                const ClearPrograms clear_programs{programs.vertex->program, programs.fragment->program};
                const bool drawn = scenes_->draw_clear(plan.clear_draws[next_clear], clear_programs, *clear_vertices_, err);
                // The clear set both programs behind the shadow's back: a default-uniform reservation is gone.
                emitter_->note_external_programs(programs.vertex->id, programs.fragment->id);
                if (!drawn) return false;
                ++next_clear;
            }
            return true;
        };
        const uint32_t end = plan.first_draw + plan.draw_count;
        bool ok = true;
        for (uint32_t index = plan.first_draw; ok && index < end; ++index)
            // Every scene has a depth surface: the back buffer's, the target's own, or its size's scratch (M17-D4a).
            ok = clears_up_to(index) && emitter_->draw(frame, frame.draws()[index], deriver_, true, err);
        ok = ok && clears_up_to(end);
        std::string end_error;
        const bool ended = scenes_->end_scene(end_error);
        arena_->note_submitted(device_.serials.submitted);
        if (!ok) return false;
        if (!ended) {
            err = end_error;
            return false;
        }
        return true;
    }

    bool run_present(std::string& err) {
        const SyntheticPrograms& programs = cache_->present();
        // M18-D1: with GPU-limit windows the display callback records this frame's end (executed_frames_ + 1: the frame
        // being executed, counted once it succeeds).
        const bool ok = present(device_, PresentPrograms{programs.vertex->program, programs.fragment->program}, stats_, err,
                                gpu_limit_.empty() ? nullptr : &fragments_, executed_frames_ + 1);
        arena_->note_submitted(device_.serials.submitted);
        // The present bound its programs, stream, texture and raster state behind the shadow's back.
        emitter_->shadow().invalidate(present_touched_fields());
        emitter_->note_external_programs(programs.vertex->id, programs.fragment->id);
        return ok;
    }

    // ---- waits, copies, probes ------------------------------------------------------------------------------------

    // Waits for the newest submitted scene when the notification word has not reached it (spec M17-D2: the only serial a
    // wait may name).
    bool wait_for_submitted_scenes(std::string& err) {
        const uint32_t submitted = device_.serials.submitted;
        if (submitted == 0 || !serial_pending(*device_.serials.word, submitted)) return true;
        return notifications_->wait(submitted) || (err = "GXM: waiting for the submitted scenes failed", false);
    }

    // Copies a linear A8B8G8R8 surface into the probe buffer with the 2D engine, tightly packed, and waits for the copy.
    bool copy_surface(const void* pixels, uint32_t stride_pixels, uint32_t width, uint32_t height,
                      std::vector<uint8_t>& rgba, std::string& err) {
        if (!device_.probe.base) {
            err = "the gxm renderer keeps no probe buffer (list a frame in --probe-frames to get one)";
            return false;
        }
        const size_t bytes = size_t(width) * height * 4;
        if (bytes > device_.probe.bytes) {
            err = "GXM probe: a " + std::to_string(width) + "x" + std::to_string(height) + " surface does not fit the probe buffer";
            return false;
        }
        if (!wait_for_submitted_scenes(err)) return false;
        volatile uint32_t* copy_word = device_.serials.word + kCopyWordOffset;
        SceGxmNotification done;
        done.address = copy_word;
        done.value = ++copy_serial_;
        const int status = sceGxmTransferCopy(width, height, 0, 0, SCE_GXM_TRANSFER_COLORKEY_NONE,
                                              SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR, SCE_GXM_TRANSFER_LINEAR, pixels, 0, 0,
                                              int32_t(stride_pixels) * 4, SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,
                                              SCE_GXM_TRANSFER_LINEAR, device_.probe.base, 0, 0, int32_t(width) * 4, nullptr, 0,
                                              &done);
        if (status < 0) {
            char text[48];
            std::snprintf(text, sizeof text, "GXM probe: sceGxmTransferCopy failed 0x%08X", unsigned(status));
            err = text;
            return false;
        }
        if (sceGxmNotificationWait(&done) < 0) {
            err = "GXM probe: waiting for the copy failed";
            return false;
        }
        const uint8_t* source = static_cast<const uint8_t*>(device_.probe.base);
        rgba.assign(source, source + bytes);
        return true;
    }

    // M17-D16: the back buffer as the frame left it, reported like the other renderers' probes.
    bool probe(const FrameList& frame, std::string& err) {
        std::vector<uint8_t> rgba;
        if (!copy_surface(device_.back_color.base, kBackBufferWidth, kBackBufferWidth, kBackBufferHeight, rgba, err))
            return false;
        float clear_rgba[4];
        last_color_clear(frame, clear_rgba);
        detail::report_probe(frame.frame_number(), rgba.data(), kBackBufferWidth, kBackBufferHeight, clear_rgba,
                             options_.probe_dir, [this](const std::string& line) { log(line); });
        return true;
    }

    // ---- reporting --------------------------------------------------------------------------------------------------

    // This frame's share of every scope, for --gxm-scope-windows: the render loop's frame number is the count of
    // successful executes (render_loop.cpp), which is this one.
    void note_scope_windows() {
        uint64_t frame_us[kScopeCount];
        for (size_t i = 0; i < kScopeCount; ++i) {
            frame_us[i] = stats_.time_scopes[i].microseconds - scope_us_before_[i];
            scope_us_before_[i] = stats_.time_scopes[i].microseconds;
        }
        scope_windows_.add_frame(executed_frames_, frame_us);
    }

    // M18-D1's GPU-limit signals for this frame (gpu_limit.h): its GPU waits, and the frame ends the display thread has
    // recorded since the last frame. The account is taken every frame, so a frame outside the windows starts the next
    // one's from zero.
    void note_gpu_limit() {
        const GpuWaitAccount waits = take_gpu_wait_account();
        if (gpu_limit_.empty()) return;
        gpu_limit_.add_frame(executed_frames_, waits.wait_ns, waits.queued_ns);
        drain_fragments();
    }

    void drain_fragments() {
        FragmentLog::Record r;
        while (fragments_.pop(r))
            gpu_limit_.add_fragment(fragment_sample(r.frame, r.submit_ns, r.callback_ns, r.previous_end_ns));
    }

    void add_time(Scope scope, Clock::time_point start) {
        TimeScope& entry = stats_.time_scopes[scope];
        entry.microseconds += uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
        ++entry.count;
    }

    void log(const std::string& line) const {
        if (options_.log) options_.log(line);
        else std::fprintf(stderr, "%s\n", line.c_str());
    }

    void report() const {
        for (const std::string& line : stats_.statistic_lines()) log(line);
        if (emitter_ && emitter_->mirror_attached()) {
            // Spec M18-D4.13's counters since the run started.
            const ResidentMirror::Stats& m = emitter_->mirror_stats();
            char line[200];
            std::snprintf(line, sizeof line,
                          "GXM resident mirror: runs from copies %llu, copies %llu (%.1f MiB), drawn in place %llu, "
                          "pool resets %llu", (unsigned long long)m.hits + (unsigned long long)m.copies,
                          (unsigned long long)m.copies, double(m.copied_bytes) / 1048576.0,
                          (unsigned long long)m.refusals, (unsigned long long)m.resets);
            log(line);
        }
    }

    // "gxm patcher (boot|exit): buffer <a>/<size>, vertex usse <a>/<size>, fragment usse <a>/<size>, host <a>" (spec M17-D3).
    void log_patcher(const char* when) const {
        if (!device_.patcher) return;
        const auto size_of = [&](const char* pool) {
            const Pool* found = device_.budget.find(pool);
            return found ? found->requested : 0u;
        };
        char line[200];
        std::snprintf(line, sizeof line, "gxm patcher (%s): buffer %u/%u, vertex usse %u/%u, fragment usse %u/%u, host %u", when,
                      unsigned(sceGxmShaderPatcherGetBufferMemAllocated(device_.patcher)), size_of("patcher-buffer"),
                      unsigned(sceGxmShaderPatcherGetVertexUsseMemAllocated(device_.patcher)), size_of("patcher-vertex-usse"),
                      unsigned(sceGxmShaderPatcherGetFragmentUsseMemAllocated(device_.patcher)), size_of("patcher-fragment-usse"),
                      unsigned(sceGxmShaderPatcherGetHostMemAllocated(device_.patcher)));
        log(line);
    }

    // Appends the keys missed since the last call to the miss file (M17-D11), one "vertex <hex>" or "fragment <hex>" a line.
    void flush_misses() {
        if (misses_.pending().empty()) return;
        std::ofstream out(options_.gxm_miss_path, std::ios::app);
        if (!out) {
            log("GXM bank: cannot write the miss file " + options_.gxm_miss_path);
            misses_.clear_pending();   // one line is enough; the keys are in the statistics' counts
            return;
        }
        for (const std::string& text : misses_.pending()) out << text << '\n';
        misses_.clear_pending();
    }

    // Teardown in the SDK's reverse order (graphics guide 4.6 and 11.3): the GPU is made idle first (finish_device, the
    // only sceGxmFinish, M17-D2), because the display queue may still hold the last frames that use the patched programs;
    // then whatever holds a patched program goes (the cache unbinds, releases and unregisters them), then the device.
    // Safe on a renderer that never became ready.
    void shutdown() {
        if (ready_) report_statistics();   // a renderer that failed to start has nothing to report
        ready_ = false;
        gpu_live_.stop();   // before sceGxmTerminate (destroy_device)
        if (device_created_) finish_device(device_);   // the caller has no scene open
        scenes_.reset();
        clear_vertices_.reset();
        emitter_.reset();
        target_view_.reset();
        targets_.reset();
        arena_.reset();
        notifications_.reset();
        if (cache_) cache_->shutdown();
        cache_.reset();
        bank_.reset();
        if (device_created_) destroy_device(device_);
        device_created_ = false;
    }

    GpuOptions options_;
    std::vector<uint64_t> pending_probes_;
    BackendStats stats_;
    ScopeWindows scope_windows_;
    uint64_t scope_us_before_[kScopeCount] = {};   // the scope totals after the previous frame
    uint64_t executed_frames_ = 0;
    GpuLimitWindows gpu_limit_;   // M18-D1, over the scope windows
    GpuLiveWindows gpu_live_windows_;   // Razor GPU live metrics over the scope windows (--gxm-gpu-live)
    GpuLiveSession gpu_live_;
    FragmentLog fragments_;       // filled by the display thread's callbacks (display_vita.h)
    MissLog misses_;
    Device device_;
    bool device_created_ = false;
    bool ready_ = false;
    bool final_reported_ = false;
    bool arena_read_after_execute_ = false;   // the last frame drew runs in place (arena_fence)
    uint32_t copy_serial_ = 0;
    // Before the program cache, which holds a reference to its key table.
    KeyDeriver deriver_;

    std::unique_ptr<BankView> bank_;
    std::unique_ptr<ProgramCache> cache_;
    std::unique_ptr<GxmNotifications> notifications_;
    std::unique_ptr<TextureArena> arena_;
    std::unique_ptr<TargetSurfaces> targets_;
    std::unique_ptr<TargetView> target_view_;
    std::unique_ptr<DrawEmitter> emitter_;
    std::unique_ptr<SceneRunner> scenes_;
    std::unique_ptr<SlotVertices> clear_vertices_;
    SurfaceHistory history_;
};

}  // namespace

std::unique_ptr<Backend> create_gxm_renderer(xplat_window*, const GpuOptions& options, std::string& err) {
    auto renderer = std::make_unique<GxmRenderer>(options);
    if (!renderer->initialize(err)) return nullptr;   // the destructor tears down whatever was built
    return renderer;
}

}  // namespace rhi
