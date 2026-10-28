#pragma once
// The Direct3D recorder's packets (spec M18-D4.2): what the front hands the back for each call. A packet holds values
// and views, and names a host object only when that object never changes and outlives the packet (spec M18-D4.4): a
// VertexShaderState (retired through the recorder), or a texture level's immutable buffer.
//
// A view is a host pointer and a size, of bytes the packet's production reads:
//   - direct: the live bytes, read by the packet that runs inside its own call (`inline` mode, the oversize path);
//   - staged: the front's copy, in the packet's own payload in the ring (stage_packet below).
// Every body is a plain struct; two own something: TextureUploadPacket (a shared_ptr) and RetirePacket (a unique_ptr),
// which the consumer moves out of or destroys after the packet ran (packet_traits below says which).
#include <rhi/rhi.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <vector>

#include "xd3d8_back/capture_copy.h"
#include "xd3d8_back/d3d_layouts.h"
#include "xd3d8_back/packet_ring.h"
#include "xd3d8_back/render_state_ids.h"
#include "xd3d8_back/vertex_path.h"
#include "xd3d8_back/vertex_program.h"
#include "xd3d8_back/vertex_shader_state.h"

namespace xd3d8::detail {

enum class PacketType : uint16_t {
    Padding = kPaddingPacket,
    Snapshot,
    Draw,
    Immediate,
    TextureCreate,
    TextureUpload,
    TextureDestroy,
    OpenFrame,
    BeginPass,
    EndPass,
    Clear,
    Present,
    Transform,
    Material,
    Light,
    LightEnable,
    Viewport,
    VertexConstants,
    DeviceParams,
    ViewportConstants,
    Retire,
    Freeze,
    StateBatch,
    kCount,
};

struct View {
    const uint8_t* bytes = nullptr;
    uint32_t size = 0;
};

// One vertex of Begin/End: the attribute registers as they were when D3DVSDE_VERTEX (-1) was written. Before any write
// a vertex is white with no specular, at (0, 0, 0, 1). The front collects them (draws.cpp); End's packet carries them.
struct ImmediateVertex {
    float position[4] = {0, 0, 0, 1};
    float diffuse[4] = {1, 1, 1, 1};
    float specular[4] = {0, 0, 0, 0};
    float tex[4][2] = {};                 // TEXCOORD0-3 (registers 9-12)
};

// ---- The draw's state ----

// The 1,096 shadow bytes from 0x0019DEE0 (render_state_ids.h kSnapshotBytes), sent before the first draw after they
// changed, with the generation the front gave them and the pixel key's host inputs (draw_snapshot.h). Spec M24-D1: only
// the blocks that differ from the bytes the back holds travel (snapshot_delta.h): `blocks` names them, one bit each,
// and `bytes` holds them packed in block order (empty when only the host inputs changed).
struct SnapshotPacket {
    static constexpr PacketType kType = PacketType::Snapshot;
    uint64_t generation = 0;
    uint32_t host_inputs = 0;
    uint32_t blocks = 0;
    View bytes;
};

// What the front decided for one texture stage of a draw: the rhi texture it bound, and the size of the render target
// that texture's memory holds (0 for none; spec M8-D3), whose texel coordinates the back divides by it.
struct DrawStage {
    rhi::TextureId texture = 0;
    uint32_t target_width = 0, target_height = 0;
};

// How a draw ends after the front's binds: every stage that reads a texture is in `bound` (bit n), in stage order;
// when one of them samples the pass's own target, the draw stops at that stage (`feedback_stage`) after its appends and
// is not recorded, as today's submit() did (the feedback skip, spec M8-D3).
struct DrawBinds {
    uint8_t bound = 0;
    int8_t feedback_stage = -1;
    DrawStage stages[4];
};

// One of the four draw entries. The front has made every decision (spec M18-D4.1): the program or the FVF, the
// primitive and its conversion, the vertex range [lo, hi] and the count drawn, the pipeline and pixel key of its
// snapshot, the binds; the back produces the draw from these and the views.
struct DrawPacket {
    static constexpr PacketType kType = PacketType::Draw;
    const VertexShaderState* program = nullptr;   // a vertex-program draw; null for an FVF draw
    FvfInfo fvf;                                  // an FVF draw's layout
    DWORD vertex_shader = 0;                      // SetVertexShader's argument (fixed_function_program reads the FVF)
    rhi::PipelineState pipeline;                  // the snapshot's, before the pass's depth rule
    rhi::ProgramKey pixel_key;                    // the snapshot's pixel half (the vertex fields still default)
    rhi::Prim prim = rhi::Prim::TriangleList;
    PrimConversion conversion = PrimConversion::Direct;
    uint32_t stride = 0;
    uint32_t vertex_count = 0;                    // hi - lo + 1
    View vertices;                                // vertex_count * stride bytes from vertex lo (empty when resident)
    // Spec M18-D4.11: the same vertex_count * stride bytes where they lie in guest memory, a vertex buffer the game is not
    // writing: the back names them (rhi::resident_range) instead of copying them, and `vertices` stays empty, so staging
    // copies nothing for them. Null: the bytes are in `vertices`.
    const uint8_t* resident_vertices = nullptr;
    bool indexed = false;
    View indices;                                 // an indexed draw's index_count indices, as the guest gave them
    uint32_t index_count = 0;                     // indices (indexed) or vertices (not) the primitive is built from
    uint16_t smallest = 0;                        // the smallest index: vertex lo less the base vertex
    uint32_t count = 0;                           // the vertices or indices the draw records (drawable_count)
    ClipTarget target;                            // the bound target's size and depth scale
    bool gpu = false;                             // GPU vertex recording at the draw (vertex programs)
    bool pass_without_depth = false;              // the pass's target has colour and no depth (spec M8-D3)
    DrawBinds binds;
};

// End: the Begin/End vertices of an XYZRHW FVF (the game's 0x1C4), drawn pre-transformed.
struct ImmediatePacket {
    static constexpr PacketType kType = PacketType::Immediate;
    rhi::PipelineState pipeline;
    rhi::ProgramKey pixel_key;
    rhi::Prim prim = rhi::Prim::TriangleList;
    PrimConversion conversion = PrimConversion::Direct;
    View vertices;                                // vertex_count ImmediateVertex values
    uint32_t vertex_count = 0;
    uint32_t count = 0;
    ClipTarget target;
    bool pass_without_depth = false;
    DrawBinds binds;
};

// ---- Textures (render targets use the same three) ----

struct TextureCreatePacket {
    static constexpr PacketType kType = PacketType::TextureCreate;
    rhi::TextureId id = 0;
    rhi::TextureDesc desc;
};

// A whole level, converted on the front into an immutable buffer the frame list then shares (spec M18-D4.2).
struct TextureUploadPacket {
    static constexpr PacketType kType = PacketType::TextureUpload;
    rhi::TextureId id = 0;
    uint32_t mip = 0;
    std::shared_ptr<const std::vector<uint8_t>> pixels;
};

struct TextureDestroyPacket {
    static constexpr PacketType kType = PacketType::TextureDestroy;
    rhi::TextureId id = 0;
};

// ---- The frame ----

// The first command of a frame: the back acquires a recording, reserves it and begins frame `frame_number`.
struct OpenFramePacket {
    static constexpr PacketType kType = PacketType::OpenFrame;
    uint64_t frame_number = 0;
};

struct BeginPassPacket {
    static constexpr PacketType kType = PacketType::BeginPass;
    rhi::Target target;
};

struct EndPassPacket {
    static constexpr PacketType kType = PacketType::EndPass;
};

struct ClearPacket {
    static constexpr PacketType kType = PacketType::Clear;
    rhi::ClearOp op;
};

// Swap: the back ends the pass, presents and hands the frame over.
struct PresentPacket {
    static constexpr PacketType kType = PacketType::Present;
    uint64_t frame_number = 0;
};

// ---- The setters production reads (BackState) ----

struct TransformPacket {
    static constexpr PacketType kType = PacketType::Transform;
    uint32_t state = 0;
    D3DMATRIX matrix{};
};

struct MaterialPacket {
    static constexpr PacketType kType = PacketType::Material;
    D3DMATERIAL8 material{};
};

struct LightPacket {
    static constexpr PacketType kType = PacketType::Light;
    uint32_t index = 0;
    D3DLIGHT8 light{};
};

struct LightEnablePacket {
    static constexpr PacketType kType = PacketType::LightEnable;
    uint32_t index = 0;
    bool enabled = false;
};

// The viewport as SetViewport stored it, clipped to the target.
struct ViewportPacket {
    static constexpr PacketType kType = PacketType::Viewport;
    D3DVIEWPORT8 viewport{};
};

// SetVertexShaderConstant's rows, 16 bytes each, from row `first` (register + 96).
struct VertexConstantsPacket {
    static constexpr PacketType kType = PacketType::VertexConstants;
    uint32_t first = 0;
    uint32_t count = 0;
    View rows;
};

// Spec M24-D3: a run of SetTransform and SetVertexShaderConstant calls between two other packets, as one packet (the
// front sends it before any other packet, so the back sees every call in the original order). `records` is a byte
// stream of records, each a 4-byte kind and its fields, read with memcpy (no alignment is assumed):
//   kStateRecordTransform:        uint32 kind, uint32 state, D3DMATRIX (64 bytes), as TransformPacket
//   kStateRecordVertexConstants:  uint32 kind, uint32 first, uint32 count, count x 16 bytes, as VertexConstantsPacket
enum : uint32_t { kStateRecordTransform = 1, kStateRecordVertexConstants = 2 };
struct StateBatchPacket {
    static constexpr PacketType kType = PacketType::StateBatch;
    View records;
};

struct DeviceParamsPacket {
    static constexpr PacketType kType = PacketType::DeviceParams;
    DWORD multisample_type = kMultisampleNone;
};

// A vertex-program draw the front refused after today's code had written the viewport registers: the back writes them
// as today's code did, so the constant generation stays today's (spec M18-D4.1).
struct ViewportConstantsPacket {
    static constexpr PacketType kType = PacketType::ViewportConstants;
    float zscale = 0;
};

// A vertex shader DeleteVertexShader removed (spec M18-D4.4): freed once every earlier packet, every one that names it
// among them, has run.
struct RetirePacket {
    static constexpr PacketType kType = PacketType::Retire;
    std::unique_ptr<VertexShaderState> state;
};

// Spec M18-D4.11, the freeze: the game is about to write a vertex buffer that draws earlier in this frame named in
// place. `bytes` is the span [span, span + bytes.size) the draws named, staged before the Lock returned, so as it was;
// the back repoints those draws to an arena copy of it (rhi::FrameList::repoint_resident).
struct FreezePacket {
    static constexpr PacketType kType = PacketType::Freeze;
    const uint8_t* span = nullptr;
    View bytes;
};

// The views of a packet, which staging copies: each body type lists its own.
template <typename P, typename F>
void for_each_view(P&, F&&) {}
template <typename F>
void for_each_view(SnapshotPacket& p, F&& f) { f(p.bytes); }
template <typename F>
void for_each_view(DrawPacket& p, F&& f) {
    f(p.vertices);
    f(p.indices);
}
template <typename F>
void for_each_view(ImmediatePacket& p, F&& f) { f(p.vertices); }
template <typename F>
void for_each_view(VertexConstantsPacket& p, F&& f) { f(p.rows); }
template <typename F>
void for_each_view(FreezePacket& p, F&& f) { f(p.bytes); }
template <typename F>
void for_each_view(StateBatchPacket& p, F&& f) { f(p.records); }

// Whether a body owns something the consumer must destroy after the packet ran.
template <typename P>
constexpr bool packet_owns() {
    return !std::is_trivially_destructible_v<P>;
}
static_assert(packet_owns<TextureUploadPacket>() && packet_owns<RetirePacket>(), "the two owning bodies");
static_assert(!packet_owns<DrawPacket>() && !packet_owns<SnapshotPacket>() && !packet_owns<VertexConstantsPacket>(),
              "the bodies with views own nothing");

// The bytes a staged copy of `packet` takes in the ring: its body and every view's bytes, each view from a unit.
template <typename P>
size_t staged_bytes(const P& packet) {
    size_t payload = 0;
    // for_each_view takes a mutable body; the function given only reads the sizes.
    for_each_view(const_cast<P&>(packet), [&payload](View& v) {
        payload += (size_t(v.size) + PacketRing::kPacketUnit - 1) / PacketRing::kPacketUnit * PacketRing::kPacketUnit;
    });
    return PacketRing::packet_bytes(sizeof(P), payload);
}

// Writes `packet` into the ring with its views staged: their bytes copied into its payload the way `copy` says
// (capture_copy.h, --d3d-copy) and the views pointed there. False when it does not fit now (nothing is written). A packet
// that owns something is moved in.
template <typename P>
bool stage_packet(PacketRing& ring, P&& packet, CaptureCopy copy = CaptureCopy::Prefetch) {
    using Body = std::decay_t<P>;
    size_t payload_bytes = 0;
    for_each_view(packet, [&payload_bytes](View& v) {
        payload_bytes += (size_t(v.size) + PacketRing::kPacketUnit - 1) / PacketRing::kPacketUnit * PacketRing::kPacketUnit;
    });
    uint8_t* payload = nullptr;
    Body* body = ring.begin<Body>(uint16_t(Body::kType), payload_bytes, payload, std::forward<P>(packet));
    if (!body) return false;
    for_each_view(*body, [&payload, copy](View& v) {
        capture_copy(copy, payload, v.bytes, v.size);
        v.bytes = payload;
        payload += (size_t(v.size) + PacketRing::kPacketUnit - 1) / PacketRing::kPacketUnit * PacketRing::kPacketUnit;
    });
    ring.commit();
    return true;
}

// PLANTED, tests only (plan Task T2.7): writes `packet` into the ring with its views left pointing at the live bytes,
// as a packet that kept a pointer into front state would. Deferred mode then reads them a frame late, so the frame lists
// differ from inline mode's; the test proves that the comparison catches it. Never used outside the tests.
template <typename P>
bool stage_packet_unstaged(PacketRing& ring, P&& packet) {
    using Body = std::decay_t<P>;
    uint8_t* payload = nullptr;
    if (!ring.begin<Body>(uint16_t(Body::kType), 0, payload, std::forward<P>(packet))) return false;
    ring.commit();
    return true;
}

}  // namespace xd3d8::detail
