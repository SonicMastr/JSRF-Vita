// DigestDevice (digest_device.h): every call goes on to the real device unchanged, and what it was handed goes into the
// frame's hash by content. An object is named by the hash of what it was made from (its content id), so that two runs
// whose objects lie at different addresses give the same lines.
#include "digest_device.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../gxm/texture_data.h"
#include "hash64.h"

namespace jet2::digest {
namespace {

// What stands in the frame's hash before each call's content.
enum Tag : uint8_t { TAG_SUBMIT = 1, TAG_CLEAR_COLOUR = 2, TAG_CLEAR_DEPTH = 3, TAG_COPY = 4, TAG_END_FRAME = 5 };

// The content ids of the inner device's objects of one kind, by their addresses. The address only finds the id: it never
// goes into a hash. Shaders are made on the compile threads too (gpu.h), so a lock guards the maps; it is held only
// while a map is read or written, never across a call of the inner device.
class ContentIds {
public:
    explicit ContentIds(std::mutex& lock) : lock_(lock) {}

    void keep(const void* object, uint64_t id) {
        const std::lock_guard<std::mutex> held(lock_);
        ids_[object] = id;
    }
    void forget(const void* object) {
        const std::lock_guard<std::mutex> held(lock_);
        ids_.erase(object);
    }
    // 0 for no object, 1 for one this device does not know.
    uint64_t of(const void* object) const {
        if (!object) return 0;
        const std::lock_guard<std::mutex> held(lock_);
        const auto found = ids_.find(object);
        return found == ids_.end() ? 1 : found->second;
    }

private:
    std::mutex& lock_;
    std::unordered_map<const void*, uint64_t> ids_;
};

// Every texel of the data CreateTexture is given, walked as gxm::pack_texture_data copies it. The bytes between a row's
// texels and the next row (or slice) are padding, whatever they hold.
void hash_texels(Hash64& hash, const gpu::TextureDesc& desc, const gpu::SubData* initial) {
    const UINT levels = gxm::texture_data_levels(desc);
    for (UINT face = 0; face < gxm::texture_faces(desc); face++) {
        for (UINT level = 0; level < levels; level++) {
            const gpu::SubData& sub = initial[face * levels + level];
            const gxm::TextureLevel layout = gxm::texture_level(desc, level);
            for (UINT slice = 0; slice < layout.depth; slice++) {
                const auto* from = static_cast<const uint8_t*>(sub.data) + static_cast<size_t>(slice) * sub.slicePitch;
                for (uint32_t row = 0; row < layout.rows; row++)
                    hash.bytes(from + static_cast<size_t>(row) * sub.rowPitch, layout.row_bytes);
            }
        }
    }
}

// A texture's description, field by field: the struct's own bytes have padding between them.
void hash_description(Hash64& hash, const gpu::TextureDesc& desc) {
    hash.pod(desc.width);
    hash.pod(desc.height);
    hash.pod(desc.depth);
    hash.pod(desc.levels);
    hash.pod(desc.format);
    hash.pod(desc.kind);
    hash.pod(desc.target);
    hash.pod(desc.generateMips);
    hash.pod(desc.samples);
}

// A frame's hash in its three parts (digest_device.h). Each byte handed to the device goes into exactly one of them.
struct Parts {
    Hash64 shape, constants, vertices;

    uint64_t whole() const {
        Hash64 hash;
        hash.pod(shape.value);
        hash.pod(constants.value);
        hash.pod(vertices.value);
        return hash.value;
    }
};

// Constants for a detail line: two digits a register of sixteen bytes (the last may be shorter), "-" for none.
std::string register_digits(const void* constants, UINT bytes) {
    constexpr UINT kRegister = 16;
    if (!constants || bytes == 0) return "-";
    static const char digit[] = "0123456789abcdef";
    std::string digits;
    digits.reserve((bytes + kRegister - 1) / kRegister * 2);
    const auto* at = static_cast<const uint8_t*>(constants);
    for (UINT from = 0; from < bytes; from += kRegister) {
        Hash64 hash;
        hash.bytes(at + from, bytes - from < kRegister ? bytes - from : kRegister);
        // every byte of the hash into the one kept, so that any changed byte of the register shows
        uint64_t folded = hash.value;
        folded ^= folded >> 32;
        folded ^= folded >> 16;
        folded ^= folded >> 8;
        digits += digit[(folded >> 4) & 15];
        digits += digit[folded & 15];
    }
    return digits;
}

class DigestDevice final : public gpu::Device {
public:
    DigestDevice(gpu::Device* inner, Window window, TickFn tick, LogFn log, unsigned detail_draws)
        : inner_(inner), window_(window), tick_(std::move(tick)), log_(std::move(log)), detail_draws_(detail_draws) {}
    ~DigestDevice() override { delete inner_; }

    const char* Name() override { return inner_->Name(); }

    // ---- objects: named by their content ------------------------------------------------------------------------

    gpu::Texture* CreateTexture(const gpu::TextureDesc& desc, const gpu::SubData* initial) override {
        gpu::Texture* made = inner_->CreateTexture(desc, initial);
        if (made) textures_.keep(made, texture_content(desc, initial));
        return made;
    }
    gpu::Shader* CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) override {
        gpu::Shader* made = inner_->CreateShader(stage, source, attributes);
        if (!made) return made;
        Hash64 hash;
        hash.pod(stage);
        hash.bytes(source.data(), source.size());
        hash.pod(attributes);
        shaders_.keep(made, hash.value);
        return made;
    }
    gpu::Geometry* CreateGeometry(const float* vertices, UINT stride, UINT vertexCount, const uint32_t* indices,
                                  UINT indexCount) override {
        gpu::Geometry* made = inner_->CreateGeometry(vertices, stride, vertexCount, indices, indexCount);
        if (!made) return made;
        Hash64 hash;
        hash.pod(stride);
        hash.pod(vertexCount);
        hash.pod(indexCount);
        hash.bytes(vertices, static_cast<size_t>(stride) * vertexCount);
        hash.bytes(indices, static_cast<size_t>(indexCount) * sizeof *indices);
        geometries_.keep(made, hash.value);
        return made;
    }
    void Release(gpu::Texture* texture) override {
        textures_.forget(texture);
        inner_->Release(texture);
    }
    void Release(gpu::Geometry* geometry) override {
        geometries_.forget(geometry);
        inner_->Release(geometry);
    }

    // ---- the frame's calls: hashed in their order, then passed on -----------------------------------------------

    void Submit(const gpu::Draw& draw) override {
        hash_draw(draw);
        inner_->Submit(draw);
    }
    void ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override {
        Hash64& shape = frame_.shape;
        shape.pod(TAG_CLEAR_COLOUR);
        shape.pod(textures_.of(target));
        shape.bytes(rgba, 4 * sizeof *rgba);
        shape.pod(count);
        if (rects) shape.bytes(rects, static_cast<size_t>(count) * sizeof *rects);
        inner_->ClearColour(target, rgba, rects, count);
    }
    void ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override {
        Hash64& shape = frame_.shape;
        shape.pod(TAG_CLEAR_DEPTH);
        shape.pod(textures_.of(target));
        shape.pod(depth);
        shape.pod(stencil);
        shape.pod(z);
        shape.pod(s);
        inner_->ClearDepth(target, depth, stencil, z, s);
    }
    void Copy(gpu::Texture* to, gpu::Texture* from) override {
        Hash64& shape = frame_.shape;
        shape.pod(TAG_COPY);
        shape.pod(textures_.of(to));
        shape.pod(textures_.of(from));
        inner_->Copy(to, from);
    }
    void EndFrame(gpu::Texture* back, UINT width, UINT height) override {
        Hash64& shape = frame_.shape;
        shape.pod(TAG_END_FRAME);
        shape.pod(textures_.of(back));
        shape.pod(width);
        shape.pod(height);
        inner_->EndFrame(back, width, height);
    }
    void Present() override {
        inner_->Present();
        frames_++;
        log_line();
        log_detail();
        frame_ = Parts();
        draws_ = 0;
        frame_detail_.clear();
    }

    // ---- calls that draw nothing: passed on only ----------------------------------------------------------------

    bool Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override {
        return inner_->Read(texture, pixels, width, height);
    }
    bool ShaderCached(gpu::Stage stage, const std::string& source) override {
        return inner_->ShaderCached(stage, source);
    }
    UINT Samples(UINT wanted) override { return inner_->Samples(wanted); }
    bool SetHdr(bool on) override { return inner_->SetHdr(on); }
    void SetHdrMetadata(float maxNits, float maxAverageNits) override {
        inner_->SetHdrMetadata(maxNits, maxAverageNits);
    }
    void SetVSync(bool on) override { inner_->SetVSync(on); }
    void Resize(UINT width, UINT height) override { inner_->Resize(width, height); }

private:
    // A texture without data is a target: only its description, and which of the targets made so far it is.
    uint64_t texture_content(const gpu::TextureDesc& desc, const gpu::SubData* initial) {
        Hash64 hash;
        hash_description(hash, desc);
        if (initial)
            hash_texels(hash, desc, initial);
        else
            hash.pod(++targets_);
        return hash.value;
    }

    // One draw, for the detail lines: what of it went into each part.
    struct DrawDetail {
        UINT index_count;
        uint64_t shape, setup, vertices;
        std::string pixel, vertex;  // register_digits
    };

    // Whether the frame being drawn may still become the one logged draw by draw.
    bool detail_wanted() const { return detail_draws_ != 0 && !detail_taken_; }

    // Constants as sent: their size is the draw's shape, their bytes the frame's constants.
    void hash_constants(Hash64& shape, const void* constants, UINT bytes) {
        shape.pod(bytes);
        if (constants) frame_.constants.bytes(constants, bytes);
    }

    // A draw's own two hashes go into the frame's as their values, so that the detail lines cost no second pass.
    void hash_draw(const gpu::Draw& draw) {
        Hash64 shape;
        shape.pod(TAG_SUBMIT);
        shape.pod(textures_.of(draw.colour));
        shape.pod(textures_.of(draw.depth));
        for (const gpu::Texture* texture : draw.textures) shape.pod(textures_.of(texture));
        // the sampler of a stage without a texture is left over from an earlier draw (gpu.h)
        for (int stage = 0; stage < 4; stage++)
            if (draw.textures[stage]) shape.pod(draw.samplers[stage]);
        shape.bytes(draw.viewport, sizeof draw.viewport);
        shape.pod(draw.scissor);
        shape.pod(shaders_.of(draw.vertexShader));
        shape.pod(shaders_.of(draw.pixelShader));
        shape.pod(draw.state);  // made zeroed, every byte set (gpu.h): its padding is the same in every run
        shape.bytes(draw.blendFactor, sizeof draw.blendFactor);
        shape.pod(draw.stencilRef);
        const uint64_t setup = shape.value;
        hash_constants(shape, draw.vertexConstants, draw.vertexConstantBytes);
        hash_constants(shape, draw.pixelConstants, draw.pixelConstantBytes);
        shape.pod(geometries_.of(draw.geometry));
        shape.pod(draw.stride);
        shape.pod(draw.vertexCount);
        shape.pod(draw.indexCount);
        // A kept geometry's bytes are in its id; only a draw without one sends its own, and only then may they be read.
        Hash64 vertices;
        if (!draw.geometry) {
            if (draw.vertices) vertices.bytes(draw.vertices, static_cast<size_t>(draw.stride) * draw.vertexCount);
            if (draw.indices) vertices.bytes(draw.indices, static_cast<size_t>(draw.indexCount) * sizeof *draw.indices);
        }
        frame_.shape.pod(shape.value);
        frame_.vertices.pod(vertices.value);
        if (detail_wanted())
            frame_detail_.push_back({draw.indexCount, shape.value, setup, vertices.value,
                                     register_digits(draw.pixelConstants, draw.pixelConstantBytes),
                                     register_digits(draw.vertexConstants, draw.vertexConstantBytes)});
        draws_++;
    }

    bool in_window(unsigned long tick) const { return tick >= window_.first && tick <= window_.last; }

    void log_line() {
        const unsigned long tick = tick_();
        if (!in_window(tick)) return;
        char line[160];
        std::snprintf(line, sizeof line,
                      "digest tick %lu frame %lu draws %u hash %016llx shape %016llx constants %016llx vertices %016llx",
                      tick, frames_, draws_, static_cast<unsigned long long>(frame_.whole()),
                      static_cast<unsigned long long>(frame_.shape.value),
                      static_cast<unsigned long long>(frame_.constants.value),
                      static_cast<unsigned long long>(frame_.vertices.value));
        log_(line);
    }

    // Takes the frame just ended as the detailed one when it is the first with enough draws, then logs the next few of
    // the waiting detail lines: a frame of six hundred draws all at once would overrun the log's queue.
    void log_detail() {
        constexpr int kLinesAFrame = 8;
        if (detail_wanted() && draws_ >= detail_draws_ && in_window(tick_())) {
            detail_taken_ = true;
            for (size_t i = 0; i < frame_detail_.size(); i++) {
                const DrawDetail& draw = frame_detail_[i];
                char start[160];
                // %lu, not %zu: the Vita's printf does not take the z
                std::snprintf(start, sizeof start,
                              "digest detail frame %lu draw %lu indices %u shape %016llx setup %016llx "
                              "vertices %016llx",
                              frames_, static_cast<unsigned long>(i), draw.index_count,
                              static_cast<unsigned long long>(draw.shape),
                              static_cast<unsigned long long>(draw.setup),
                              static_cast<unsigned long long>(draw.vertices));
                detail_lines_.push_back(std::string(start) + " pixel " + draw.pixel + " vertex " + draw.vertex);
            }
        }
        for (int i = 0; i < kLinesAFrame && !detail_lines_.empty(); i++) {
            log_(detail_lines_.front());
            detail_lines_.pop_front();
        }
    }

    gpu::Device* const inner_;
    const Window window_;
    const TickFn tick_;
    const LogFn log_;

    std::mutex ids_lock_;
    ContentIds textures_{ids_lock_}, shaders_{ids_lock_}, geometries_{ids_lock_};
    uint64_t targets_ = 0;  // textures made without data so far

    Parts frame_;           // of the calls since the last Present
    unsigned draws_ = 0;    // and how many of them drew
    unsigned long frames_ = 0;  // Present calls so far

    const unsigned detail_draws_;            // 0: no detail
    bool detail_taken_ = false;              // the detailed frame has been
    std::vector<DrawDetail> frame_detail_;   // the draws since the last Present, while detail is still wanted
    std::deque<std::string> detail_lines_;   // the detailed frame's lines not yet logged
};

// The digits at `at` into `value`, stepping over them; false when there are none or the number does not fit. (strtoul
// alone would also take leading spaces and a sign.)
bool read_tick(const char*& at, unsigned long& value) {
    if (*at < '0' || *at > '9') return false;
    char* end = nullptr;
    errno = 0;
    value = std::strtoul(at, &end, 10);
    at = end;
    return errno == 0;
}

}  // namespace

bool parse_window(const char* text, Window& out) {
    Window window;
    if (!read_tick(text, window.first) || *text++ != '-' || !read_tick(text, window.last)) return false;
    if (*text != '\0' || window.last < window.first) return false;
    out = window;
    return true;
}

gpu::Device* wrap(gpu::Device* inner, Window window, TickFn tick, LogFn log, unsigned detail_draws) {
    return new DigestDevice(inner, window, std::move(tick), std::move(log), detail_draws);
}

}  // namespace jet2::digest
