// The records of the call ring (spec M30-D3): one for each recorded Direct3D call, and the two the game thread adds
// for them (the state words that differ, and the draw's action).
//
// A record starts with the ring's header (gxm/ring.h; type 0 is the ring's padding) and holds copies of the call's
// arguments. Some have a tail of bytes after it (what a pointer argument pointed at). The size in the header is a
// multiple of 4. A record is copied into and out of the ring with memcpy: the ring's memory is only 4-byte aligned, and
// a test host's pointers are 8 bytes.
//
// The engine does not know Jet2's structures: a light, a material, a viewport and the clear rectangles are bytes whose
// size the entry point passes (sizes.h).
#pragma once

#include <stdint.h>

#include "../gxm/ring.h"

namespace jet2::calls {

enum class RecordType : uint16_t {
    kContext = 1,
    kDrawVertices,
    kDrawIndexedVertices,
    kDrawVerticesUP,
    kBegin,
    kVertexData2f,
    kVertexData4f,
    kEnd,
    kSetTransform,
    kSetTexture,
    kSetStreamSource,
    kSetIndices,
    kSetVertexShader,
    kSetVertexShaderConstant,
    kSetShaderConstantMode,
    kSetLight,
    kLightEnable,
    kSetMaterial,
    kSetViewport,
    kClear,
    kBackdrop,
    kEndScene,
    kPixelShader,
    kLockVertexBuffer,
    kDrawIndexedVerticesUP,
    kBindTargets,
    kPresentFrame,
    kFrameFlags,
    kTicks,
    kShrinkScene,
    kBoostPicture,
    kReleaseSurface,
    kStateRuns,
    kDrawMesh,
    kKeepBegin,
    kKeepEnd,
    kRepeat,
    kRecordTypes   // one past the last
};

constexpr uint32_t kRecordTypeCount = static_cast<uint32_t>(RecordType::kRecordTypes);

using gxm::RecordHeader;

// Each record says its own type. The engine writes the header when it writes the record into the ring.

// The words of the state arrays that changed (spec M30-D4): the runs of one flush, in one record. The tail: for each run
// the word first | count << 16, then its count words from word `first` of the index space (StateShadow::write_runs).
struct StateRuns {
    static constexpr RecordType kType = RecordType::kStateRuns;
    RecordHeader header;
};

// The action being drawn, as the game thread saw it (spec M30-D6).
struct Context {
    static constexpr RecordType kType = RecordType::kContext;
    RecordHeader header;
    int32_t action;
    void* vtable;
    void* object;
};

// A draw's `caller` is the game's code that asked for it, which the verifier's log names.
struct DrawVertices {
    static constexpr RecordType kType = RecordType::kDrawVertices;
    RecordHeader header;
    uint32_t type, first, count;
    void* caller;
};

struct DrawIndexedVertices {
    static constexpr RecordType kType = RecordType::kDrawIndexedVertices;
    RecordHeader header;
    uint32_t type, count;
    const void* indices;   // the game's memory, not copied: the game announces what it rewrites (spec M30-D8)
    void* caller;
};

// jet2_draw_mesh's calls in one (spec m48): SetStreamSource(0, vertices, stride) unless vertices is
// null, SetIndices(indices, 0) unless indices is null, then DrawIndexedVertices(type, count, at). A null one is what the
// device layer has already.
struct DrawMesh {
    static constexpr RecordType kType = RecordType::kDrawMesh;
    RecordHeader header;
    uint32_t type, count;
    const void* at;
    void* caller;
    void* vertices;
    uint32_t stride;
    void* indices;
};

// The tail: count * stride bytes of vertices.
struct DrawVerticesUP {
    static constexpr RecordType kType = RecordType::kDrawVerticesUP;
    RecordHeader header;
    uint32_t type, count, stride;
    void* caller;
};

struct Begin {
    static constexpr RecordType kType = RecordType::kBegin;
    RecordHeader header;
    uint32_t type;
};

struct VertexData2f {
    static constexpr RecordType kType = RecordType::kVertexData2f;
    RecordHeader header;
    int32_t index;
    float a, b;
};

struct VertexData4f {
    static constexpr RecordType kType = RecordType::kVertexData4f;
    RecordHeader header;
    int32_t index;
    float a, b, c, d;
};

struct End {
    static constexpr RecordType kType = RecordType::kEnd;
    RecordHeader header;
    void* caller;
};

// The tail: the matrix, 64 bytes.
struct SetTransform {
    static constexpr RecordType kType = RecordType::kSetTransform;
    RecordHeader header;
    uint32_t state;
};

struct SetTexture {
    static constexpr RecordType kType = RecordType::kSetTexture;
    RecordHeader header;
    uint32_t stage;
    void* texture;
};

struct SetStreamSource {
    static constexpr RecordType kType = RecordType::kSetStreamSource;
    RecordHeader header;
    uint32_t stream;
    void* buffer;
    uint32_t stride;
};

struct SetIndices {
    static constexpr RecordType kType = RecordType::kSetIndices;
    RecordHeader header;
    void* indices;
    uint32_t base;
};

struct SetVertexShader {
    static constexpr RecordType kType = RecordType::kSetVertexShader;
    RecordHeader header;
    uint32_t handle;
};

// The tail: count * 16 bytes, count registers of four floats.
struct SetVertexShaderConstant {
    static constexpr RecordType kType = RecordType::kSetVertexShaderConstant;
    RecordHeader header;
    int32_t index;
    uint32_t count;
};

struct SetShaderConstantMode {
    static constexpr RecordType kType = RecordType::kSetShaderConstantMode;
    RecordHeader header;
    uint32_t mode;
};

// The tail: `bytes` bytes, the light.
struct SetLight {
    static constexpr RecordType kType = RecordType::kSetLight;
    RecordHeader header;
    uint32_t index, bytes;
};

struct LightEnable {
    static constexpr RecordType kType = RecordType::kLightEnable;
    RecordHeader header;
    uint32_t index, enable;
};

// The tail: `bytes` bytes, the material.
struct SetMaterial {
    static constexpr RecordType kType = RecordType::kSetMaterial;
    RecordHeader header;
    uint32_t bytes;
};

// The tail: `bytes` bytes, the viewport.
struct SetViewport {
    static constexpr RecordType kType = RecordType::kSetViewport;
    RecordHeader header;
    uint32_t bytes;
};

// The tail: rect_bytes bytes of rectangles (0 for no rectangles).
struct Clear {
    static constexpr RecordType kType = RecordType::kClear;
    RecordHeader header;
    uint32_t count, flags, colour;
    float z;
    uint32_t stencil;
    uint32_t rect_bytes;
};

struct Backdrop {
    static constexpr RecordType kType = RecordType::kBackdrop;
    RecordHeader header;
    int32_t on;
};

struct EndScene {
    static constexpr RecordType kType = RecordType::kEndScene;
    RecordHeader header;
};

// The pixel shader of the device layer is this definition now (spec M30-D5).
struct PixelShader {
    static constexpr RecordType kType = RecordType::kPixelShader;
    RecordHeader header;
    const void* definition;
};

// A dynamic vertex buffer's lock (spec M30-D13): the game has its pointer already, and the replay calls Jet2's function
// for the device layer's note that the memory is written.
struct LockVertexBuffer {
    static constexpr RecordType kType = RecordType::kLockVertexBuffer;
    RecordHeader header;
    void* buffer;
    uint32_t offset;
};

// The two targets SetRenderTarget bound (spec M30-D14). The game thread has counted the references already.
struct BindTargets {
    static constexpr RecordType kType = RecordType::kBindTargets;
    RecordHeader header;
    void* colour;
    void* depth;
};

// A dynamic buffer's indexed draw, with its bytes (spec M30-D13). The tail: count 16-bit indices, counted from the
// first vertex copied, padded to a multiple of 4 bytes, then vertex_bytes bytes of vertices.
struct DrawIndexedVerticesUP {
    static constexpr RecordType kType = RecordType::kDrawIndexedVerticesUP;
    RecordHeader header;
    uint32_t type, count, stride, vertex_bytes;
    void* caller;
};

// The device's part of Jet2's Present (spec M30-D18): Swap writes it, runs the game part itself and goes on.
struct PresentFrame {
    static constexpr RecordType kType = RecordType::kPresentFrame;
    RecordHeader header;
};

// The menu and stage flags that the frame's game part computed, for the next frame's draws (spec M30-D19).
struct FrameFlags {
    static constexpr RecordType kType = RecordType::kFrameFlags;
    RecordHeader header;
    uint8_t menu, stage;
    uint16_t unused;
};

// The ticks of the game's logic, when they changed, for the frame digest (spec M30-D19).
struct Ticks {
    static constexpr RecordType kType = RecordType::kTicks;
    RecordHeader header;
    uint32_t ticks;
};

// The boost's small picture (HostShrinkScene): two textures the game keeps while a stage runs.
struct ShrinkScene {
    static constexpr RecordType kType = RecordType::kShrinkScene;
    RecordHeader header;
    void* from;
    void* to;
};

// The boost's picture in one draw (HostBoostPicture): three textures the game keeps while a stage runs, and the
// numbers of this frame's two quads (boost_picture.h). The matrix is copied: it is the game's.
struct BoostPicture {
    static constexpr RecordType kType = RecordType::kBoostPicture;
    RecordHeader header;
    void* bump;
    void* ghost;
    void* scene;
    float fade;
    uint32_t alpha;
    float depth;
    uint32_t address;
    float matrix[4];
};

// The last reference to a texture's surface that SetRenderTarget replaced (spec M30-D14). The game thread has let go of
// the texture already, so the replay only deletes the surface's header.
struct ReleaseSurface {
    static constexpr RecordType kType = RecordType::kReleaseSurface;
    RecordHeader header;
    void* surface;
};

// An object of a list is kept (spec M73, repeat.h): the records from here to KeepEnd are copied by the device thread.
// With `compare`, they are instead compared with the ones kept before, world matrices apart.
struct KeepBegin {
    static constexpr RecordType kType = RecordType::kKeepBegin;
    RecordHeader header;
    uint32_t compare;
};

struct KeepEnd {
    static constexpr RecordType kType = RecordType::kKeepEnd;
    RecordHeader header;
};

// The kept records played once more, with the tail's `count` matrices in place of their world matrices, in order. The
// tail: count * 64 bytes.
struct Repeat {
    static constexpr RecordType kType = RecordType::kRepeat;
    RecordHeader header;
    uint32_t count;
};

// The records' struct names by type, for the line of records by type (report.h). 0 is the ring's padding, which is never
// counted.
constexpr const char* kRecordNames[] = {
    "padding", "Context", "DrawVertices", "DrawIndexedVertices", "DrawVerticesUP", "Begin",
    "VertexData2f", "VertexData4f", "End", "SetTransform", "SetTexture", "SetStreamSource", "SetIndices",
    "SetVertexShader", "SetVertexShaderConstant", "SetShaderConstantMode", "SetLight", "LightEnable", "SetMaterial",
    "SetViewport", "Clear", "Backdrop", "EndScene", "PixelShader", "LockVertexBuffer", "DrawIndexedVerticesUP",
    "BindTargets", "PresentFrame", "FrameFlags", "Ticks", "ShrinkScene", "BoostPicture", "ReleaseSurface",
    "StateRuns", "DrawMesh", "KeepBegin", "KeepEnd", "Repeat",
};
static_assert(sizeof kRecordNames / sizeof kRecordNames[0] == kRecordTypeCount, "a name for every record type");

// The bytes the indices of a DrawIndexedVerticesUP take in its tail.
constexpr uint64_t padded_index_bytes(uint32_t count) {
    return (uint64_t(count) * sizeof(uint16_t) + 3) & ~uint64_t(3);
}

// A record's size in the ring: its fixed part and its tail, up to a multiple of 4.
constexpr uint64_t record_size(uint32_t record_bytes, uint64_t tail_bytes) {
    return (uint64_t(record_bytes) + tail_bytes + 3) & ~uint64_t(3);
}

static_assert(static_cast<int>(RecordType::kRecordTypes) == 38, "37 record types");

template <class... Record>
constexpr bool sizes_are_multiples_of_four() {
    return ((sizeof(Record) % 4 == 0) && ...);
}
static_assert(sizes_are_multiples_of_four<Context, DrawVertices, DrawIndexedVertices, DrawVerticesUP, Begin,
                                          VertexData2f, VertexData4f, End, SetTransform, SetTexture, SetStreamSource,
                                          SetIndices, SetVertexShader, SetVertexShaderConstant, SetShaderConstantMode,
                                          SetLight, LightEnable, SetMaterial, SetViewport, Clear, Backdrop, EndScene,
                                          PixelShader, LockVertexBuffer, BindTargets, DrawIndexedVerticesUP,
                                          PresentFrame, FrameFlags, Ticks, ShrinkScene, BoostPicture, ReleaseSurface,
                                          StateRuns, DrawMesh, KeepBegin, KeepEnd, Repeat>(),
              "a record's size is a multiple of 4");

}  // namespace jet2::calls
