#include "gxm_sink.h"

#include <cstdio>
#include <cstring>

#include "targets.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kUniformAlignment = 16;
constexpr uint32_t kWhite2d = 1, kWhiteCube = 2;   // identities of the sink's own textures

// The sampler of a stage without a usable texture: what it samples is white everywhere.
gpu::Sampler white_sampler() {
    gpu::Sampler sampler{};
    sampler.address[0] = sampler.address[1] = sampler.address[2] = gpu::ADDRESS_CLAMP;
    return sampler;
}

uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }

// Adds the time from construction to destruction to a counter.
class Timed {
public:
    explicit Timed(uint64_t& total) : total_(total), start_(calls::now_us()) {}
    ~Timed() { total_ += calls::now_us() - start_; }

private:
    uint64_t& total_;
    uint64_t start_;
};

}  // namespace

const char* skip_name(Skip skip) {
    static const char* const kNames[] = {"no_shader", "no_target",   "no_programs", "points", "scissor",
                                         "no_vertices", "no_geometry", "scratch_full", "empty"};
    static_assert(sizeof kNames / sizeof kNames[0] == static_cast<int>(Skip::kCount), "a name a reason");
    return kNames[static_cast<int>(skip)];
}

void FrameStats::add(const FrameStats& other) {
    draws += other.draws;
    scenes += other.scenes;
    state_us += other.state_us;
    draw_us += other.draw_us;
    scene_us += other.scene_us;
    wait_us += other.wait_us;
    upload_us += other.upload_us;
    decode_us += other.decode_us;
    idle_us += other.idle_us;
    wall_us += other.wall_us;
}

GxmSink::GxmSink(const SinkConfig& config, const SinkServices& services)
    : config_(config),
      staging_(services.staging),
      bank_(services.bank),
      programs_(services.programs),
      completed_serial_(services.completed_serial),
      memory_(services.memory),
      resources_(services.memory, services.shaders, config.log, config.log_context),
      quads_(config.context, services.bank, services.programs, memory_, state_, bindings_),
      presenter_(config.display) {}

bool GxmSink::init(std::string& err) {
    if (!memory_.init(err) || !resources_.init(err)) return false;
    memory_.begin_frame(0);
    frame_start_us_ = calls::now_us();
    idle_at_start_ = config_.idle_us != nullptr ? config_.idle_us(config_.idle_context) : 0;
    return true;
}

void GxmSink::check(int result) {
    if (result < 0) ++stats_.errors;
}

bool GxmSink::skip(Skip reason) {
    ++stats_.skipped[static_cast<int>(reason)];
    return false;
}

// ---- resources ------------------------------------------------------------------------------------------------------

void GxmSink::create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* data) {
    Timed timed(current_frame_.upload_us);
    if (!resources_.create_texture(texture, desc, data) && resources_.waiting_can_help() && frame_ > 0) {
        // Memory released earlier may be free once the frames in flight are done.
        wait_for_frame(frame_ - 1);
        resources_.retire(completed_);
        resources_.release_texture(texture);
        resources_.create_texture(texture, desc, data);
    }
    if (desc.target && desc.format != gpu::FORMAT_BGRA8 && desc.format != gpu::FORMAT_DEPTH)
        stats_.gaps.add(Gap::kTargetFormat);
    if (data != nullptr) staging_.release(data);
}

void GxmSink::release_texture(gpu::Texture* texture) {
    const TextureEntry* entry = resources_.texture(texture);
    if (entry != nullptr && scenes_.open() && (entry == colour_ || entry == depth_)) end_scene();
    resources_.release_texture(texture);
}

void GxmSink::create_shader(gpu::Shader* shader, gpu::Stage, uint16_t) { resources_.create_shader(shader); }

void GxmSink::release_shader(gpu::Shader* shader) { resources_.release_shader(shader); }

void GxmSink::create_geometry(gpu::Geometry* geometry, const float* vertices, uint32_t stride, uint32_t vertex_count,
                              const uint32_t* indices, uint32_t index_count, void* block) {
    Timed timed(current_frame_.upload_us);
    resources_.create_geometry(geometry, vertices, stride, vertex_count, indices, index_count);
    staging_.release(block);
}

void GxmSink::release_geometry(gpu::Geometry* geometry) { resources_.release_geometry(geometry); }

// ---- scenes ---------------------------------------------------------------------------------------------------------

bool GxmSink::begin_scene(TextureEntry* colour, TextureEntry* depth) {
    Timed timed(current_frame_.scene_us);
    const TextureEntry* sized = colour != nullptr ? colour : depth;
    RenderTarget* target = calls::render_target(config_.render_targets, sized->width, sized->height, kScenesPerTarget);
    DepthSurface* surface = depth != nullptr ? &depth->depth_surface
                                             : resources_.dummy_depth(sized->width, sized->height, frame_);
    if (target == nullptr || surface == nullptr) {
        ++stats_.errors;
        return false;
    }
    const SceneStart start = scenes_.begin(colour != nullptr ? &colour->surface : nullptr,
                                           depth != nullptr ? &depth->surface : nullptr);
    calls::depth_surface_set(surface, start.load, start.store, start.background_depth, start.background_stencil);
    check(calls::begin_scene(config_.context, target, nullptr,
                             colour != nullptr ? &colour->colour_surface : nullptr, surface));
    state_.scene_began(config_.context);
    colour_ = colour;
    depth_ = depth;
    width_ = sized->width;
    height_ = sized->height;
    if (colour != nullptr) resources_.note_use(*colour, frame_);
    if (depth != nullptr) resources_.note_use(*depth, frame_);

    if (start.colour_quad || start.depth_quad || start.stencil_quad) {
        ClearValues values;
        values.colour = start.colour_quad;
        std::memcpy(values.rgba, start.rgba, sizeof values.rgba);
        values.depth = start.depth_quad;
        values.z = start.z;
        values.stencil = start.stencil_quad;
        values.s = start.s;
        quad_clear({0, 0, static_cast<float>(width_), static_cast<float>(height_)}, values);
    }
    return true;
}

bool GxmSink::ensure_scene(TextureEntry* colour, TextureEntry* depth) {
    if (scenes_.fits(colour != nullptr ? &colour->surface : nullptr, depth != nullptr ? &depth->surface : nullptr))
        return true;
    end_scene();
    return begin_scene(colour, depth);
}

void GxmSink::end_scene() {
    if (!scenes_.open()) return;
    Timed timed(current_frame_.scene_us);
    check(calls::end_scene(config_.context, nullptr, nullptr));
    scenes_.end();
    colour_ = depth_ = nullptr;
}

void GxmSink::materialise(TextureEntry& target) {
    if (target.kind != TextureEntry::Kind::Colour || !target.surface.pending_colour) return;
    end_scene();
    begin_scene(&target, nullptr);
}

void GxmSink::quad_clear(const QuadRect& rect, const ClearValues& values) {
    if (!quads_.clear(width_, height_, rect, values, depth_ != nullptr, stats_.gaps)) ++stats_.errors;
}

void GxmSink::clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, uint32_t count) {
    TextureEntry* entry = resources_.texture(target);
    if (entry == nullptr || entry->kind != TextureEntry::Kind::Colour) {
        ++stats_.errors;
        return;
    }
    ClearValues values;
    values.colour = true;
    std::memcpy(values.rgba, rgba, sizeof values.rgba);

    if (rects == nullptr) {
        if (!scenes_.clear_colour(&entry->surface, rgba)) return;   // drawn when a scene of the target begins
        Timed timed(current_frame_.scene_us);
        quad_clear({0, 0, static_cast<float>(width_), static_cast<float>(height_)}, values);
        return;
    }
    if (!(scenes_.open() && colour_ == entry)) {
        end_scene();
        if (!begin_scene(entry, nullptr)) return;
    }
    Timed timed(current_frame_.scene_us);
    for (uint32_t i = 0; i < count; ++i) {
        const long left = rects[i].left > 0 ? rects[i].left : 0;
        const long top = rects[i].top > 0 ? rects[i].top : 0;
        const long right = rects[i].right < static_cast<long>(width_) ? rects[i].right : static_cast<long>(width_);
        const long bottom = rects[i].bottom < static_cast<long>(height_) ? rects[i].bottom : static_cast<long>(height_);
        if (right > left && bottom > top)
            quad_clear({static_cast<float>(left), static_cast<float>(top), static_cast<float>(right),
                        static_cast<float>(bottom)},
                       values);
    }
}

void GxmSink::clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) {
    TextureEntry* entry = resources_.texture(target);
    if (entry == nullptr || entry->kind != TextureEntry::Kind::Depth) {
        ++stats_.errors;
        return;
    }
    if (!depth && !stencil) return;
    if (!scenes_.clear_depth(&entry->surface, depth, stencil, z, s)) return;
    Timed timed(current_frame_.scene_us);
    ClearValues values;
    values.depth = depth;
    values.z = z;
    values.stencil = stencil;
    values.s = s;
    quad_clear({0, 0, static_cast<float>(width_), static_cast<float>(height_)}, values);
}

void GxmSink::copy(gpu::Texture* to, gpu::Texture* from) {
    TextureEntry* into = resources_.texture(to);
    TextureEntry* source = resources_.texture(from);
    if (into == nullptr || into->kind != TextureEntry::Kind::Colour || source == nullptr || source == into ||
        (source->kind != TextureEntry::Kind::Colour && source->kind != TextureEntry::Kind::Sampled)) {
        ++stats_.errors;
        return;
    }
    materialise(*source);
    const uint32_t width = smaller(into->width, source->width), height = smaller(into->height, source->height);
    if (width == into->width && height == into->height) into->surface.pending_colour = false;   // overwritten
    if (!(scenes_.open() && colour_ == into)) {
        end_scene();
        if (!begin_scene(into, nullptr)) return;
    }
    Timed timed(current_frame_.scene_us);
    BlitSource blit;
    blit.words = &source->words;
    blit.identity = source->identity;
    blit.facts = source->facts;
    const QuadRect rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
    const QuadRect uv{0, 0, static_cast<float>(width) / static_cast<float>(source->width),
                      static_cast<float>(height) / static_cast<float>(source->height)};
    if (!quads_.blit(width_, height_, rect, uv, blit, depth_ != nullptr, stats_.gaps)) ++stats_.errors;
    resources_.note_use(*source, frame_);
}

bool GxmSink::read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) {
    TextureEntry* entry = resources_.texture(texture);
    if (entry == nullptr || entry->kind != TextureEntry::Kind::Colour) return false;
    materialise(*entry);
    end_scene();
    {
        Timed timed(current_frame_.wait_us);
        calls::finish(config_.context);
    }
    jet2gxm::read_colour(entry->target->colour, entry->target->memory.data, pixels);
    width = entry->width;
    height = entry->height;
    return true;
}

// ---- draws ----------------------------------------------------------------------------------------------------------

bool GxmSink::resolve_stream(const SinkDraw& draw, Stream& out) {
    if (draw.geometry != nullptr) {
        const GeometryEntry* entry = resources_.geometry(draw.geometry);
        if (entry == nullptr || entry->kept == nullptr) return skip(Skip::kNoGeometry);
        jet2gxm::KeptGeometry& kept = *entry->kept;
        out.vertices = kept.vertices();
        out.indices = kept.indices();
        out.index_count = kept.plan.index_count;
        out.stride = kept.plan.stride;
        out.index32 = !kept.plan.index16;
        resources_.note_use(kept, frame_);
    } else {
        out.vertices = draw.vertices;
        out.indices = draw.indices;
        out.index_count = draw.index_count;
        out.stride = draw.stride;
        out.index32 = draw.index32;
    }
    if (out.indices == nullptr || out.index_count == 0) return skip(Skip::kEmpty);
    // The recorder expands the strips it streams; kept strips are expanded here.
    if (draw.state->topology == gpu::TOPOLOGY_LINE_STRIP) return expand_strip(out);
    return true;
}

bool GxmSink::expand_strip(Stream& stream) {
    if (stream.index_count < 2) return skip(Skip::kEmpty);
    const uint32_t lines = stream.index_count - 1, size = stream.index32 ? 4 : 2;
    uint8_t* out = memory_.allocate(lines * 2 * size, 4);
    if (out == nullptr) return skip(Skip::kScratchFull);
    const auto* from = static_cast<const uint8_t*>(stream.indices);
    for (uint32_t i = 0; i < lines; ++i) std::memcpy(out + i * 2 * size, from + i * size, 2 * size);
    stream.indices = out;
    stream.index_count = lines * 2;
    return true;
}

const void* GxmSink::uniforms(const uint8_t* constants, uint32_t bytes, uint32_t wanted) {
    if (constants != nullptr && bytes >= wanted) return constants;
    uint8_t* block = memory_.allocate(wanted, kUniformAlignment);
    if (block == nullptr) return nullptr;
    const uint32_t copied = constants != nullptr ? bytes : 0;
    if (copied != 0) std::memcpy(block, constants, copied);
    std::memset(block + copied, 0, wanted - copied);
    ++stats_.padded_uniforms;
    return block;
}

void GxmSink::bind_textures(const SinkDraw& draw, const DrawPrograms& programs, TextureEntry* const (&textures)[4]) {
    static const gpu::Sampler kWhite = white_sampler();
    for (uint32_t unit = 0; unit < Bindings::kUnits; ++unit) {
        if (!(programs.samplers >> unit & 1)) continue;
        const bool cube = programs.cubes >> unit & 1;
        TextureEntry* texture = textures[unit];
        if (texture != nullptr && texture->kind == TextureEntry::Kind::Depth) {
            stats_.gaps.add(Gap::kSampleDepth);
            texture = nullptr;
        }
        if (texture != nullptr && (texture->kind == TextureEntry::Kind::Failed || texture->facts.cube != cube))
            texture = nullptr;
        if (texture == nullptr) {
            bindings_.texture(config_.context, unit, cube ? kWhiteCube : kWhite2d,
                              cube ? memory_.white_cube() : memory_.white_2d(), {1, cube, false, false}, kWhite,
                              stats_.gaps);
            continue;
        }
        bindings_.texture(config_.context, unit, texture->identity, texture->words, texture->facts,
                          *draw.samplers[unit], stats_.gaps);
        resources_.note_use(*texture, frame_);
    }
}

bool GxmSink::submit(const SinkDraw& draw, bool timed) {
    TextureEntry* colour = resources_.texture(draw.colour);
    TextureEntry* depth = resources_.texture(draw.depth);
    if (depth != nullptr && depth->kind != TextureEntry::Kind::Depth) depth = nullptr;
    if (colour != nullptr && colour->kind != TextureEntry::Kind::Colour) return skip(Skip::kNoTarget);
    if ((draw.colour != nullptr && colour == nullptr) || (colour == nullptr && depth == nullptr))
        return skip(Skip::kNoTarget);
    // A depth buffer smaller than the colour buffer cannot cover its tiles.
    if (colour != nullptr && depth != nullptr && (depth->width < colour->width || depth->height < colour->height)) {
        stats_.gaps.add(Gap::kSmallDepth);
        depth = nullptr;
    }

    const ShaderRef* vertex = resources_.shader(draw.vertex_shader);
    const ShaderRef* pixel = resources_.shader(draw.pixel_shader);
    if (vertex == nullptr || pixel == nullptr || vertex->full < 0 || pixel->full < 0) return skip(Skip::kNoShader);
    const uint32_t primitive = primitive_of(draw.state->topology);
    if (primitive == kNoPrimitive) {
        stats_.gaps.add(Gap::kPointList);
        return skip(Skip::kPoints);
    }
    Stream stream;
    if (!resolve_stream(draw, stream)) return false;
    if (stream.vertices == nullptr && vertex->mask != 0) return skip(Skip::kNoVertices);

    TextureEntry* textures[Bindings::kUnits];
    for (uint32_t unit = 0; unit < Bindings::kUnits; ++unit) {
        textures[unit] = resources_.texture(draw.textures[unit]);
        if (textures[unit] != nullptr) materialise(*textures[unit]);
    }
    if (!ensure_scene(colour, depth)) return skip(Skip::kNoTarget);
    GxmContext* context = config_.context;
    if (!state_.set_scissor(context, *draw.scissor, width_, height_, stats_.gaps)) return skip(Skip::kScissor);

    DrawSetup setup;
    setup.vertex = vertex;
    setup.pixel = pixel;
    setup.state = draw.state;
    setup.target = colour != nullptr ? colour->format : gpu::FORMAT_BGRA8;
    setup.stride = static_cast<uint16_t>(stream.stride);
    setup.index32 = stream.index32;
    setup.without_blur = blur_is_off(bank_, *pixel, draw.pixel_constants, draw.pixel_constant_bytes);
    DrawPrograms programs;
    if (!programs_.programs_for(setup, &programs)) return skip(Skip::kNoPrograms);

    const void* vertex_uniforms = nullptr;
    const void* pixel_uniforms = nullptr;
    if (programs.vertex_buffer_bytes != 0) {
        vertex_uniforms = uniforms(draw.vertex_constants, draw.vertex_constant_bytes, programs.vertex_buffer_bytes);
        if (vertex_uniforms == nullptr) return skip(Skip::kScratchFull);
    }
    if (programs.pixel_buffer_bytes != 0) {
        pixel_uniforms = uniforms(draw.pixel_constants, draw.pixel_constant_bytes, programs.pixel_buffer_bytes);
        if (pixel_uniforms == nullptr) return skip(Skip::kScratchFull);
    }

    state_.apply(context, *draw.state, depth != nullptr, draw.stencil_ref, stats_.gaps);
    state_.set_viewport(context, draw.viewport);
    bindings_.programs(context, programs.vertex, programs.fragment);
    if (stream.vertices != nullptr) bindings_.stream(context, stream.vertices);
    if (vertex_uniforms != nullptr) bindings_.vertex_uniforms(context, vertex_uniforms);
    if (pixel_uniforms != nullptr) bindings_.fragment_uniforms(context, pixel_uniforms);
    bind_textures(draw, programs, textures);

    const uint64_t before = timed ? calls::now_us() : 0;
    check(calls::draw(context, primitive, stream.index32 ? value::kIndexU32 : value::kIndexU16, stream.indices,
                      stream.index_count));
    if (timed) current_frame_.draw_us += calls::now_us() - before;
    ++current_frame_.draws;
    return true;
}

void GxmSink::draw(const SinkDraw& draw) {
    if (draw_records_++ % kTimedDraw != 0) {
        submit(draw, false);
        return;
    }
    ++timed_records_;
    const uint64_t start = calls::now_us();
    const uint64_t scenes_before = current_frame_.scene_us, draws_before = current_frame_.draw_us;
    submit(draw, true);
    // What is left after the scene changes and the draw call itself is this thread's own work on the draw.
    const uint64_t other = (current_frame_.scene_us - scenes_before) + (current_frame_.draw_us - draws_before);
    const uint64_t total = calls::now_us() - start;
    current_frame_.state_us += total > other ? total - other : 0;
}

// ---- frames ---------------------------------------------------------------------------------------------------------

void GxmSink::end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) {
    TextureEntry* picture = resources_.texture(back);
    if (picture != nullptr && picture->kind != TextureEntry::Kind::Colour) picture = nullptr;
    if (picture != nullptr) materialise(*picture);
    end_scene();

    Timed timed(current_frame_.scene_us);
    GxmContext* context = config_.context;
    const DisplayBuffer& display = presenter_.drawing();
    RenderTarget* target = calls::render_target(config_.render_targets, kDisplayWidth, kDisplayHeight, 1);
    DepthSurface* depth = resources_.dummy_depth(kDisplayWidth, kDisplayHeight, frame);
    if (target == nullptr || depth == nullptr) {
        ++stats_.errors;
        return;
    }
    calls::depth_surface_set(depth, false, false, 0.0f, 0);
    check(calls::begin_scene(context, target, display.sync, display.surface, depth));
    state_.scene_began(context);

    const PictureRect rect = picture_rect(width, height);
    if (!rect.covers_display) {
        ClearValues black;
        black.colour = true;
        black.rgba[3] = 1.0f;
        if (!quads_.clear(kDisplayWidth, kDisplayHeight, {0, 0, kDisplayWidth, kDisplayHeight}, black, false,
                          stats_.gaps))
            ++stats_.errors;
    }
    if (picture != nullptr) {
        BlitSource blit;
        blit.words = &picture->words;
        blit.identity = picture->identity;
        blit.facts = picture->facts;
        // Scaled, and so filtered, only when the picture is not shown at its own size (gpu_vulkan.cpp EndFrame).
        blit.linear = rect.x1 - rect.x0 != static_cast<float>(picture->width) ||
                      rect.y1 - rect.y0 != static_cast<float>(picture->height);
        if (!quads_.blit(kDisplayWidth, kDisplayHeight, {rect.x0, rect.y0, rect.x1, rect.y1}, {0, 0, 1, 1}, blit,
                         false, stats_.gaps))
            ++stats_.errors;
        resources_.note_use(*picture, frame);
    }

    const uint32_t word = frame % kNotificationWords;
    const Notification done{config_.notification_words + word, frame + 1};
    check(calls::end_scene(context, nullptr, &done));
    ended_[word] = frame;
    check(calls::pad_heartbeat(display.surface, display.sync));   // lets Razor find the frame's end
    presenter_.mark_drawn();
    current_frame_.scenes = scenes_.take_count() + 1;
}

void GxmSink::publish_completed() {
    for (uint32_t frame = next_to_publish_; frame != frame_ + 1; ++frame) {
        const uint32_t word = frame % kNotificationWords;
        if (ended_[word] != frame || config_.notification_words[word] != frame + 1) continue;
        completed_ = frame;
        next_to_publish_ = frame + 1;
        completed_serial_.store(completed_, std::memory_order_release);
    }
}

void GxmSink::wait_for_frame(uint32_t frame) {
    const uint32_t word = frame % kNotificationWords;
    // A word holds the value of one frame, so waiting for it cannot miss: frame + kNotificationWords, which would
    // overwrite it, is not submitted before this thread has waited.
    if (ended_[word] == frame && config_.notification_words[word] != frame + 1) {
        Timed timed(current_frame_.wait_us);
        const Notification done{config_.notification_words + word, frame + 1};
        check(calls::notification_wait(&done));
    }
    publish_completed();
}

void GxmSink::present(uint32_t frame) {
    {
        Timed timed(current_frame_.wait_us);
        if (!presenter_.show()) ++stats_.errors;
    }
    // Two frames in flight: the producer's three slots and this thread's scratch rotate on this.
    if (frame >= 2) wait_for_frame(frame - 2);
    publish_completed();
    resources_.retire(completed_);

    close_frame();
    frame_ = frame + 1;
    memory_.begin_frame(frame_);
    if (frame % kLogFrames == kLogFrames - 1) report(frame);
}

void GxmSink::close_frame() {
    FrameStats& f = current_frame_;
    if (timed_records_ != 0) {
        f.state_us = f.state_us * draw_records_ / timed_records_;
        f.draw_us = f.draw_us * draw_records_ / timed_records_;
    }
    draw_records_ = timed_records_ = 0;

    const uint64_t now = calls::now_us();
    const uint64_t idle = config_.idle_us != nullptr ? config_.idle_us(config_.idle_context) : 0;
    f.wall_us = now - frame_start_us_;
    f.idle_us = idle - idle_at_start_;
    frame_start_us_ = now;
    idle_at_start_ = idle;
    const uint64_t accounted = f.total_us() + f.idle_us;
    f.decode_us = f.wall_us > accounted ? f.wall_us - accounted : 0;

    window_.add(f);
    last_frame_ = f;
    f = FrameStats{};
}

void GxmSink::set_vsync(bool on) { presenter_.set_vsync(on); }

void GxmSink::shutdown() {
    end_scene();
    calls::finish(config_.context);
    publish_completed();   // every submitted frame is done now
}

void GxmSink::report(uint32_t frame) {
    const FrameStats w = window_;
    window_ = FrameStats{};
    if (config_.log == nullptr) return;
    // Means of the frames since the last line.
    const auto mean = [](uint64_t sum) { return static_cast<unsigned>(sum / kLogFrames); };
    char text[640];
    int at = std::snprintf(text, sizeof text,
                           "gxm: frame %u: per frame: %u scenes, %u draws; cpu1 us: decode %u, state %u, draw %u, "
                           "scene %u, wait %u, upload %u, idle %u, wall %u; padded %u, errors %u",
                           frame, mean(w.scenes), mean(w.draws), mean(w.decode_us), mean(w.state_us), mean(w.draw_us),
                           mean(w.scene_us), mean(w.wait_us), mean(w.upload_us), mean(w.idle_us), mean(w.wall_us),
                           stats_.padded_uniforms, stats_.errors);
    for (int i = 0; i < static_cast<int>(Skip::kCount) && at < static_cast<int>(sizeof text); ++i)
        if (stats_.skipped[i] != 0)
            at += std::snprintf(text + at, sizeof text - at, ", skipped %s %u", skip_name(static_cast<Skip>(i)),
                                stats_.skipped[i]);
    for (int i = 0; i < static_cast<int>(Gap::kCount) && at < static_cast<int>(sizeof text); ++i)
        if (stats_.gaps.count[i] != 0)
            at += std::snprintf(text + at, sizeof text - at, ", gap %s %u", gap_name(static_cast<Gap>(i)),
                                stats_.gaps.count[i]);
    config_.log(config_.log_context, text);
}

}  // namespace jet2::gxm
