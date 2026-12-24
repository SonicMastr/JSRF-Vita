// The records of the ring: one for each gpu.h operation (Jet2 host/gpu.h, built from the user's clone) that the render
// thread must carry out. Recorder (encode.h) writes them, Player (decode.h) reads them.
//
// gpu.h: "every pointer is only valid during the call" (Draw's), so each pointer argument becomes either a copy of its
// bytes or a handle, a backend object that lives until its own release record has been played:
//
//   operation (gpu.h)            pointer                       in the record   why
//   CreateTexture (:97)          desc                          copied          caller's local
//                                initial[].data                bytes, staging  BC data is game memory, the rest
//                                                                              textures.cpp's temporaries (:522-556)
//   Release(Texture) (:98)       texture                       handle          backend object; freed when played
//   ClearColour (:99)            target                        handle
//                                rgba                          copied
//                                rects                         copied          device.cpp's local vector (D3DDevice_Clear)
//   ClearDepth (:100)            target                        handle
//   Copy (:101)                  to, from                      handles
//   Read (:104)                  texture                       handle
//                                pixels, width, height         address of a    the caller is blocked in drain() until
//                                                              ReadResult      the consumer has written them
//   CreateShader (:107)          source                        nothing         the device resolves it in the call,
//                                                                              which needs null on failure (design 3.2)
//   CreateGeometry (:111)        vertices, indices             bytes, staging  device.cpp's s_fetched and s_expanded,
//                                                                              overwritten by the next draw
//   Release(Geometry) (:113)     geometry                      handle
//   Submit (:115)                colour, depth, textures[],    handles
//                                shaders, geometry
//                                samplers, state, viewport,    copied          device.cpp's locals
//                                scissor, blend factor
//                                vertexConstants,              bytes, slot     s_programConstants/s_pixelConstants,
//                                pixelConstants                                overwritten by the next draw (:2576)
//                                vertices, indices             bytes, slot     s_fetched/s_expanded, as above
//   EndFrame (:130)              back                          handle
//
// Not recorded: Name, ShaderCached (always true) and Samples (1) are answered on the device layer's thread; SetHdr/
// SetHdrMetadata keep gpu.h's defaults (no HDR); Resize is a no-op (design table, section 1); DisplayHdr,
// FloatToBgra and ShaderCachePath are free functions.
//
// Addresses into the frame slot are used by the GPU as they are: sceGxmMapMemory maps memory at the same address for
// CPU and GPU (SDK reference, Graphics Internals Guide, section 3).
//
// Records are trivially copyable, 4-byte aligned (Ring aligns to 4), and begin with their RecordHeader.
#pragma once

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "gpu.h"
#include "run_pass.h"
#include "ring.h"
#include "texture_facts.h"

namespace jet2::gxm {

enum class RecordType : uint16_t {
    Padding = kPaddingType,
    Draw,
    ClearColour,
    ClearDepth,
    Copy,
    Read,
    CreateTexture,
    ReleaseTexture,
    CreateShader,
    ReleaseShader,
    CreateGeometry,
    ReleaseGeometry,
    EndFrame,
    Present,
    SetVSync,
    Shutdown,
    TextureScanned,
    Scanned,
};

// A pointer kept as words, so that records stay 4-byte aligned on a 64-bit PC. One word on the Vita.
template <class T>
class RecordPtr {
public:
    void set(T* pointer) { std::memcpy(words_, &pointer, sizeof pointer); }
    T* get() const {
        T* pointer;
        std::memcpy(&pointer, words_, sizeof pointer);
        return pointer;
    }

private:
    uint32_t words_[sizeof(T*) / sizeof(uint32_t)];
};

// Read's out-parameters, on the stack of the waiting caller.
struct ReadResult {
    std::vector<uint8_t>* pixels;
    UINT width = 0, height = 0;
    bool ok = false;
};

// gpu.h Submit(const Draw &) (:115; struct Draw :68). A draw is a head and, behind it, only what differs from the draw
// before it: the targets, viewport and scissor, state, blend factor and samplers are nearly always the same, and the
// player keeps them (DrawParts). In this order, each present only as its bit of `parts` or `texture_mask` or
// `sampler_mask` says:
//
//   kDrawTargets            colour, depth                                  DrawTargets
//   kDrawView               viewport, scissor                              DrawView
//   kDrawState              gpu::State (topology LINES for a strip)
//   kDrawBlend              blend factor                                   float[4]
//   texture_mask bit i      textures[i], lowest first                      RecordPtr<gpu::Texture>
//   sampler_mask bit i      samplers of the stages with a texture, lowest first; a stage with a texture and no bit keeps
//                           the sampler last sent for it
//   kDrawWholeConstants     the row check's second vertex block with every row (encode.h DrawInfo::check_rows)
//   kDrawPixelFacts         of the pixel constants, what the decisions read     PixelFacts
//   kDrawVertexAlpha        of the vertex constants, what they read             VertexAlphaFacts
//   kDrawRuns               the runs test of kept geometry (run_pass.h)         RunRequest, its rows, `room` DrawRange
//
// The last two are only for the decisions (decider.h), which the record's writer makes no part of: the pixel facts with
// the first record that reads a new pixel block with the game's constants, the vertex alpha with every draw whose
// program takes it from the constants. The decisions then change alpha, blend_off, blend_off_by_region and left_out
// in the record, in place, before the render thread may read it; of kDrawRuns they write the request's count and
// the ranges.
//
// "samplers of the stages with a texture: the others' are not looked at" (:72).
// Vertices, indices and constants are in the frame slot; they stay valid until the frame's fragment notification
// (SDK reference, Graphics Internals Guide 3.7: vertex data until vertex processing ends, uniform buffers read by the
// fragment program until fragment processing ends).
struct DrawRecord {
    RecordHeader header;
    uint8_t texture_mask;  // bit i: textures[i] is set
    uint8_t sampler_mask;  // bit i: a sampler for stage i follows
    uint8_t parts;         // kDrawTargets and the others
    uint8_t stencil_ref;
    // Of the slot's indices: SCE_GXM_INDEX_FORMAT_U32, else _U16; also part of the vertex program (its streams'
    // indexSource). For kept geometry the device knows its own.
    uint8_t index32;
    // Draw with the pixel program's variant without blur taps (programs.h blur_is_off, DrawSetup::without_blur), and of
    // that one the variant without the texture scale (scale_is_one). The device layer's thread decides both, from the
    // constants while they are still in cached memory. blend_off (below) was proven only by the region the draw can
    // read (region.h), which the census counts.
    uint8_t without_blur : 1, without_scale : 1, blend_off_by_region : 1;
    // left_out: the draw changes nothing, so the render thread does not play it (alpha.h kDrawsNothing); only what it
    // changes in the player's kept parts is taken. pixel_constants_given: the game gave pixel constants.
    uint8_t left_out : 1, pixel_constants_given : 1;
    uint8_t alpha;  // jet2::gxm::AlphaDecision (alpha.h), made by the device
    // Blending copies the source for this draw (alpha 1 everywhere, alpha.h): draw it opaque.
    uint8_t blend_off;
    RecordPtr<gpu::Shader> vertex_shader, pixel_shader;
    RecordPtr<gpu::Geometry> geometry;  // or null: vertices and indices below
    RecordPtr<const uint8_t> vertices;  // or null; sceGxmSetVertexStream
    RecordPtr<const uint8_t> indices;   // null with geometry; sceGxmDraw's indexData
    RecordPtr<const uint8_t> vertex_constants;  // b0, or null; a uniform buffer's base address
    RecordPtr<const uint8_t> pixel_constants;   // b1, or null
    uint32_t vertex_count;
    uint32_t index_count;  // sceGxmDraw's indexCount; kept geometry is drawn with its own (gpu_vulkan.cpp Submit)
    uint16_t stride;       // part of the vertex program (SceGxmVertexStream)
    uint16_t vertex_constant_bytes;
    uint16_t pixel_constant_bytes;
    uint16_t unused;
};

// DrawRecord::parts.
constexpr uint8_t kDrawTargets = 1, kDrawView = 2, kDrawState = 4, kDrawBlend = 8, kDrawWholeConstants = 16,
                  kDrawPixelFacts = 32, kDrawVertexAlpha = 64,
                  kDrawRuns = 128;

// PixelConstants (Jet2 shaders.cpp): the bytes of textureFactor.a, alphaReference.x and textureScale[0].
constexpr uint32_t kTextureFactorAlphaBytes = 316, kAlphaReferenceBytes = 320, kTextureScaleBytes = 336;

// What the decisions read of the game's pixel constants: each float as it is, or -1 where the constants end before it.
struct PixelFacts {
    uint32_t bytes;       // the game's pixelConstantBytes
    float factor;         // textureFactor.a
    float reference;      // alphaReference.x
    float scale[4][3];    // textureScale[stage].xyz
};
// Of a vertex program that takes its diffuse alpha from the constants (alpha.h constant_vertex_alpha and _input).
struct VertexAlphaFacts {
    float alpha;
    uint32_t input;   // jet2::gxm::AlphaInput
};

struct DrawTargets {
    RecordPtr<gpu::Texture> colour, depth;
};
struct DrawView {
    float viewport[4];  // x, y, width, height; depth 0 to 1
    RECT scissor;
};

// The parts of the last draw record, as the recorder sent them and as the player keeps them.
struct DrawParts {
    gpu::Texture* colour = nullptr;
    gpu::Texture* depth = nullptr;
    DrawView view{};
    gpu::State state{};
    float blend_factor[4] = {};
    gpu::Sampler samplers[4] = {};
};

constexpr uint32_t kMaxDrawRecordBytes = sizeof(DrawRecord) + sizeof(DrawTargets) + sizeof(DrawView) +
                                         sizeof(gpu::State) + 4 * sizeof(float) +
                                         4 * sizeof(RecordPtr<gpu::Texture>) + 4 * sizeof(gpu::Sampler) +
                                         sizeof(RecordPtr<const uint8_t>) + sizeof(PixelFacts) +
                                         sizeof(VertexAlphaFacts) + sizeof(RunRequest) +
                                         kMaxRunRows * kRunRowBytes + kMaxDrawRanges * sizeof(DrawRange);

// What a draw record holds besides what it changes in the kept parts.
struct DrawFound {
    gpu::Texture* textures[4];
    const uint8_t* whole_constants;   // or null
    const uint8_t* pixel_facts;       // where the record holds a PixelFacts (copy it out: 4-byte aligned), or null
    bool has_vertex_alpha;
    VertexAlphaFacts vertex_alpha;    // when has_vertex_alpha
    const uint8_t* runs;              // where the record holds a RunRequest (4-byte aligned), or null
};

// Reads a draw record: what it holds of the kept parts goes into `kept`, the rest into `found`.
inline void read_draw_record(const DrawRecord& r, DrawParts& kept, DrawFound& found) {
    const auto* at = reinterpret_cast<const uint8_t*>(&r + 1);
    const auto part = [&at](void* to, uint32_t size) {
        std::memcpy(to, at, size);
        at += size;
    };
    if (r.parts & kDrawTargets) {
        DrawTargets targets;
        part(&targets, sizeof targets);
        kept.colour = targets.colour.get();
        kept.depth = targets.depth.get();
    }
    if (r.parts & kDrawView) part(&kept.view, sizeof kept.view);
    if (r.parts & kDrawState) part(&kept.state, sizeof kept.state);
    if (r.parts & kDrawBlend) part(kept.blend_factor, sizeof kept.blend_factor);
    for (uint32_t i = 0; i < 4; i++) {
        found.textures[i] = nullptr;
        if (!(r.texture_mask & (1u << i))) continue;
        RecordPtr<gpu::Texture> texture;
        part(&texture, sizeof texture);
        found.textures[i] = texture.get();
    }
    for (uint32_t i = 0; i < 4; i++)
        if (r.sampler_mask & (1u << i)) part(&kept.samplers[i], sizeof kept.samplers[i]);
    found.whole_constants = nullptr;
    if (r.parts & kDrawWholeConstants) {
        RecordPtr<const uint8_t> whole;
        part(&whole, sizeof whole);
        found.whole_constants = whole.get();
    }
    found.pixel_facts = nullptr;
    if (r.parts & kDrawPixelFacts) {
        found.pixel_facts = at;
        at += sizeof(PixelFacts);
    }
    found.has_vertex_alpha = (r.parts & kDrawVertexAlpha) != 0;
    if (found.has_vertex_alpha) part(&found.vertex_alpha, sizeof found.vertex_alpha);
    found.runs = (r.parts & kDrawRuns) != 0 ? at : nullptr;
}

// What a scan of a texture or mesh found, on its way into the object's alpha facts (decider.h): applied in the order of
// the records, then deleted.
struct ScanResult {
    virtual ~ScanResult() = default;
    virtual void apply() = 0;
};
struct ScannedRecord {
    RecordHeader header;
    RecordPtr<ScanResult> result;
};

// Completes the records that need it, in place, before the render thread may read them (decider.h).
class RecordCompleter {
public:
    virtual void complete(RecordHeader* record) = 0;

protected:
    ~RecordCompleter() = default;
};

// gpu.h ClearColour (:99). `all` when rects was null; otherwise `count` RECTs follow. Longer lists are several records.
struct ClearColourRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> target;
    float rgba[4];
    uint32_t all;
    uint32_t count;
};
constexpr uint32_t kMaxClearRects = 32;

// gpu.h ClearDepth (:100). z is reversed: 0 is far (device.cpp:264).
struct ClearDepthRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> target;
    float z;
    uint8_t depth, stencil, stencil_value, unused;
};

// gpu.h Copy (:101).
struct CopyRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> to, from;
};

// gpu.h Read (:104).
struct ReadRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> texture;
    RecordPtr<ReadResult> result;
};

// gpu.h CreateTexture (:97). data: a staging block of texture_data_bytes(desc) bytes (texture_data.h), or null without
// initial data. The sink releases it.
struct CreateTextureRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> texture;
    RecordPtr<uint8_t> data;
    gpu::TextureDesc desc;
};

// gpu.h Release(Texture *) (:98) and Release(Geometry *) (:113), and the release of a shader, which gpu.h does not
// have (for the device's teardown).
struct ReleaseTextureRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> texture;
};
struct ReleaseShaderRecord {
    RecordHeader header;
    RecordPtr<gpu::Shader> shader;
};
struct ReleaseGeometryRecord {
    RecordHeader header;
    RecordPtr<gpu::Geometry> geometry;
};

// gpu.h CreateShader (:107): the shader patcher is the render thread's.
struct CreateShaderRecord {
    RecordHeader header;
    RecordPtr<gpu::Shader> shader;
    uint16_t attributes;
    uint16_t stage;  // gpu::Stage
};

// gpu.h CreateGeometry (:111). block: a staging block holding stride * vertex_count bytes of vertices (a multiple of 4,
// as they are floats) and then index_count 32-bit indices. The sink releases it.
struct CreateGeometryRecord {
    RecordHeader header;
    RecordPtr<gpu::Geometry> geometry;
    RecordPtr<uint8_t> block;
    uint32_t stride, vertex_count, index_count;
};

// gpu.h EndFrame (:130). The frame's last scene: the sink's notification for this frame's slot goes with its end
// (sceGxmEndScene's fragmentNotification, Graphics Internals Guide 3.7).
struct EndFrameRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> back;
    uint32_t width, height;
    // the frame's draws the device did not record, since they draw nothing (alpha.h), for the census
    uint32_t left_out_draws, left_out_indices;
    // the kept meshes holding triangle cells (region.h) and the bytes of their cells, for the census
    uint32_t cells_meshes, cells_bytes;
};

// What a texture's scan found (texture_facts.h), for the census; recorded only while it is wanted.
struct TextureScannedRecord {
    RecordHeader header;
    RecordPtr<gpu::Texture> texture;
    TextureFacts facts;
};

// gpu.h Present (:131; sceGxmDisplayQueueAddEntry, Graphics Internals Guide 3.8). Ends the frame.
struct PresentRecord {
    RecordHeader header;
};

// gpu.h SetVSync (:132): read by the display callback; recorded so it applies from the right frame.
struct SetVSyncRecord {
    RecordHeader header;
    uint32_t on;
};

// The last record.
struct ShutdownRecord {
    RecordHeader header;
};

// Every record is a plain 4-byte-aligned block of whole words.
template <class Record>
constexpr bool kIsRecord = std::is_trivially_copyable<Record>::value && alignof(Record) <= 4 && sizeof(Record) % 4 == 0;
static_assert(kIsRecord<DrawRecord> && kIsRecord<DrawTargets> && kIsRecord<DrawView> && kIsRecord<gpu::State> &&
                  kIsRecord<gpu::Sampler> && kIsRecord<PixelFacts> && kIsRecord<VertexAlphaFacts> &&
                  kIsRecord<ScannedRecord> && kIsRecord<ClearColourRecord> && kIsRecord<RECT>,
              "");
static_assert(kIsRecord<ClearDepthRecord> && kIsRecord<CopyRecord> && kIsRecord<ReadRecord>, "");
static_assert(kIsRecord<CreateTextureRecord> && kIsRecord<ReleaseTextureRecord> && kIsRecord<CreateShaderRecord>, "");
static_assert(kIsRecord<ReleaseShaderRecord> && kIsRecord<CreateGeometryRecord> && kIsRecord<ReleaseGeometryRecord>, "");
static_assert(kIsRecord<TextureScannedRecord>, "");
static_assert(kIsRecord<EndFrameRecord> && kIsRecord<PresentRecord> && kIsRecord<SetVSyncRecord> &&
                  kIsRecord<ShutdownRecord>,
              "");
// gpu.h compares these as bytes: copied as they are.
static_assert(sizeof(gpu::State) == 24 && sizeof(gpu::Sampler) == 32, "gpu.h's State and Sampler have changed");
// On the Vita (32-bit pointers) a draw's head is 56 bytes, and a draw like the one before with one texture is 60.
static_assert(sizeof(void*) != 4 || (sizeof(DrawRecord) == 56 && kMaxDrawRecordBytes == 872), "");

}  // namespace jet2::gxm
