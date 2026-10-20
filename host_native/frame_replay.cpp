#include "frame_replay.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <memory>

#include <rhi/gxm_renderer.h>
#include <xplat/xplat.h>

#include "gxm/m17/bank_format.h"
#include "gxm_options.h"
#include "log.h"
#if defined(__vita__)
#include "vita/budget.h"
#include "vita/record_file.h"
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

// The smallest power of two at least `size`: the gxm renderer's texture arena takes power-of-two textures only (spec
// M17-D7: xd3d8 creates no other), so a restore texture is one, holding the surface in its top left.
uint32_t power_of_two_at_least(uint32_t size) {
    uint32_t pot = 1;
    while (pot < size) pot <<= 1;
    return pot;
}

// Draws the top-left `width` x `height` texels of `texture` (pot_width x pot_height RGBA8, rows top first) over the
// whole surface of the pass that is open: two triangles from clip-space corner to corner, texel (0, 0) at the top left
// and the coordinates running to (width / pot_width, height / pot_height), so each pixel centre lands on its texel's
// centre. D3D's row 0 is the top row, which every renderer stores first (libs/rhi/src/gles2/gles2_backend.cpp,
// "Orientation"), so texture row r lands on surface row r. Point sampling at texel centres, clamped, no mip chain, no
// blending, no depth and stage 0 selecting the texture for colour and alpha: the copy asks nothing of the renderer
// except to sample a texel and store it.
void draw_restore_quad(rhi::FrameList& frame, rhi::TextureId texture, uint32_t width, uint32_t height,
                       uint32_t pot_width, uint32_t pot_height) {
    constexpr float z = 0.5f, w = 1.0f;
    const float u = float(width) / float(pot_width), v = float(height) / float(pot_height);   // exact: powers of two
    const QuadVertex top_left = {{-1, 1, z, w}, {0, 0}}, top_right = {{1, 1, z, w}, {u, 0}};
    const QuadVertex bottom_left = {{-1, -1, z, w}, {0, v}}, bottom_right = {{1, -1, z, w}, {u, v}};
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

std::vector<SharedLevel> share_sampled_levels(host::FrameRecord& record) {
    std::vector<SharedLevel> levels;
    for (host::SampledTexture& texture : record.sampled)
        for (host::TextureLevel& level : texture.levels)
            levels.push_back(SharedLevel{texture.id, level.mip,
                                         std::make_shared<const std::vector<uint8_t>>(std::move(level.bytes))});
    return levels;
}

bool StartStateRestorer::restore_frame(const host::FrameRecord& record, rhi::FrameList& frame, std::string& err) {
    host::FrameRecord copy;
    copy.sampled = record.sampled;
    return restore_frame(record, share_sampled_levels(copy), frame, err);
}

bool StartStateRestorer::restore_frame(const host::FrameRecord& record, const std::vector<SharedLevel>& levels,
                                       rhi::FrameList& frame, std::string& err) {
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
    for (const SharedLevel& level : levels) frame.update_texture(level.id, level.mip, level.bytes);
    std::vector<rhi::TextureId> restore_textures;
    for (const host::TargetColour& target : record.targets) {
        const rhi::TextureId id = kRestoreTextureBase + next_restore_texture_++;
        restore_textures.push_back(id);
        const uint32_t pot_width = power_of_two_at_least(target.width), pot_height = power_of_two_at_least(target.height);
        frame.create_texture(id, rhi::TextureDesc{rhi::TextureFormat::RGBA8, pot_width, pot_height, 1,
                                                  rhi::TextureUsage::Sampled});
        // The surface's rows in the top left; the rest is never sampled.
        std::vector<uint8_t> texels(size_t(pot_width) * pot_height * 4, 0);
        for (uint32_t y = 0; y < target.height; ++y)
            std::memcpy(texels.data() + size_t(y) * pot_width * 4, target.rgba.data() + size_t(y) * target.width * 4,
                        size_t(target.width) * 4);
        frame.update_texture(id, 0, texels.data(), texels.size());
    }

    // One pass per surface. The pass keeps nothing it does not draw (it covers the whole surface), and a surface this
    // renderer has never drawn to is cleared by the renderer first (pass_clear.h), which the quad then overwrites.
    for (size_t i = 0; i < record.targets.size(); ++i) {
        const host::TargetColour& target = record.targets[i];
        frame.begin_pass(rhi::Target{target.id, 0}, rhi::ClearOp{});
        draw_restore_quad(frame, restore_textures[i], target.width, target.height,
                          power_of_two_at_least(target.width), power_of_two_at_least(target.height));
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

uint64_t draw_cut_frame_number(uint64_t frame, uint32_t draws) { return frame * kDrawCutScale + draws; }

rhi::FrameList frame_through_draw(const rhi::FrameList& frame, size_t draws, uint64_t number) {
    rhi::FrameList cut;
    // The arena first, as the reader does (frame_record.cpp read_frame): an empty frame list starts it at offset 0, so
    // the ranges the copied commands carry point at the same bytes.
    cut.append(frame.arena().data(), frame.arena().size());
    size_t passes = 0, creates = 0, updates = 0, destroys = 0, clears = 0, drawn = 0;
    for (const rhi::Command command : frame.commands()) {
        switch (command) {
            case rhi::Command::BeginFrame: cut.begin_frame(number); break;
            case rhi::Command::BeginPass:
                cut.begin_pass(frame.pass_target(passes), frame.pass_clear(passes));
                ++passes;
                break;
            case rhi::Command::EndPass: cut.end_pass(); break;
            case rhi::Command::Present: cut.present(); break;
            case rhi::Command::CreateTexture: {
                const rhi::TextureCreate& create = frame.texture_creates()[creates++];
                cut.create_texture(create.id, create.desc);
                break;
            }
            case rhi::Command::UpdateTexture: {
                const rhi::TextureUpdate& update = frame.texture_updates()[updates++];
                if (update.pixels)
                    cut.update_texture(update.id, update.mip, frame.texture_bytes(update), update.data.size);
                else
                    cut.update_texture(update.id, update.mip, update.data);
                break;
            }
            case rhi::Command::DestroyTexture: cut.destroy_texture(frame.texture_destroys()[destroys++]); break;
            case rhi::Command::Clear: cut.clear(frame.clears()[clears++]); break;
            case rhi::Command::Draw:
                cut.draw(frame.draws()[drawn++]);
                if (drawn == draws) {
                    // The cut: close the pass that holds the draw and present what the frame has drawn so far.
                    cut.end_pass();
                    cut.present();
                    return cut;
                }
                break;
        }
    }
    return cut;   // fewer draws than asked for: the whole frame (the caller checks the count first)
}

namespace {

const char* vertex_path_name(const rhi::DrawCall& draw) {
    switch (draw.program.vertex) {
        case rhi::VertexMode::FixedFunction: return draw.program.lighting ? "fixed-function lit" : "fixed-function";
        case rhi::VertexMode::PreTransformed: return "pre-transformed";
        case rhi::VertexMode::Nv2a: return "NV2A";
    }
    return "?";
}

const char* prim_name(rhi::Prim prim) {
    switch (prim) {
        case rhi::Prim::TriangleList: return "triangle list";
        case rhi::Prim::TriangleStrip: return "triangle strip";
        case rhi::Prim::LineList: return "line list";
        case rhi::Prim::LineStrip: return "line strip";
        case rhi::Prim::PointList: return "point list";
    }
    return "?";
}

const char* cull_name(rhi::CullMode cull) {
    switch (cull) {
        case rhi::CullMode::None: return "none";
        case rhi::CullMode::Front: return "front";
        case rhi::CullMode::Back: return "back";
    }
    return "?";
}

}  // namespace

std::string describe_draw(const rhi::FrameList& frame, size_t pass, size_t index, const rhi::DrawCall& draw) {
    std::string text = "replay: frame " + std::to_string(frame.frame_number()) + " draw " + std::to_string(index) +
                       ": pass " + std::to_string(pass + 1) + " on " + surface_name(frame.pass_target(pass).color) +
                       ", " + vertex_path_name(draw) + ", " + prim_name(draw.prim) + " of " +
                       std::to_string(draw.count) + (draw.indices.size != 0 ? " indices" : " vertices") + " from " +
                       std::to_string(draw.first) + ", " + (draw.program.combiners ? "combiners" : "stages") +
                       ", textures ";
    std::string textures;
    for (const rhi::TextureBinding& binding : draw.textures)
        if (binding.texture != 0) textures += (textures.empty() ? "" : ",") + std::to_string(binding.texture);
    text += textures.empty() ? "-" : textures;
    const rhi::PipelineState& p = draw.pipeline;
    // The blend factors and operation, the depth and stencil functions and the stencil operations (fail, depth fail,
    // pass) as their rhi enumerator values (draw_types.h).
    text += p.blend_enable ? ", blend src " + std::to_string(int(p.src)) + " dst " + std::to_string(int(p.dst)) +
                                 " op " + std::to_string(int(p.blend_op))
                           : std::string(", blend off");
    text += p.depth_enable ? ", depth func " + std::to_string(int(p.depth_func)) + (p.depth_write ? " write" : " no write")
                           : std::string(", depth off");
    const rhi::StencilState& st = p.stencil;
    text += st.enable ? ", stencil func " + std::to_string(int(st.func)) + " ref " + std::to_string(int(st.ref)) +
                            " ops " + std::to_string(int(st.fail)) + "/" + std::to_string(int(st.depth_fail)) + "/" +
                            std::to_string(int(st.pass))
                      : std::string(", stencil off");
    text += std::string(", cull ") + cull_name(p.cull);
    // What decides whether the draw's fragment work can be seen (spec M18-D4.14): the colour mask (bit 0 R .. 3 A) and
    // the alpha test (its CompareFunc value; Always is off).
    text += ", colour mask " + std::to_string(int(p.color_write_mask)) + ", alpha test " +
            (draw.program.alpha_test == rhi::CompareFunc::Always ? std::string("off")
                                                                 : std::to_string(int(draw.program.alpha_test)));
    return text;
}

namespace {

// A float as printf's %g writes it: 0.25, 1, 1e-05.
std::string short_float(float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%g", double(value));
    return text;
}

}  // namespace

std::string describe_clear(const rhi::FrameList& frame, size_t pass, const size_t* next_draw, const rhi::ClearOp& clear) {
    std::string text = "replay: frame " + std::to_string(frame.frame_number()) + " pass " + std::to_string(pass + 1);
    text += next_draw ? " clears before draw " + std::to_string(*next_draw) + ": "
                      : " on " + surface_name(frame.pass_target(pass).color) + " begins, clearing ";
    std::string what;
    if (clear.color)
        what = "colour (" + short_float(clear.rgba[0]) + ", " + short_float(clear.rgba[1]) + ", " +
               short_float(clear.rgba[2]) + ", " + short_float(clear.rgba[3]) + ")";
    if (clear.depth) what += (what.empty() ? "" : ", ") + std::string("depth ") + short_float(clear.z);
    if (clear.stencil) what += (what.empty() ? "" : ", ") + std::string("stencil ") + std::to_string(int(clear.s));
    return text + (what.empty() ? "nothing" : what);
}

rhi::GpuOptions replay_gpu_options(const host::Options& o, const std::vector<fs::path>& files) {
    rhi::GpuOptions gpu_options;
    gpu_options.probe_frames = replay_probe_frames(files);   // every recorded frame is probed (M17-D18)
    // --replay-draws: each cut is probed under its own number (run_frame_replay allows one recording with cuts).
    const std::vector<uint64_t> recorded = gpu_options.probe_frames;
    for (const uint64_t frame : recorded)
        for (const uint32_t draws : o.replay_draws) gpu_options.probe_frames.push_back(draw_cut_frame_number(frame, draws));
    gpu_options.probe_dir = o.probe_dir;
    gpu_options.experimental_gpu_vertices = o.gpu_vertices;
    gpu_options.shader_identity_dir = o.shader_identity_dir;
    host::apply_gxm_options(o, gpu_options);
    return gpu_options;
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

namespace {

// Runs `record` again through each of `draw_counts` draws, each from the recording's start state (a restore frame
// first), and probed under draw_cut_frame_number. The textures the renderer holds then match the recording's start
// again, which only a frame that creates and destroys nothing leaves possible: a texture id is never used twice.
bool replay_cuts(rhi::Backend& backend, const host::FrameRecord& record, const std::vector<SharedLevel>& levels,
                 const std::vector<uint32_t>& draw_counts, StartStateRestorer& restorer, const ReplayLog& log,
                 std::string& err) {
    if (draw_counts.empty()) return true;
    const rhi::FrameList& frame = record.frame;
    const std::string number = std::to_string(record.frame_number());
    if (!frame.texture_creates().empty() || !frame.texture_destroys().empty()) {
        err = "frame " + number + " creates or destroys textures, so --replay-draws cannot run it again";
        return false;
    }
    for (const uint32_t draws : draw_counts) {
        if (draws > frame.draws().size()) {
            err = "frame " + number + " has " + std::to_string(frame.draws().size()) + " draws; --replay-draws " +
                  std::to_string(draws) + " is beyond them";
            return false;
        }
        rhi::FrameList restore;
        if (!restorer.restore_frame(record, levels, restore, err)) return false;
        std::string failure;
        if (!backend.execute(restore, failure)) {
            err = "frame " + number + ": restoring its start state failed: " + failure;
            return false;
        }
        const uint64_t cut_number = draw_cut_frame_number(record.frame_number(), draws);
        if (!backend.execute(frame_through_draw(frame, draws, cut_number), failure)) {
            err = "frame " + number + " through draw " + std::to_string(draws) + ": " + failure;
            return false;
        }
        restorer.executed(record);
        if (log)
            log("replay: frame " + number + " through draw " + std::to_string(draws) + " run as frame " +
                std::to_string(cut_number));
    }
    return true;
}

}  // namespace

bool replay_frames(rhi::Backend& backend, const std::vector<fs::path>& files, const ReplayLog& log, uint64_t& replayed,
                   std::string& err, const ReplaySettings& settings) {
    replayed = 0;
    StartStateRestorer restorer;
    bool identity_noted = false;
    for (const fs::path& file : files) {
        host::FrameRecord record;
        if (!(settings.read_record ? settings.read_record(file, record, err) : host::read_frame_record_file(file, record, err)))
            return false;
        const std::vector<SharedLevel> levels = share_sampled_levels(record);
        const std::string number = std::to_string(record.frame_number());
        if (!identity_noted) {
            const std::string difference = identity_difference(record.recorder);
            if (!difference.empty() && log)
                log("replay: frame " + number + " was recorded by a different build (" + difference + ")");
            identity_noted = true;
        }
        rhi::FrameList restore;
        if (!restorer.restore_frame(record, levels, restore, err)) return false;
        std::string failure;
        if (!backend.execute(restore, failure)) {
            err = "frame " + number + ": restoring its start state failed: " + failure;
            return false;
        }
        restore.reset();   // its uploads were consumed; only the shared levels stay, for the cuts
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
        if (settings.describe && log) {
            size_t passes = 0, drawn = 0, clears = 0;
            for (const rhi::Command command : record.frame.commands()) {
                if (command == rhi::Command::BeginPass) {
                    log(describe_clear(record.frame, passes, nullptr, record.frame.pass_clear(passes)));
                    ++passes;
                } else if (command == rhi::Command::Clear) {
                    const size_t next = drawn + 1;
                    log(describe_clear(record.frame, passes - 1, &next, record.frame.clears()[clears++]));
                } else if (command == rhi::Command::Draw) {
                    log(describe_draw(record.frame, passes - 1, drawn + 1, record.frame.draws()[drawn]));
                    ++drawn;
                }
            }
        }
        if (!replay_cuts(backend, record, levels, settings.draw_counts, restorer, log, err)) return false;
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
    // The cuts' probe numbers (frame * 100000 + draws) lie above every later recorded frame's, and a probe listed below
    // a frame being executed is taken at that frame (probe_report.h), so one recording's cuts would take another's.
    if (!o.replay_draws.empty() && files.size() != 1)
        return fail("--replay-draws: " + o.replay_dir.string() + " holds " + std::to_string(files.size()) +
                    " recordings; give a folder with one");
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
    rhi::GpuOptions gpu_options = replay_gpu_options(o, files);
#if defined(__vita__)
    gpu_options.vita_free_ram_bytes = vita::kRendererFreeRamBytes;
#endif
    gpu_options.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
    std::unique_ptr<rhi::Backend> backend;
    if (o.renderer == host::Renderer::Gxm) {
        backend = rhi::create_gxm_renderer(window, gpu_options, err);   // the bank is checked before libgxm initializes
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
    ReplaySettings settings;
    settings.draw_counts = o.replay_draws;
    settings.describe = o.replay_describe;
#if defined(__vita__)
    settings.read_record = vita::read_frame_record_outside_heap;   // the file outside the 40 MiB heap (vita/record_file.h)
#endif
    const bool ok = replay_frames(*backend, files,
                                  [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); },
                                  replayed, err, settings);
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
