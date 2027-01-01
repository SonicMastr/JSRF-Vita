#include "fake_gxm.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>

namespace {

struct Region {
    const uint8_t* base;
    size_t bytes;
    std::string name;
};

struct RenderTargetFake {
    uint32_t width, height;
    uint32_t scenes;   // as first asked, as the real cache keeps it
    uint32_t samples;
};

struct State {
    std::vector<std::string> log;
    std::vector<Region> regions;
    uint32_t next_colour = 0, next_depth = 0, next_texture = 0;
    uint32_t next_display = 200;   // the display buffers' textures are t201 to t203
    // by width, height and samples, as the real cache keeps one of each
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, std::unique_ptr<RenderTargetFake>> targets;
    size_t target_limit = SIZE_MAX;
    uint64_t time = 0;
    int context = 0;
    int sync[4] = {};
};

State& state() {
    static State s;
    return s;
}

void add(const char* format, ...) __attribute__((format(printf, 1, 2)));
void add(const char* format, ...) {
    char text[256];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    state().log.push_back(text);
}

// What a line says of 1, 2 or 4 samples a pixel.
const char* samples_text(uint32_t samples) { return samples == 4 ? " 4x" : samples == 2 ? " 2x" : ""; }

}  // namespace

namespace fake_gxm {

void reset() { state() = State{}; }
std::vector<std::string>& log() { return state().log; }
uint32_t target_scenes(uint32_t width, uint32_t height, uint32_t samples) {
    const auto found = state().targets.find({width, height, samples});
    return found == state().targets.end() ? 0 : found->second->scenes;
}

void set_target_limit(size_t sizes) { state().target_limit = sizes; }

void clear_log() { state().log.clear(); }

void advance_time(uint64_t us) { state().time += us; }

std::vector<std::string> lines(const std::string& prefix) {
    std::vector<std::string> out;
    for (const std::string& line : state().log)
        if (line.compare(0, prefix.size(), prefix) == 0) out.push_back(line);
    return out;
}

std::string text() {
    std::string out;
    for (const std::string& line : state().log) out += line + "\n";
    return out;
}

void name_region(const void* base, size_t bytes, const std::string& name) {
    state().regions.push_back({static_cast<const uint8_t*>(base), bytes, name});
}

std::string where(const void* pointer) {
    if (pointer == nullptr) return "null";
    const auto* at = static_cast<const uint8_t*>(pointer);
    // The newest region wins: a freed block's address may be handed out again.
    for (auto it = state().regions.rbegin(); it != state().regions.rend(); ++it)
        if (at >= it->base && at < it->base + it->bytes) return it->name + "+" + std::to_string(at - it->base);
    return "unknown";
}

void set_gpu_done(volatile uint32_t* word, uint32_t value) { *word = value; }

jet2::gxm::GxmContext* context() { return reinterpret_cast<jet2::gxm::GxmContext*>(&state().context); }
jet2::gxm::SyncObject* sync_object(int index) {
    return reinterpret_cast<jet2::gxm::SyncObject*>(&state().sync[index]);
}

namespace {
std::string sync_name(const jet2::gxm::SyncObject* sync) {
    for (int i = 0; i < 4; ++i)
        if (sync == sync_object(i)) return "sync" + std::to_string(i);
    return sync == nullptr ? "none" : "unknown";
}
}  // namespace

}  // namespace fake_gxm

// The programs the fake patcher of the tests makes are C strings: their names.
namespace jet2::gxm::calls {

namespace {
const char* program_name(const void* program) {
    return program == nullptr ? "null" : static_cast<const char*>(program);
}
}  // namespace

void set_vertex_program(GxmContext*, const void* program) { add("vprog %s", program_name(program)); }
void set_fragment_program(GxmContext*, const void* program) { add("fprog %s", program_name(program)); }
int set_vertex_stream(GxmContext*, uint32_t stream, const void* data) {
    add("stream %u %s", stream, fake_gxm::where(data).c_str());
    return 0;
}
int set_vertex_uniform_buffer(GxmContext*, uint32_t index, const void* data) {
    add("vubo %u %s", index, fake_gxm::where(data).c_str());
    return 0;
}
int set_fragment_uniform_buffer(GxmContext*, uint32_t index, const void* data) {
    add("fubo %u %s", index, fake_gxm::where(data).c_str());
    return 0;
}
int set_fragment_texture(GxmContext*, uint32_t unit, const TextureWords* texture) {
    // words: id, filters (min | mag << 4 | mip), address (u | v << 8), bias | mip count << 8
    add("tex %u t%u filter=%x/%x/%x addr=%u,%u bias=%u mips=%u", unit, texture->words[0], texture->words[1] & 0xF,
        texture->words[1] >> 4 & 0xF, texture->words[1] >> 8, texture->words[2] & 0xFF, texture->words[2] >> 8,
        texture->words[3] & 0xFF, texture->words[3] >> 8);
    return 0;
}
int draw(GxmContext*, uint32_t primitive, uint32_t index_format, const void* indices, uint32_t count) {
    add("draw prim=%08x %s %s n=%u", primitive, index_format == value::kIndexU16 ? "u16" : "u32",
        fake_gxm::where(indices).c_str(), count);
    return 0;
}

void set_depth_func(GxmContext*, uint32_t func) { add("depth_func %u", func >> value::kDepthFuncShift); }
void set_depth_write(GxmContext*, uint32_t mode) { add("depth_write %d", mode == value::kDepthWriteEnabled); }
void set_stencil_func(GxmContext*, uint32_t func, uint32_t stencil_fail, uint32_t depth_fail, uint32_t pass,
                      uint8_t compare_mask, uint8_t write_mask) {
    add("stencil func=%u ops=%u,%u,%u masks=%u,%u", func >> value::kStencilFuncShift, stencil_fail, depth_fail, pass,
        compare_mask, write_mask);
}
void set_stencil_ref(GxmContext*, uint32_t ref) { add("stencil_ref %u", ref); }
void set_cull_mode(GxmContext*, uint32_t mode) { add("cull %u", mode); }
void set_polygon_mode(GxmContext*, uint32_t mode) { add("polygon %x", mode); }
void set_line_width(GxmContext*, uint32_t pixels) { add("line_width %u", pixels); }
void set_depth_bias(GxmContext*, int factor, int units) { add("depth_bias %d %d", factor, units); }
void set_viewport(GxmContext*, float x_offset, float x_scale, float y_offset, float y_scale, float z_offset,
                  float z_scale) {
    add("viewport %g %g %g %g %g %g", x_offset, x_scale, y_offset, y_scale, z_offset, z_scale);
}
void set_region_clip(GxmContext*, uint32_t mode, uint32_t x_min, uint32_t y_min, uint32_t x_max, uint32_t y_max) {
    if (mode == value::kRegionClipNone)
        add("clip none");
    else
        add("clip %08x %u,%u %u,%u", mode, x_min, y_min, x_max, y_max);
}
void set_two_sided(GxmContext*, uint32_t mode) { add("two_sided %u", mode); }
void set_fragment_program_enable(GxmContext*, uint32_t mode) {
    add("fragment_enable %d", mode == value::kFragmentProgramEnabled);
}
void set_w_clamp(GxmContext*, uint32_t mode) { add("w_clamp %d", mode == value::kWClampEnabled); }

int begin_scene(GxmContext*, const RenderTarget* target, SyncObject* fragment_sync, const ColourSurface* colour,
                const DepthSurface* depth) {
    const auto* fake = reinterpret_cast<const RenderTargetFake*>(target);
    add("begin_scene %ux%u colour=%s%s depth=d%u sync=%s%s", fake->width, fake->height, colour == nullptr ? "-" : "c",
        colour == nullptr ? "" : std::to_string(colour->words[0]).c_str(), depth == nullptr ? 0u : depth->words[0],
        fake_gxm::sync_name(fragment_sync).c_str(), samples_text(fake->samples));
    return 0;
}
int end_scene(GxmContext*, const Notification* vertex, const Notification* fragment) {
    if (fragment != nullptr)
        add("end_scene %s fragment=%u", vertex == nullptr ? "-" : "v", fragment->value);
    else
        add("end_scene -");
    return 0;
}
void finish(GxmContext*) { add("finish"); }
int notification_wait(const Notification* notification) {
    add("wait %u", notification->value);
    *notification->address = notification->value;
    return 0;
}
int pad_heartbeat(const ColourSurface* surface, SyncObject* sync) {
    add("heartbeat c%u %s", surface->words[0], fake_gxm::sync_name(sync).c_str());
    return 0;
}
int display_queue_add(SyncObject* old_buffer, SyncObject* new_buffer, const DisplayEntry* entry) {
    add("queue %s %s %s vsync=%u", fake_gxm::sync_name(old_buffer).c_str(), fake_gxm::sync_name(new_buffer).c_str(),
        fake_gxm::where(entry->pixels).c_str(), entry->vsync);
    return 0;
}

bool texture_init(TextureWords* out, const jet2gxm::TexturePlan& plan, const void* data) {
    *out = {{++state().next_texture, 0, 0, 0}};
    add("texture_init t%u %ux%u levels=%u %s", out->words[0], plan.width, plan.height, plan.levels,
        fake_gxm::where(data).c_str());
    return true;
}
bool texture_init_target(TextureWords* out, const jet2gxm::ColourLayout& layout, const uint8_t* memory) {
    *out = {{++state().next_texture, 0, 0, 0}};
    add("texture_init_target t%u %ux%u %s", out->words[0], layout.width, layout.height,
        fake_gxm::where(memory).c_str());
    return true;
}
void texture_set_filters(TextureWords* t, uint32_t min, uint32_t mag, uint32_t mip) {
    t->words[1] = min | mag << 4 | mip << 8;
}
void texture_set_address(TextureWords* t, uint32_t u, uint32_t v) { t->words[2] = u | v << 8; }
void texture_set_lod_bias(TextureWords* t, uint32_t bias) { t->words[3] = (t->words[3] & ~0xFFu) | bias; }
void texture_set_mip_count(TextureWords* t, uint32_t count) { t->words[3] = (t->words[3] & 0xFFu) | count << 8; }

bool texture_init_display(TextureWords* out, const void* pixels, uint32_t, uint32_t) {
    *out = {{++state().next_display, 0, 0, 0}};
    add("texture_init_display t%u %s", out->words[0], fake_gxm::where(pixels).c_str());
    return true;
}
bool colour_surface_init(ColourSurface* out, const jet2gxm::ColourLayout& layout, uint8_t* memory) {
    *out = {};
    out->words[0] = ++state().next_colour;
    add("colour_surface c%u %ux%u %s", out->words[0], layout.width, layout.height, fake_gxm::where(memory).c_str());
    return true;
}
// The scale mode is the surface's second word: 1 is the multisample downscale.
bool colour_surface_downscale(const ColourSurface* surface) { return surface->words[1] != 0; }
void colour_surface_set_downscale(ColourSurface* surface, bool downscale) {
    surface->words[1] = downscale;
    add("colour_scale c%u %s", surface->words[0], downscale ? "msaa" : "none");
}
bool depth_surface_init(DepthSurface* out, const jet2gxm::DepthLayout& layout, uint8_t* memory) {
    *out = {};
    out->words[0] = ++state().next_depth;
    // A layout larger than its picture takes in 32-sample tiles is a multisampled one.
    const uint32_t pixels = ((layout.width + 31) & ~31u) * ((layout.height + 31) & ~31u);
    add("depth_surface d%u %ux%u %s%s", out->words[0], layout.width, layout.height, fake_gxm::where(memory).c_str(),
        samples_text(layout.stride_samples * layout.rows / pixels));
    return true;
}
void depth_surface_set(DepthSurface* surface, bool load, bool store, float background_depth,
                       uint8_t background_stencil) {
    add("depth_set d%u load=%d store=%d z=%g s=%u", surface->words[0], load, store, background_depth,
        background_stencil);
}
RenderTarget* render_target(RenderTargets*, uint32_t width, uint32_t height, uint32_t scenes_per_frame,
                            uint32_t samples) {
    const auto found = state().targets.find({width, height, samples});
    if (found == state().targets.end() && state().targets.size() >= state().target_limit) return nullptr;
    auto& slot = state().targets[{width, height, samples}];
    if (!slot) slot.reset(new RenderTargetFake{width, height, scenes_per_frame, samples});
    return reinterpret_cast<RenderTarget*>(slot.get());
}

void destroy_render_targets(RenderTargets*) {
    state().targets.clear();
    add("render_targets_destroyed");
}

uint64_t now_us() { return ++state().time; }

}  // namespace jet2::gxm::calls
