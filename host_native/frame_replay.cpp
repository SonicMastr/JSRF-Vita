#include "frame_replay.h"

#include <algorithm>
#include <cstring>

#include <memory>

#include <xplat/xplat.h>

#include "gxm/m17/bank_format.h"
#include "gxm_options.h"
#include "log.h"
#if defined(__vita__)
#include "vita/budget.h"
#endif

namespace host::native_host {

namespace fs = std::filesystem;

namespace {

// One vertex of the restore quad, in the pre-transformed shape (rhi_test_helpers.h, libs/xd3d8): a clip-space position
// and one texture coordinate pair.
struct QuadVertex {
    float position[4];
    float uv[2];
};

// Draws `texture` (width x height RGBA8, rows top first) over the whole surface of the pass that is open: two triangles
// from clip-space corner to corner, texel (0, 0) at the top left. D3D's row 0 is the top row, which every renderer stores
// first (libs/rhi/src/gles2/gles2_backend.cpp, "Orientation"), so texture row r lands on surface row r. Point sampling
// at texel centres, clamped, no mip chain, no blending, no depth and stage 0 selecting the texture for colour and
// alpha: the copy asks nothing of the renderer except to sample a texel and store it.
void draw_restore_quad(rhi::FrameList& frame, rhi::TextureId texture, uint32_t width, uint32_t height) {
    constexpr float z = 0.5f, w = 1.0f;
    const QuadVertex top_left = {{-1, 1, z, w}, {0, 0}}, top_right = {{1, 1, z, w}, {1, 0}};
    const QuadVertex bottom_left = {{-1, -1, z, w}, {0, 1}}, bottom_right = {{1, -1, z, w}, {1, 1}};
    const QuadVertex corners[6] = {top_left, top_right, bottom_left, top_right, bottom_right, bottom_left};

    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::PreTransformed;
    draw.program.stages[0].color_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = rhi::StageArg::Texture;
    draw.program.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].alpha_arg1 = rhi::StageArg::Texture;
    draw.pipeline.depth_write = false;   // the defaults leave blending, depth test, stencil and culling off
    draw.layout.stride = sizeof(QuadVertex);
    draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    draw.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 16};
    draw.viewport = {0, 0, float(width), float(height), 0.0f, 1.0f};
    draw.textures[0].texture = texture;
    draw.textures[0].sampler = {rhi::Filter::Point, rhi::Filter::Point, rhi::Filter::Point, false,
                                rhi::AddressMode::Clamp, rhi::AddressMode::Clamp, 0.0f};
    draw.vertices = frame.append(corners, sizeof corners);
    draw.prim = rhi::Prim::TriangleList;
    draw.count = 6;
    frame.draw(draw);
}

std::string size_text(const rhi::TextureDesc& desc) {
    return std::to_string(desc.width) + "x" + std::to_string(desc.height);
}

std::string surface_name(rhi::TextureId id) {
    return id == host::kBackBufferTarget ? "the back buffer" : "target " + std::to_string(id);
}

}  // namespace

bool StartStateRestorer::restore_frame(const host::FrameRecord& record, rhi::FrameList& frame, std::string& err) {
    const std::string number = std::to_string(record.frame_number());

    // A surface whose colour the recording renderer could not read back: nothing honest can be drawn in its place.
    for (const host::TargetColour& target : record.targets) {
        if (target.unavailable.empty()) continue;
        err = "frame " + number + " cannot be replayed: the colour of " + surface_name(target.id) +
              " was not recorded (" + target.unavailable + ")";
        return false;
    }

    // The recording's start state against what this replay has done to the renderer.
    const std::string cannot_follow = "frame " + number + " cannot follow what was replayed: ";
    const std::string in_order = " (replay each recording once, in frame order)";
    std::map<rhi::TextureId, rhi::TextureDesc> start;
    for (const host::StartTexture& texture : record.alive) {
        if (texture.id >= kRestoreTextureBase) {
            err = "frame " + number + ": texture " + std::to_string(texture.id) +
                  " is in the id range this replay keeps for its own textures";
            return false;
        }
        start[texture.id] = texture.desc;
        if (destroyed_.count(texture.id)) {
            err = cannot_follow + "texture " + std::to_string(texture.id) +
                  " is alive at its start, but this replay destroyed it earlier" + in_order;
            return false;
        }
        const auto held = alive_.find(texture.id);
        if (held == alive_.end()) continue;
        const rhi::TextureDesc& here = held->second;
        const rhi::TextureDesc& there = texture.desc;
        if (here.width != there.width || here.height != there.height) {
            err = cannot_follow + "texture " + std::to_string(texture.id) + " is " + size_text(there) + " here and " +
                  size_text(here) + " in the renderer";
            return false;
        }
        if (here.format != there.format || here.mip_levels != there.mip_levels || here.usage != there.usage) {
            err = cannot_follow + "texture " + std::to_string(texture.id) +
                  " has another format, level count or use here than in the renderer";
            return false;
        }
    }
    for (const rhi::TextureCreate& create : record.frame.texture_creates()) {
        const bool held_without_being_alive_at_start = alive_.count(create.id) && !start.count(create.id);
        if (destroyed_.count(create.id) || held_without_being_alive_at_start) {
            err = cannot_follow + "it creates texture " + std::to_string(create.id) +
                  ", which this replay created before" + in_order;
            return false;
        }
    }

    frame.reset();
    frame.begin_frame(0);   // the number no probe names

    // Textures first: the recording's alive set, then the bytes of the ones the frame samples, then a temporary texture
    // per surface to restore, holding its colour.
    for (const host::StartTexture& texture : record.alive)
        if (!alive_.count(texture.id)) frame.create_texture(texture.id, texture.desc);
    for (const host::SampledTexture& texture : record.sampled)
        for (const host::TextureLevel& level : texture.levels)
            frame.update_texture(texture.id, level.mip, level.bytes.data(), level.bytes.size());
    std::vector<rhi::TextureId> restore_textures;
    for (const host::TargetColour& target : record.targets) {
        const rhi::TextureId id = kRestoreTextureBase + next_restore_texture_++;
        restore_textures.push_back(id);
        frame.create_texture(id, rhi::TextureDesc{rhi::TextureFormat::RGBA8, target.width, target.height, 1,
                                                  rhi::TextureUsage::Sampled});
        frame.update_texture(id, 0, target.rgba.data(), target.rgba.size());
    }

    // One pass per surface. The pass keeps nothing it does not draw (it covers the whole surface), and a surface this
    // renderer has never drawn to is cleared by the renderer first (pass_clear.h), which the quad then overwrites.
    for (size_t i = 0; i < record.targets.size(); ++i) {
        const host::TargetColour& target = record.targets[i];
        frame.begin_pass(rhi::Target{target.id, 0}, rhi::ClearOp{});
        draw_restore_quad(frame, restore_textures[i], target.width, target.height);
        frame.end_pass();
    }

    // Last, what the recording says is gone, and the temporaries.
    for (const auto& [id, desc] : alive_)
        if (!start.count(id)) frame.destroy_texture(id);
    for (const rhi::TextureId id : restore_textures) frame.destroy_texture(id);
    frame.present();
    return true;
}

void StartStateRestorer::executed(const host::FrameRecord& record) {
    std::set<rhi::TextureId> start;
    for (const host::StartTexture& texture : record.alive) start.insert(texture.id);
    for (const auto& [id, desc] : alive_)
        if (!start.count(id)) destroyed_.insert(id);   // the restore frame destroyed it
    alive_.clear();
    for (const host::StartTexture& texture : record.alive) alive_[texture.id] = texture.desc;
    // The recorded frame's own texture commands, in their order: it created and destroyed textures too.
    const rhi::FrameList& frame = record.frame;
    size_t creates = 0, destroys = 0;
    for (const rhi::Command command : frame.commands()) {
        if (command == rhi::Command::CreateTexture) {
            const rhi::TextureCreate& create = frame.texture_creates()[creates++];
            alive_[create.id] = create.desc;
        } else if (command == rhi::Command::DestroyTexture) {
            const rhi::TextureId id = frame.texture_destroys()[destroys++];
            alive_.erase(id);
            destroyed_.insert(id);
        }
    }
}

std::vector<uint64_t> replay_probe_frames(const std::vector<fs::path>& files) {
    std::vector<uint64_t> numbers;
    for (const fs::path& file : files)
        if (const std::optional<uint64_t> number = host::frame_record_file_number(file.filename().string()))
            numbers.push_back(*number);
    return numbers;
}

namespace {

// What differs between the build that recorded a frame and this one, for the log; "" when nothing does. A recording is
// replayed whatever the recorder was (the frame is independent of the emitters), but a person comparing results should
// know.
std::string identity_difference(const rhi::gxm::m17::BuildIdentity& recorded) {
    const rhi::gxm::m17::BuildIdentity current = rhi::gxm::m17::current_build_identity();
    std::vector<std::string> parts;
    if (recorded.emitter_sha256 != current.emitter_sha256)
        parts.push_back("emitter digest " + rhi::gxm::m17::digest_hex(recorded.emitter_sha256).substr(0, 12) +
                        ", this build's " + rhi::gxm::m17::digest_hex(current.emitter_sha256).substr(0, 12));
    if (recorded.format != current.format)
        parts.push_back("bank format " + std::to_string(recorded.format) + ", this build's " + std::to_string(current.format));
    if (recorded.fast_vertex_lowering != current.fast_vertex_lowering)
        parts.push_back("fast vertex lowering " + std::to_string(recorded.fast_vertex_lowering) + ", this build's " +
                        std::to_string(current.fast_vertex_lowering));
    if (recorded.cg_options_mask != current.cg_options_mask)
        parts.push_back("Cg options " + std::to_string(recorded.cg_options_mask) + ", this build's " +
                        std::to_string(current.cg_options_mask));
    std::string text;
    for (const std::string& part : parts) text += (text.empty() ? "" : "; ") + part;
    return text;
}

}  // namespace

bool replay_frames(rhi::Backend& backend, const std::vector<fs::path>& files, const ReplayLog& log, uint64_t& replayed,
                   std::string& err) {
    replayed = 0;
    StartStateRestorer restorer;
    bool identity_noted = false;
    for (const fs::path& file : files) {
        host::FrameRecord record;
        if (!host::read_frame_record_file(file, record, err)) return false;
        const std::string number = std::to_string(record.frame_number());
        if (!identity_noted) {
            const std::string difference = identity_difference(record.recorder);
            if (!difference.empty() && log)
                log("replay: frame " + number + " was recorded by a different build (" + difference + ")");
            identity_noted = true;
        }
        rhi::FrameList restore;
        if (!restorer.restore_frame(record, restore, err)) return false;
        std::string failure;
        if (!backend.execute(restore, failure)) {
            err = "frame " + number + ": restoring its start state failed: " + failure;
            return false;
        }
        if (!backend.execute(record.frame, failure)) {
            err = "frame " + number + ": " + failure;
            return false;
        }
        restorer.executed(record);
        ++replayed;
        if (log)
            log("replay: frame " + number + " restored (" + std::to_string(record.alive.size()) + " textures, " +
                std::to_string(record.sampled.size()) + " with bytes, " + std::to_string(record.targets.size()) +
                " surfaces) and run");
    }
    return true;
}

int run_frame_replay(const host::Options& o) {
    const auto fail = [](const std::string& message) {
        log::write(log::Level::Error, "%s", message.c_str());
        log::flush();
        return 1;
    };
    std::vector<fs::path> files;
    std::string err;
    if (!host::list_frame_records(o.replay_dir, files, err)) return fail("--replay-dir: " + err);
    if (files.empty()) return fail("--replay-dir: " + o.replay_dir.string() + " holds no frame recordings");
    log::write(log::Level::Info, "replay: %llu recordings from %s",
               static_cast<unsigned long long>(files.size()), o.replay_dir.string().c_str());

    // The window and the renderer, as the game's run makes them (boot.cpp), with the probes the recordings name.
    const bool null_renderer = o.renderer == host::Renderer::Null;
    const bool gles2 = o.renderer == host::Renderer::Gles2;
    uint32_t window_flags = o.hidden_window ? uint32_t(XPLAT_WINDOW_HIDDEN) : 0u;
    if (gles2) window_flags |= XPLAT_WINDOW_OPENGL_ES;
#if defined(__vita__)
    const bool needs_window = true;   // the Vita's window is only the event pump's record (xplat/src/vita/window.cpp)
#else
    const bool needs_window = !null_renderer;
#endif
    xplat_window* window = needs_window ? xplat_window_create_ex("JSRF replay", 640, 480, window_flags) : nullptr;
    if (!window && needs_window) return fail(std::string("window: ") + xplat_last_error());
    rhi::GpuOptions gpu_options;
#if defined(__vita__)
    gpu_options.vita_free_ram_bytes = vita::kRendererFreeRamBytes;
#endif
    gpu_options.probe_frames = replay_probe_frames(files);   // every recorded frame is probed (M17-D18)
    gpu_options.probe_dir = o.probe_dir;
    gpu_options.shader_identity_dir = o.shader_identity_dir;
    host::apply_gxm_options(o, gpu_options);
    gpu_options.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    std::unique_ptr<rhi::Backend> backend;
    if (o.renderer == host::Renderer::Gxm) {
        // The backend arrives with M17 Task 30; boot() refuses the option the same way until then.
        err = "the gxm renderer is not built into this host yet";
    } else if (null_renderer) {
        backend = rhi::create_null_backend();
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
    log::write(log::Level::Info, "rhi: %s renderer", backend->name());

    uint64_t replayed = 0;
    const bool ok = replay_frames(*backend, files,
                                  [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                                  replayed, err);
    backend->report_statistics();
    // The backend before the window: its GL objects live in the window's context.
    backend.reset();
    if (window) xplat_window_destroy(window);
    if (!ok) return fail("replay: " + err);
    log::write(log::Level::Info, "replay: %llu of %llu frames replayed", static_cast<unsigned long long>(replayed),
               static_cast<unsigned long long>(files.size()));
    log::flush();
    return 0;
}

}  // namespace host::native_host
