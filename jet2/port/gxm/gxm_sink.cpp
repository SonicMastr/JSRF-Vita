#include "gxm_sink.h"

#include "shot.h"

#include <cstdio>
#include <cstring>
#include <cstddef>
#include <utility>

#include "msaa.h"
#include "objects.h"
#include "targets.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kWhite2d = 1, kWhiteCube = 2;   // identities of the sink's own textures
constexpr uint32_t kDisplayIdentity = 4;           // 4 to 6: the display buffers as textures

// Whether a picture shown at width x height is the display buffer pixel for pixel.
bool one_to_one(const TextureEntry& picture, uint32_t width, uint32_t height) {
    return picture.format == gpu::FORMAT_BGRA8 && picture.width == kDisplayWidth && picture.height == kDisplayHeight &&
           width == kDisplayWidth && height == kDisplayHeight;
}

// The sampler of a stage without a usable texture: what it samples is white everywhere.
gpu::Sampler white_sampler() {
    gpu::Sampler sampler{};
    sampler.address[0] = sampler.address[1] = sampler.address[2] = gpu::ADDRESS_CLAMP;
    return sampler;
}

uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }

// A draw takes a kept mesh's counts and addresses from the line of its gpu::Geometry that it reads anyway
// (geometry.h GeometryWords). On the Vita (32-bit pointers) what a draw reads of the handle is in its first line.
static_assert(sizeof(void*) != 4 || offsetof(gpu::Geometry, broken) < 32, "");

ProgramsKey programs_key(const SinkDraw& draw, const DrawSetup& setup) {
    ProgramsKey key;
    key.vertex = draw.vertex_shader;
    key.pixel = draw.pixel_shader;
    key.layout = setup.layout;
    key.form = setup.stride | uint32_t{setup.index32} << 16 | uint32_t{setup.without_blur} << 17 |
               uint32_t{setup.without_test} << 18 | uint32_t{setup.without_scale} << 19 |
               static_cast<uint32_t>(setup.target) << 20 | uint32_t{setup.multisampled} << 31;
    static_assert(sizeof key.state == sizeof(gpu::State), "");
    std::memcpy(key.state, setup.state, sizeof key.state);
    return key;
}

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
    blur_draws += other.blur_draws;
    noblur_draws += other.noblur_draws;
    noscale_draws += other.noscale_draws;
    indices += other.indices;
    copies += other.copies;
    reads += other.reads;
    state_us += other.state_us;
    draw_us += other.draw_us;
    scene_us += other.scene_us;
    wait_us += other.wait_us;
    queue_us += other.queue_us;
    upload_us += other.upload_us;
    decode_us += other.decode_us;
    idle_us += other.idle_us;
    wall_us += other.wall_us;
}

GxmSink::GxmSink(const SinkConfig& config, const SinkServices& services)
    : config_(config),
      staging_(services.staging),
      worker_(services.worker),
      programs_(services.programs),
      progress_(services.progress),
      memory_(services.memory),
      textures_(config.log, config.log_context),
      spare_depth_(services.memory),
      quads_(config.context, services.bank, services.programs, memory_, state_, bindings_),
      presenter_(config.display) {
    times_ = services.times;
}

bool GxmSink::init(std::string& err) {
    if (!memory_.init(err) || spare_depth_.get(kDisplayWidth, kDisplayHeight, err) == nullptr) return false;
    msaa_possible_ = jet2gxm::msaa_possible();
    msaa_frame_ = msaa_possible_ && jet2gxm::msaa_wanted();
    if (!make_render_targets()) {
        err = "gxm: cannot make the render targets of the screen and of a boost";
        return false;
    }
    for (uint32_t i = 0; i < kDisplayBuffers; ++i)
        if (!calls::texture_init_display(&display_words_[i], config_.display[i].pixels, kDisplayWidth,
                                         kDisplayHeight)) {
            err = "gxm: cannot make a texture of a display buffer";
            return false;
        }
    memory_.begin_frame(0);
    frame_start_us_ = calls::now_us();
    return true;
}

// Making a render target is slow (Graphics Internals Guide line 479: at start-up, not in a frame), so those a stage needs
// are made here: the screen's, and the two of a boost, which come with its first frame. The sizes are Jet2's (device.cpp,
// HostSizeOf) for the game's 512x512 picture of the scene and its 128x128 ghost, 640x480 being 960x544. Any other size is
// made when it is first drawn into.
bool GxmSink::make_render_targets() {
    static constexpr struct { uint32_t width, height; } kSizes[] = {
        {kDisplayWidth, kDisplayHeight},
        {512 * kDisplayWidth / 640, 512 * kDisplayHeight / 480},
        {128 * kDisplayWidth / 640, 128 * kDisplayHeight / 480}};
    for (const bool multisampled : {false, true}) {
        for (const auto& size : kSizes) {
            // A 2x target only where a scene can take it: they cost driver memory and time to make.
            if (multisampled && !(msaa_possible_ && jet2gxm::msaa_size(size.width, size.height))) continue;
            const uint64_t start = calls::now_us();
            if (calls::render_target(config_.render_targets, size.width, size.height, kScenesPerTarget,
                                     multisampled) == nullptr)
                return false;
            if (config_.log == nullptr) continue;
            char line[96];
            std::snprintf(line, sizeof line, "gxm: render target %ux%u%s made in %.1f ms", unsigned(size.width),
                          unsigned(size.height), multisampled ? " (2x msaa)" : "",
                          double(calls::now_us() - start) / 1000);
            config_.log(config_.log_context, line);
        }
    }
    return true;
}

// The settings menu's resolutions and render scales, each with the two pictures of a boost, are more sizes than the cache
// holds. When it is full the GPU finishes, all of them go, and those still in use are made again as they are drawn into.
RenderTarget* GxmSink::target_of(uint32_t width, uint32_t height, bool multisampled) {
    RenderTarget* target = calls::render_target(config_.render_targets, width, height, kScenesPerTarget, multisampled);
    if (target != nullptr) return target;
    calls::finish(config_.context);
    calls::destroy_render_targets(config_.render_targets);
    return calls::render_target(config_.render_targets, width, height, kScenesPerTarget, multisampled);
}

void GxmSink::scale_for(ColourSurface* surface, bool multisampled) {
    // Asked first, so that a run without the switch makes no call at all.
    if (calls::colour_surface_downscale(surface) != multisampled)
        calls::colour_surface_set_downscale(surface, multisampled);
}

void GxmSink::check(int result) {
    if (result < 0) ++stats_.errors;
}

bool GxmSink::skip(Skip reason) {
    ++stats_.skipped[static_cast<int>(reason)];
    return false;
}

// ---- resources ------------------------------------------------------------------------------------------------------

void GxmSink::create_texture(gpu::Texture* texture, const gpu::TextureDesc&, void* data) {
    Timed timed(current_frame_.upload_us);
    textures_.create(*texture);
    worker_.convert_texture(*texture, data, staging_);   // releases the staging block
}

void GxmSink::release_texture(gpu::Texture* texture) {
    const TextureEntry* entry = TextureRecords::of(texture);
    if (entry == nullptr) return;
    if (scenes_.open() && (entry == colour_ || entry == depth_)) end_scene();
    // A later texture may get the same entry's address: forget what is remembered of this one.
    if (entry == picture_) {
        picture_ = nullptr;
        home_ = -1;
    }
    if (entry == frame_start_picture_) {
        frame_start_picture_ = nullptr;
        frame_start_home_ = -1;
    }
    textures_.release(*texture);
}

// The draw reads gpu::Shader::ref, which is set before the record and never changes.
void GxmSink::create_shader(gpu::Shader*, gpu::Stage, uint16_t) {}
// A later shader may get the same address: the programs remembered for this one are forgotten.
void GxmSink::release_shader(gpu::Shader*) { key_ = ProgramsKey(); }

void GxmSink::create_geometry(gpu::Geometry* geometry, const float*, uint32_t, uint32_t, const uint32_t*, uint32_t,
                              void* block) {
    Timed timed(current_frame_.upload_us);
    worker_.write_geometry(*geometry, block, staging_);
}

// Its memory is the device's, freed after the frames that read it: the object is whole until this returns (objects.h).
void GxmSink::release_geometry(gpu::Geometry*) {}

void GxmSink::wait_converted(TextureEntry& entry) {
    if (entry.kind != TextureEntry::Kind::Sampled || entry.converted) return;
    Timed timed(current_frame_.wait_us);
    worker_.wait(entry.texture->stored->converted);
    entry.converted = true;
}

// ---- scenes ---------------------------------------------------------------------------------------------------------

bool GxmSink::begin_scene(TextureEntry* colour, TextureEntry* depth) {
    Timed timed(current_frame_.scene_us);
    const TextureEntry* sized = colour != nullptr ? colour : depth;
    const bool multisampled =
        msaa_frame_ &&
        jet2gxm::scene_multisampled(colour != nullptr, depth != nullptr, sized->width, sized->height) &&
        depth->has_msaa_depth;
    RenderTarget* target = target_of(sized->width, sized->height, multisampled);
    std::string error;
    DepthSurface* surface = depth == nullptr ? spare_depth_.get(sized->width, sized->height, error)
                            : multisampled   ? &depth->msaa_depth_surface
                                             : &depth->depth_surface;
    if (target == nullptr || surface == nullptr) {
        ++stats_.errors;
        return false;
    }
    const SceneStart start = scenes_.begin(colour != nullptr ? &colour->surface : nullptr,
                                           depth != nullptr ? &depth->surface : nullptr, multisampled);
    const bool picture = colour != nullptr && colour == picture_;
    // The frame draws the picture straight into the display buffer only when its first scene clears it whole: the
    // buffer still holds the picture of three frames ago (the display buffers rotate).
    if (picture && !picture_used_) {
        picture_used_ = true;
        in_place_ = start.colour_quad;
    }
    const bool to_display = picture && in_place_;
    calls::depth_surface_set(surface, start.load, start.store, start.background_depth, start.background_stencil);
    // The display buffer's sync object makes the GPU wait until the display has let the buffer go (Graphics Internals
    // Guide line 2162). The programs made for the target draw into the display buffer too: a surface's format orders
    // the colour bytes as the tiles are written to memory and read back (lines 192 and 518), so blending sees the same
    // channels.
    ColourSurface* drawn_into = to_display        ? presenter_.drawing().surface
                                : colour != nullptr ? &colour->colour_surface
                                                    : nullptr;
    if (drawn_into != nullptr) scale_for(drawn_into, multisampled);
    check(calls::begin_scene(config_.context, target, to_display ? presenter_.drawing().sync : nullptr, drawn_into,
                             surface));
    state_.scene_began(config_.context);
    quads_.scene_began(multisampled);
    multisampled_ = multisampled;
    if (census_frame_) census_.scene_began(sized->width, sized->height);
    scene_info_ = SceneInfo{};
    scene_info_.width = static_cast<uint16_t>(sized->width);
    scene_info_.height = static_cast<uint16_t>(sized->height);
    scene_info_.colour = colour != nullptr;
    scene_info_.colour_format = colour != nullptr ? static_cast<uint8_t>(colour->format) : 0;
    scene_info_.depth = depth != nullptr;
    scene_info_.depth_load = start.load;
    scene_info_.depth_store = start.store;
    scene_info_.colour_clear = start.colour_quad;
    scene_info_.depth_clear = start.depth_quad || start.stencil_quad;
    scene_info_.display = to_display;
    scene_info_.multisampled = multisampled;
    colour_ = colour;
    depth_ = depth;
    width_ = sized->width;
    height_ = sized->height;

    if (picture) {
        const int32_t drawn = to_display ? static_cast<int32_t>(presenter_.drawing_index()) : -1;
        // The pixels are in a display buffer other than the one drawn: they come first, unless the scene clears.
        if (home_ >= 0 && home_ != drawn && !start.colour_quad) blit_whole(view_of(*colour));
        home_ = drawn;
    }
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

void GxmSink::end_scene(const Notification* own_fragment) {
    if (!scenes_.open()) return;
    Timed timed(current_frame_.scene_us);
    finish_scene(own_fragment);
    scenes_.end();
    colour_ = depth_ = nullptr;
}

GxmSink::PictureView GxmSink::view_of(const TextureEntry& entry) const {
    if (&entry == picture_ && home_ >= 0)
        return {&display_words_[home_], kDisplayIdentity + static_cast<uint32_t>(home_), entry.facts};
    return {&entry.words, entry.identity, entry.facts};
}

void GxmSink::blit_whole(const PictureView& view) {
    BlitSource blit;
    blit.words = view.words;
    blit.identity = view.identity;
    blit.facts = view.facts;
    if (!quads_.blit(width_, height_, {0, 0, static_cast<float>(width_), static_cast<float>(height_)}, {0, 0, 1, 1},
                     blit, depth_ != nullptr, stats_.gaps))
        ++stats_.errors;
}

void GxmSink::return_to_memory() {
    if (picture_ == nullptr || home_ < 0) return;
    end_scene();
    picture_used_ = true;   // a scene of its own memory, not of the display buffer
    in_place_ = false;
    if (begin_scene(picture_, nullptr)) end_scene();
}

void GxmSink::finish_scene(const Notification* own_fragment) {
    Notification vertex{}, fragment{};
    if (times_ != nullptr && times_->prepare(vertex, fragment, own_fragment)) {
        check(calls::end_scene(config_.context, &vertex, &fragment));
        times_->submitted(scene_info_, scene_place_++);
        return;
    }
    check(calls::end_scene(config_.context, nullptr, own_fragment));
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
    TextureEntry* entry = TextureRecords::of(target);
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
    TextureEntry* entry = TextureRecords::of(target);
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
    TextureEntry* into = TextureRecords::of(to);
    TextureEntry* source = TextureRecords::of(from);
    if (into == nullptr || into->kind != TextureEntry::Kind::Colour || source == nullptr || source == into ||
        (source->kind != TextureEntry::Kind::Colour && source->kind != TextureEntry::Kind::Sampled)) {
        ++stats_.errors;
        return;
    }
    ++current_frame_.copies;
    materialise(*source);
    wait_converted(*source);
    const uint32_t width = smaller(into->width, source->width), height = smaller(into->height, source->height);
    if (width == into->width && height == into->height) into->surface.pending_colour = false;   // overwritten
    if (!(scenes_.open() && colour_ == into)) {
        end_scene();
        if (!begin_scene(into, nullptr)) return;
    }
    Timed timed(current_frame_.scene_us);
    const PictureView view = view_of(*source);
    BlitSource blit;
    blit.words = view.words;
    blit.identity = view.identity;
    blit.facts = view.facts;
    const QuadRect rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
    const QuadRect uv{0, 0, static_cast<float>(width) / static_cast<float>(source->width),
                      static_cast<float>(height) / static_cast<float>(source->height)};
    if (!quads_.blit(width_, height_, rect, uv, blit, depth_ != nullptr, stats_.gaps)) ++stats_.errors;
}

bool GxmSink::read(gpu::Texture* texture, std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) {
    TextureEntry* entry = TextureRecords::of(texture);
    if (entry == nullptr || entry->kind != TextureEntry::Kind::Colour) return false;
    ++current_frame_.reads;
    materialise(*entry);
    end_scene();
    {
        Timed timed(current_frame_.wait_us);
        calls::finish(config_.context);
    }
    if (entry == picture_ && home_ >= 0) {
        // Display buffers hold red, green, blue, alpha; Read gives blue, green, red, alpha (gpu.h). Copied whole and
        // swapped afterwards: the buffer is video memory, which the CPU is not to read a byte at a time.
        const auto* from = static_cast<const uint8_t*>(config_.display[home_].pixels);
        pixels.assign(from, from + size_t(kDisplayWidth) * kDisplayHeight * 4);
        for (size_t at = 0; at < pixels.size(); at += 4) std::swap(pixels[at], pixels[at + 2]);
    } else {
        jet2gxm::read_colour(entry->texture->target->colour, entry->texture->target->memory.data, pixels);
    }
    width = entry->width;
    height = entry->height;
    return true;
}

// ---- draws ----------------------------------------------------------------------------------------------------------

bool GxmSink::resolve_stream(const SinkDraw& draw, Stream& out) {
    if (draw.geometry != nullptr) {
        gpu::Geometry& geometry = *draw.geometry;
        if (!geometry.ready.load(std::memory_order_acquire)) worker_.wait(geometry.ready);
        if (geometry.broken.load(std::memory_order_relaxed)) return skip(Skip::kNoGeometry);
        const jet2gxm::GeometryWords kept = geometry.draw;
        out.vertices = kept.vertices;
        out.vertex_count = kept.vertex_count;
        out.indices = kept.indices;
        out.index_count = kept.index_count;
        out.stride = kept.stride;
        out.layout = kept.layout;
        out.index32 = kept.index32;
    } else {
        out.vertices = draw.vertices;
        out.vertex_count = draw.vertex_count;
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
        if (texture != nullptr) wait_converted(*texture);
        if (texture == nullptr) {
            bindings_.texture(config_.context, unit, cube ? kWhiteCube : kWhite2d,
                              cube ? memory_.white_cube() : memory_.white_2d(), {1, cube, false, false}, kWhite,
                              stats_.gaps);
            continue;
        }
        const PictureView view = view_of(*texture);
        bindings_.texture(config_.context, unit, view.identity, *view.words, view.facts, *draw.samplers[unit],
                          stats_.gaps);
    }
}

bool GxmSink::find_programs(const SinkDraw& draw, const DrawSetup& setup, const DrawPrograms*& programs,
                            bool& colour_off, bool& same) {
    // The second drawing of the frame compare takes other programs from the same shaders: it keeps nothing.
    if (reference_programs_) {
        if (!programs_.programs_for(setup, &programs_of_reference_)) return skip(Skip::kNoPrograms);
        count_reference_draw(setup, programs_of_reference_, draw);
        programs = &programs_of_reference_;
        colour_off = colour_unused(*setup.state) && !programs_of_reference_.fragment_discards_or_writes_depth;
        same = false;
        return true;
    }
    const ProgramsKey key = programs_key(draw, setup);
    same = key == key_;
    // Made of what the last draw's were: the cache is not asked, which would build the fragment patch and its key.
    if (same) {
        ++programs_kept_;
    } else {
        // writes programs_of_key_ only when it succeeds
        if (!programs_.programs_for(setup, &programs_of_key_)) return skip(Skip::kNoPrograms);
        key_ = key;
        colour_off_of_key_ = colour_unused(*setup.state) && !programs_of_key_.fragment_discards_or_writes_depth;
    }
    programs = &programs_of_key_;
    colour_off = colour_off_of_key_;
    return true;
}

bool GxmSink::submit(const SinkDraw& draw, bool timed) {
    TextureEntry* colour = TextureRecords::of(draw.colour);
    TextureEntry* depth = TextureRecords::of(draw.depth);
    if (depth != nullptr && depth->kind != TextureEntry::Kind::Depth) depth = nullptr;
    if (colour != nullptr && colour->kind != TextureEntry::Kind::Colour) return skip(Skip::kNoTarget);
    if ((draw.colour != nullptr && colour == nullptr) || (colour == nullptr && depth == nullptr))
        return skip(Skip::kNoTarget);
    // A depth buffer smaller than the colour buffer cannot cover its tiles.
    if (colour != nullptr && depth != nullptr && (depth->width < colour->width || depth->height < colour->height)) {
        stats_.gaps.add(Gap::kSmallDepth);
        depth = nullptr;
    }

    if (draw.vertex_shader == nullptr || draw.pixel_shader == nullptr) return skip(Skip::kNoShader);
    // The frame compare's second drawing takes the reference bank's programs.
    const ShaderRef* vertex = reference_programs_ ? &draw.vertex_shader->reference : &draw.vertex_shader->ref;
    const ShaderRef* pixel = reference_programs_ ? &draw.pixel_shader->reference : &draw.pixel_shader->ref;
    if (vertex->full < 0 || pixel->full < 0) return skip(Skip::kNoShader);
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
        textures[unit] = TextureRecords::of(draw.textures[unit]);
        if (textures[unit] != nullptr) materialise(*textures[unit]);
    }
    if (!ensure_scene(colour, depth)) return skip(Skip::kNoTarget);
    GxmContext* context = config_.context;
    if (!state_.set_scissor(context, *draw.scissor, width_, height_, stats_.gaps)) return skip(Skip::kScissor);

    DrawSetup setup;
    setup.vertex = vertex;
    setup.pixel = pixel;
    setup.state = draw.state;
    // Alpha is 1 everywhere and the blend copies the source then (alpha.h): the draw is opaque. The check's second
    // drawing of a shot keeps the game's state.
    gpu::State opaque;
    if (draw.blend_off && !keep_alpha_test_) {
        opaque = *draw.state;
        opaque.blendEnable = false;
        setup.state = &opaque;
    }
    setup.target = colour != nullptr ? colour->format : gpu::FORMAT_BGRA8;
    setup.stride = static_cast<uint16_t>(stream.stride);
    setup.layout = stream.layout;
    setup.index32 = stream.index32;
    setup.multisampled = multisampled_;   // the open scene's, which the draw may have joined
    setup.without_blur = draw.without_blur;
    setup.without_scale = draw.without_scale;
    setup.without_test = !keep_alpha_test_ && removes_test(static_cast<AlphaDecision>(draw.alpha));
    // The frame compare's second drawing takes the whole vertex programs too: one run then shows them against the
    // trimmed ones, with any reference bank, the main bank itself included.
    setup.whole_vertex = reference_programs_;
    const DrawPrograms* found = nullptr;
    bool colour_off = false, same_programs = false;
    if (!find_programs(draw, setup, found, colour_off, same_programs)) return false;
    const DrawPrograms& programs = *found;

    state_.apply(context, *setup.state, depth != nullptr, draw.stencil_ref, stats_.gaps);
    state_.set_viewport(context, draw.viewport);
    bindings_.programs(context, programs.vertex, programs.fragment);
    // A program whose colour goes nowhere need not run, unless it discards or writes depth (state.h).
    const bool fragment_off = state_.set_fragment_off(context, colour_off);
    if (stream.vertices != nullptr) bindings_.stream(context, stream.vertices);
    // The device's blocks are at least as large as the programs read, zero past the game's constants (objects.h).
    if (programs.vertex_buffer_bytes != 0)
        bindings_.vertex_uniforms(context, whole_constants_ && draw.vertex_constants_whole != nullptr
                                               ? draw.vertex_constants_whole
                                               : draw.vertex_constants);
    if (programs.pixel_buffer_bytes != 0) bindings_.fragment_uniforms(context, draw.pixel_constants);
    bind_textures(draw, programs, textures);

    const uint64_t before = timed ? calls::now_us() : 0;
    // Of kept geometry whose runs were tested, the ranges that may show, in order (run_pass.h).
    const uint32_t index_format = stream.index32 ? value::kIndexU32 : value::kIndexU16;
    uint32_t drawn_indices = stream.index_count;
    if (draw.ranges == nullptr || whole_meshes_) {
        check(calls::draw(context, primitive, index_format, stream.indices, stream.index_count));
    } else {
        const auto* indices = static_cast<const uint8_t*>(stream.indices);
        const uint32_t index_bytes = stream.index32 ? 4 : 2;
        drawn_indices = 0;
        for (uint32_t i = 0; i < draw.range_count; ++i) {
            const DrawRange& range = draw.ranges[i];
            check(calls::draw(context, primitive, index_format, indices + size_t{range.first} * index_bytes, range.count));
            drawn_indices += range.count;
        }
    }
    if (timed) current_frame_.draw_us += calls::now_us() - before;
    ++current_frame_.draws;
    ++scene_info_.draws;
    if (census_frame_)
        count_draw(draw, stream.vertex_count, drawn_indices, fragment_off, programs.vertex_trimmed);
    scene_info_.vertices += stream.vertex_count;
    scene_info_.indices += drawn_indices;
    current_frame_.indices += drawn_indices;
    if (pixel->noblur >= 0) ++(setup.without_blur ? current_frame_.noblur_draws : current_frame_.blur_draws);
    if (setup.without_blur && setup.without_scale && pixel->noblur_noscale >= 0) ++current_frame_.noscale_draws;
    if (config_.changes) changes_.count(draw, same_programs);
    return true;
}

void GxmSink::count_draw(const SinkDraw& draw, uint32_t vertices, uint32_t indices, bool fragment_off,
                         bool vertex_trimmed) {
    const gpu::Shader& pixel = *draw.pixel_shader;
    CensusDraw seen;
    seen.program = pixel.ref.hash;
    seen.vertex_program = draw.vertex_shader->ref.hash;
    seen.discard = pixel.discard;
    seen.noblur = draw.without_blur && pixel.ref.noblur >= 0;
    seen.blend_off = draw.blend_off;
    seen.blend_off_by_region = draw.blend_off_by_region;
    seen.cull_none = draw.state->cull != gpu::CULL_FRONT && draw.state->cull != gpu::CULL_BACK;
    seen.blended = draw.state->blendEnable != 0 && !draw.blend_off;
    seen.depth_write = draw.depth != nullptr && draw.state->depthEnable != 0 && draw.state->depthWrite != 0;
    // PixelConstants.alphaReference.x (Jet2 shaders.cpp), a float at byte 320
    constexpr uint32_t kAlphaReference = 320;
    float reference = 0;
    if (draw.pixel_constants != nullptr && draw.pixel_constant_bytes >= kAlphaReference + sizeof reference)
        std::memcpy(&reference, draw.pixel_constants + kAlphaReference, sizeof reference);
    seen.alpha_reference = static_cast<uint32_t>(reference);
    seen.indices = indices;
    seen.vertices = vertices;
    seen.fragment_off = fragment_off;
    seen.vertex_trimmed = vertex_trimmed;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = draw.textures[unit];
        if (texture == nullptr || pixel.formula.texture[unit] == 0) continue;
        const TextureFacts* const facts = texture->facts.get();   // null: not scanned (yet)
        if (facts != nullptr && facts->min_alpha != 0) continue;
        seen.texture = texture;
        seen.unit = static_cast<uint32_t>(unit);
        seen.coordinate = draw.vertex_shader->coordinates[unit];
        seen.plain = (pixel.formula.plain >> unit & 1) != 0;
        if (facts != nullptr && facts->has_grid != 0) {
            seen.has_grid = true;
            seen.grid = facts->grid;
        }
        // PixelConstants.textureScale (Jet2 shaders.cpp), four float4 at byte 336
        constexpr uint32_t kTextureScale = 336;
        if (draw.pixel_constants != nullptr && draw.pixel_constant_bytes >= kTextureScale + 16 * (unit + 1u))
            std::memcpy(seen.scale, draw.pixel_constants + kTextureScale + 16 * unit, sizeof seen.scale);
        if (draw.samplers[unit] != nullptr) {
            seen.address_u = draw.samplers[unit]->address[0];
            seen.address_v = draw.samplers[unit]->address[1];
        }
        seen.width = texture->desc.width;
        seen.height = texture->desc.height;
        seen.levels = texture->desc.levels;
        seen.format = texture->desc.format;
        if (facts != nullptr) {
            seen.zero_first = facts->zero_first;
            seen.texels_first = facts->texels_first;
            seen.zero_rest = facts->zero_rest;
            seen.texels_rest = facts->texels_rest;
        }
        break;
    }
    // The vertex constants c[98] and c[99]: Jet2's shaders.cpp puts c[] after 20 float4 of its own (VertexHeader).
    constexpr uint32_t kRow98 = 20 + 98, kConstant98 = kRow98 * 16;
    // Of the block only the rows the draw reads are written (encode.h): those a program names are written for sure.
    const ConstantPlan& plan = draw.vertex_shader->constants;
    const bool written = !plan.known || (plan.fixed.has(kRow98) && plan.fixed.has(kRow98 + 1));
    if (written && draw.vertex_constants != nullptr &&
        draw.vertex_constant_bytes >= kConstant98 + sizeof seen.constants) {
        std::memcpy(seen.constants, draw.vertex_constants + kConstant98, sizeof seen.constants);
        seen.has_constants = true;
    }
    seen.decision = static_cast<AlphaDecision>(draw.alpha);
    seen.zero_alpha = zero_alpha(*draw.state, draw.depth != nullptr);
    census_.add(seen);

    SmallDraw small;
    small.vertex = seen.vertex_program;
    small.pixel = seen.program;
    small.pass = pass_type(seen.blended, seen.discard.bits != 0 && !removes_test(seen.decision));
    small.noblur = seen.noblur;
    small.noscale = draw.without_scale && pixel.ref.noblur_noscale >= 0;
    small.indices = indices;
    small.vertices = vertices;
    small.source = draw.state->srcColour;
    small.destination = draw.state->dstColour;
    for (int unit = 0; unit < 4; ++unit) {
        if (draw.textures[unit] == nullptr) continue;
        small.width[unit] = draw.textures[unit]->desc.width;
        small.height[unit] = draw.textures[unit]->desc.height;
    }
    // The vertices sent with a draw are float4s, the position first.
    if (draw.geometry == nullptr && draw.vertices != nullptr && draw.vertex_count != 0) {
        small.has_box = true;
        for (uint32_t i = 0; i < draw.vertex_count; ++i) {
            float position[2];
            std::memcpy(position, draw.vertices + size_t{i} * draw.stride, sizeof position);
            for (int axis = 0; axis < 2; ++axis) {
                if (i == 0 || position[axis] < small.box[axis]) small.box[axis] = position[axis];
                if (i == 0 || position[axis] > small.box[axis + 2]) small.box[axis + 2] = position[axis];
            }
        }
    }
    census_.add_small(small);
}

void GxmSink::left_out(uint32_t draws, uint32_t indices) {
    if (census_frame_) census_.left_out(draws, indices);
}

void GxmSink::texture_scanned(gpu::Texture* texture, const TextureFacts& facts) {
    texture->facts = std::make_unique<TextureFacts>(facts);
}

void GxmSink::draw(const SinkDraw& draw) {
    // A draw that draws nothing (alpha.h) is recorded only for the check of the alpha rules, whose second drawing draws
    // it with the test kept: the first, as every other frame, makes no call for it.
    if (static_cast<AlphaDecision>(draw.alpha) == AlphaDecision::kDrawsNothing && !keep_alpha_test_) {
        left_out(1, draw.index_count);
        return;
    }
    // none of the mesh may show (run_pass.h): no call for it, as for the draw above
    if (draw.ranges != nullptr && draw.range_count == 0 && !whole_meshes_) return;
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

bool GxmSink::draw_display_scene(TextureEntry* picture, uint32_t width, uint32_t height, const Notification& done) {
    Timed timed(current_frame_.scene_us);
    GxmContext* context = config_.context;
    const DisplayBuffer& display = presenter_.drawing();
    // the back buffer's passes share this target (the same size), and whoever asks first sets its scene count
    RenderTarget* target = target_of(kDisplayWidth, kDisplayHeight, false);
    std::string error;
    DepthSurface* depth = spare_depth_.get(kDisplayWidth, kDisplayHeight, error);
    if (target == nullptr || depth == nullptr) {
        ++stats_.errors;
        return false;
    }
    calls::depth_surface_set(depth, false, false, 0.0f, 0);
    scale_for(display.surface, false);   // a 2x scene may have drawn the picture into this buffer before
    check(calls::begin_scene(context, target, display.sync, display.surface, depth));
    state_.scene_began(context);
    quads_.scene_began(false);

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
        const PictureView view = view_of(*picture);
        BlitSource blit;
        blit.words = view.words;
        blit.identity = view.identity;
        blit.facts = view.facts;
        // Scaled, and so filtered, only when the picture is not shown at its own size (gpu_vulkan.cpp EndFrame).
        blit.linear = rect.x1 - rect.x0 != static_cast<float>(picture->width) ||
                      rect.y1 - rect.y0 != static_cast<float>(picture->height);
        if (!quads_.blit(kDisplayWidth, kDisplayHeight, {rect.x0, rect.y0, rect.x1, rect.y1}, {0, 0, 1, 1}, blit,
                         false, stats_.gaps))
            ++stats_.errors;
    }

    scene_info_ = SceneInfo{};
    scene_info_.width = kDisplayWidth;
    scene_info_.height = kDisplayHeight;
    scene_info_.display = true;
    scene_info_.depth_clear = false;
    scene_info_.draws = picture != nullptr ? 1 : 0;
    finish_scene(&done);
    return true;
}

void GxmSink::end_frame(gpu::Texture* back, uint32_t width, uint32_t height, uint32_t frame) {
    TextureEntry* shown = TextureRecords::of(back);
    if (shown != nullptr && shown->kind != TextureEntry::Kind::Colour) shown = nullptr;
    const bool same = shown != nullptr && one_to_one(*shown, width, height);
    // The frame shows something else: the old picture's memory gets its pixels back and is forgotten.
    if (shown != picture_ || !same) {
        return_to_memory();
        picture_ = nullptr;
        home_ = -1;
    }
    if (shown != nullptr) materialise(*shown);

    const DisplayBuffer& display = presenter_.drawing();
    const auto drawn = static_cast<int32_t>(presenter_.drawing_index());
    const uint32_t word = frame % kNotificationWords;
    const Notification done{config_.notification_words + word, frame + 1};
    // Already drawn in this display buffer: the frame's end rides on its last scene, whatever that scene draws
    // (scenes run in the order they are submitted, Graphics Internals Guide line 580). Without an open scene an empty
    // one of the picture carries it.
    const bool in_place = same && shown == picture_ && home_ == drawn;
    if (in_place) {
        if (!scenes_.open() && !begin_scene(shown, nullptr)) return;
        end_scene(&done);
    } else {
        end_scene();
        if (!draw_display_scene(shown, width, height, done)) return;
    }
    scene_place_ = 0;
    if (census_frame_) {
        census_.set_cells_held(cells_held_, cells_held_bytes_);
        census_.report(config_.log, config_.log_context, frame);
    }
    // the next frame is counted every so many seconds, when the census is asked for
    const uint64_t now_us = calls::now_us();
    census_frame_ = config_.census_seconds != 0 && now_us - census_at_us_ >= uint64_t{config_.census_seconds} * 1000000;
    if (census_frame_) census_at_us_ = now_us;
    ended_[word] = frame;
    check(calls::pad_heartbeat(display.surface, display.sync));   // lets Razor find the frame's end
    presenter_.mark_drawn();
    current_frame_.scenes = scenes_.take_count() + (in_place ? 0 : 1);
    // What the next frame starts with. A picture that only a display buffer held is in this one now.
    if (home_ >= 0) home_ = drawn;
    picture_ = same ? shown : nullptr;
    picture_used_ = in_place_ = false;
}

void GxmSink::rewind_to_frame_start() {
    // The same buffers hold the same pixels as when the frame's first drawing started.
    picture_ = frame_start_picture_;
    home_ = frame_start_home_;
    picture_used_ = in_place_ = false;
}

void GxmSink::use_whole_constants(bool use) {
    whole_constants_ = use;
    if (use) rewind_to_frame_start();
}

void GxmSink::use_whole_meshes(bool use) {
    whole_meshes_ = use;
    if (use) rewind_to_frame_start();
}

void GxmSink::keep_alpha_test(bool keep) {
    keep_alpha_test_ = keep;
    state_.allow_fragment_off(!keep);   // the check's second drawing runs every program
    if (keep) rewind_to_frame_start();
}

// Every presented frame is completed, in order: the counter covers the older ones (gpu_progress.h).
void GxmSink::complete_finished_frames() {
    for (uint32_t frame = next_to_complete_; frame != frame_; ++frame) {
        const uint32_t word = frame % kNotificationWords;
        if (ended_[word] != frame || config_.notification_words[word] != frame + 1) continue;
        next_to_complete_ = frame + 1;
        progress_.complete(frame);
    }
}

bool GxmSink::report_finished_frames() {
    complete_finished_frames();
    return next_to_complete_ != frame_;   // frame_ is not yet presented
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
    complete_finished_frames();
}

// The frame compare's second drawing begins or ends (ShotCompare). At its end the log says how many of its draws took
// another program than the first drawing's: two pictures that match show a change of the bank to be exact only when
// the second was drawn with the programs from before the change.
void GxmSink::use_reference_programs(bool use) {
    if (reference_programs_ && !use && config_.log != nullptr) {
        char line[120];
        std::snprintf(line, sizeof line, "gxm: frame compare: %u of %u draws had another program in the reference bank",
                      reference_draws_changed_, reference_draws_);
        config_.log(config_.log_context, line);
    }
    reference_programs_ = use;
    reference_draws_ = reference_draws_changed_ = 0;
    if (use) rewind_to_frame_start();
}

// One draw of the second drawing, which took `taken`: asks for the programs the first drawing took (already made, so
// this only looks them up) and counts the draw as changed when either differs.
void GxmSink::count_reference_draw(DrawSetup setup, const DrawPrograms& taken, const SinkDraw& draw) {
    setup.vertex = &draw.vertex_shader->ref;
    setup.pixel = &draw.pixel_shader->ref;
    setup.whole_vertex = false;
    DrawPrograms first;
    ++reference_draws_;
    if (!programs_.programs_for(setup, &first) || first.vertex != taken.vertex || first.fragment != taken.fragment)
        ++reference_draws_changed_;
}

// The display buffer the last end_frame drew, as a BMP (top row first, BGRA).
void GxmSink::write_shot(uint32_t frame, const char* name) {
    if (config_.shot_folder == nullptr) return;
    calls::finish(config_.context);
    const DisplayBuffer& display = presenter_.drawing();
    char path[256];
    std::snprintf(path, sizeof path, "%s/frame%u-%s.bmp", config_.shot_folder, frame, name);
    const bool ok = write_bmp(path, static_cast<const uint8_t*>(display.pixels), kDisplayWidth, kDisplayHeight,
                              kDisplayWidth * 4);
    if (config_.log != nullptr) {
        char line[300];
        std::snprintf(line, sizeof line, "gxm: shot %s %s", path, ok ? "written" : "could not be written");
        config_.log(config_.log_context, line);
    }
}

void GxmSink::present(uint32_t frame) {
    {
        Timed timed(current_frame_.queue_us);
        if (!presenter_.show()) ++stats_.errors;
    }
    // What the second drawing of the next frame's shot starts from (rewind_to_frame_start).
    frame_start_picture_ = picture_;
    frame_start_home_ = home_;
    // Two frames in flight: this thread's scratch rotates on this, and the device's slots wait on what is reported.
    frame_ = frame + 1;
    msaa_frame_ = msaa_possible_ && jet2gxm::msaa_wanted();   // for all the scenes of the frame that starts now
    if (frame >= 2) wait_for_frame(frame - 2);
    complete_finished_frames();

    if (config_.presented != nullptr) config_.presented(frame);
    close_frame();
    memory_.begin_frame(frame_);
    changes_.frame();
    report_times();
    if (frame % kLogFrames == kLogFrames - 1) report(frame);
}

// Once a second: a line for each scene of the frame and one for the flips.
void GxmSink::report_times() {
    const uint64_t now = calls::now_us();
    if (times_logged_us_ == 0) times_logged_us_ = now;
    if (now - times_logged_us_ < 1000000) return;
    FlipTimes& flips = flip_times();
    const uint32_t count = flips.flips.exchange(0);
    const uint32_t callback_us = flips.callback_us.exchange(0), queued_us = flips.queued_us.exchange(0);
    if (count != 0 && config_.log != nullptr) {
        char line[160];
        std::snprintf(line, sizeof line,
                      "gxm flips: %u in %.1f s, callback %.2f ms, queued to shown %.2f ms (means)", count,
                      static_cast<double>(now - times_logged_us_) / 1e6, callback_us / 1e3 / count,
                      queued_us / 1e3 / count);
        config_.log(config_.log_context, line);
    }
    if (times_ != nullptr) times_->report(config_.log, config_.log_context);
    std::string changes;
    if (config_.changes && changes_.line(changes) && config_.log != nullptr)
        config_.log(config_.log_context, changes.c_str());
    times_logged_us_ = now;
}

void GxmSink::close_frame() {
    FrameStats& f = current_frame_;
    if (timed_records_ != 0) {
        f.state_us = f.state_us * draw_records_ / timed_records_;
        f.draw_us = f.draw_us * draw_records_ / timed_records_;
    }
    draw_records_ = timed_records_ = 0;

    const uint64_t now = calls::now_us();
    f.wall_us = now - frame_start_us_;
    frame_start_us_ = now;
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
    complete_finished_frames();   // every submitted frame is done now
}

void GxmSink::report(uint32_t frame) {
    const FrameStats w = window_;
    window_ = FrameStats{};
    if (config_.log == nullptr) return;
    // Means of the frames since the last line.
    const auto mean = [](uint64_t sum) { return static_cast<unsigned>(sum / kLogFrames); };
    char text[900];
    int at = std::snprintf(text, sizeof text,
                           "gxm: frame %u: per frame: %u scenes, %u draws, %u indices, blur %u/%u noblur (%u noscale), %u copies, %u reads; render thread us: decode %u, state %u, draw %u, "
                           "scene %u, gpu wait %u, queue wait %u, upload %u, idle %u, wall %u; errors %u, failed calls %u",
                           frame, mean(w.scenes), mean(w.draws), mean(w.indices), mean(w.blur_draws), mean(w.noblur_draws), mean(w.noscale_draws), mean(w.copies), mean(w.reads), mean(w.decode_us), mean(w.state_us), mean(w.draw_us),
                           mean(w.scene_us), mean(w.wait_us), mean(w.queue_us), mean(w.upload_us), mean(w.idle_us), mean(w.wall_us),
                           stats_.errors, failed_calls());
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
