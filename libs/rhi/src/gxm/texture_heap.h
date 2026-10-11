#pragma once
#include <rhi/rhi.h>
#include <rhi/gxm_diagnostic.h>
#include <array>
#include <optional>

namespace rhi::gxm {
constexpr uint32_t kTexturePoolBytes = GxmTextureBudget{}.bytes, kMaxTextureImages = GxmTextureBudget{}.images;
std::string texture_budget_error(const GxmTextureBudget&);
bool manual_texture_filter(const Sampler& sampler);
struct TextureSampling {
    std::array<float,4> size{}, filters{}, addressing{};
};
TextureSampling texture_sampling(const TextureDesc&, const Sampler&);
bool compressed_texture(TextureFormat);
bool valid_texture_desc(const TextureDesc&);
struct TextureImage {
    TextureId id = 0;
    TextureDesc desc{};
    uint32_t offset = 0, row_bytes = 0, bytes = 0;
    uint64_t last_fragment = 0;
    bool current = true;
    uint32_t stencil_offset = 0; // Within the image; only DF32/S8 target storage.
};
struct TextureWrite {
    TextureImage image;
    // None initializes a new image to zero; otherwise this is an index into
    // the frame's updates, including separately owned pixel bursts (M16-D8).
    std::optional<size_t> update;
    bool copy_on_write = false;
    std::optional<uint32_t> copy_source = std::nullopt;
    uint32_t replaced_mip = 0;
};
struct TextureMipLayout {
    uint32_t offset = 0, row_bytes = 0, bytes = 0;
    uint32_t storage_width = 0, storage_height = 0;
};
TextureMipLayout texture_mip_layout(const TextureDesc&, uint32_t mip);
// Initialize a revision in the pool, preserving unchanged mips on COW.
// Returns bytes copied from the old native revision; other bytes are zeroed.
uint32_t initialize_texture_revision(const TextureWrite&, void* pool);
// Copy an admitted whole-mip upload directly into its native storage.
// Compressed blocks are reordered, never decoded or expanded.
void copy_texture_pixels(const TextureImage&, const void* source, void* destination, uint32_t mip = 0);
using TextureDraw = std::array<std::optional<TextureImage>, 4>;
struct TexturePass {
    std::optional<TextureImage> color, depth;
};
struct TexturePlan {
    std::vector<TextureWrite> writes;
    std::vector<TextureDraw> draws;
    std::vector<TexturePass> passes; // BeginPass order; back-buffer entries are empty.
};
bool texture_plan_fits(const TexturePlan&, uint32_t capacity);
enum class TextureFailure { None, Invalid, BudgetExceeded };

// Pure allocation/retirement plan. Copy this heap before device preparation;
// commit the copy only after every resource/program admits the whole frame.
class TextureHeap {
public:
    explicit TextureHeap(uint32_t bytes = kTexturePoolBytes, uint32_t images = kMaxTextureImages,
                         bool census_peaks = false)
        : capacity_(bytes), image_limit_(images), census_peaks_(census_peaks) {}
    bool prepare(const FrameList& frame, uint64_t serial, uint64_t completed,
                 TexturePlan& out, std::string& err, TextureFailure* failure = nullptr);
    void retire(uint64_t completed);
    uint32_t resident_bytes() const;
    size_t resident_images() const { return images_.size(); }
    const std::vector<TextureImage>& image_records() const { return images_; }
    // Observer-only high water, including creates destroyed within one frame.
    // Disabled in the device path to avoid additional allocation-time walks.
    uint32_t peak_bytes() const { return peak_bytes_; }
    uint32_t peak_extent() const { return peak_extent_; }
    size_t peak_images() const { return peak_images_; }
private:
    std::optional<TextureImage> allocate(TextureId id, const TextureDesc& desc);
    TextureImage* find(uint32_t offset);
    uint32_t capacity_, image_limit_;
    bool census_peaks_;
    uint32_t peak_bytes_ = 0, peak_extent_ = 0;
    size_t peak_images_ = 0;
    uint64_t serial_ = 0, completed_ = 0;
    detail::TextureTable table_;
    std::unordered_map<TextureId, uint32_t> current_;
    std::vector<TextureImage> images_; // Sorted by offset; holes coalesce implicitly.
};
} // namespace rhi::gxm
