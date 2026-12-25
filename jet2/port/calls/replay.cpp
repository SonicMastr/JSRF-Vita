#include "replay.h"

#include <assert.h>

#include <atomic>

#include "device_layer.h"
#include "device_side.h"
#include "kept_records.h"
#include "sizes.h"
#include "state_words.h"

namespace jet2::calls {
namespace {

// Written by the thread that holds the device layer (spec M30-D7).
int32_t s_action = -1;
void* s_vtable = nullptr;
void* s_object = nullptr;
void* s_caller = nullptr;
uint32_t s_draws = 0;
uint32_t s_ticks = 0;
KeptRecords s_kept;   // an object to play again (spec M73)
std::atomic<uint32_t> s_differing{0};

// A record read as its type, and the bytes that follow it in the ring.
template <class Record>
const Record& as(const RecordHeader& header) {
    return reinterpret_cast<const Record&>(header);
}
template <class Record>
const void* tail_of(const Record& record) {
    return reinterpret_cast<const uint8_t*>(&record) + sizeof record;
}
// The same, or null when the record carries none (the game passed a null pointer).
template <class Record>
const void* tail_or_null(const Record& record, uint32_t bytes) {
    return bytes != 0 ? tail_of(record) : nullptr;
}

// The kept object's records once more, with the given matrices in place of its world matrices.
__attribute__((noinline)) void play_repeat(const Repeat& repeat) {
    const uint8_t* matrix = static_cast<const uint8_t*>(tail_of(repeat));
    uint32_t left = repeat.count;
    s_kept.for_each([&](const RecordHeader& record) {
        if (static_cast<RecordType>(record.type) == RecordType::kSetTransform &&
            as<SetTransform>(record).state == kWorldState) {
            assert(left > 0);
            jet2dev_D3DDevice_SetTransform(kWorldState, matrix);
            matrix += kMatrixBytes;
            left--;
            return;
        }
        play(record);
    });
}

}  // namespace

void play(const RecordHeader& header) {
    // copied or compared before it is played: playing changes nothing in it
    if (s_kept.open() && static_cast<RecordType>(header.type) != RecordType::kKeepEnd) s_kept.add(header);
    switch (static_cast<RecordType>(header.type)) {
    case RecordType::kStateRuns: {
        const StateRuns& r = as<StateRuns>(header);
        apply_state_runs(static_cast<const uint32_t*>(tail_of(r)), (header.size - sizeof r) / 4, jet2dev_RenderState,
                         &jet2dev_TextureState[0][0], jet2dev_D3DDevice_SetTexture);
        break;
    }
    case RecordType::kContext: {
        const Context& r = as<Context>(header);
        play_context(r.action, r.vtable, r.object);
        break;
    }
    case RecordType::kDrawVertices: {
        const DrawVertices& r = as<DrawVertices>(header);
        const PlayedDraw draw(r.caller);
        jet2dev_D3DDevice_DrawVertices(r.type, r.first, r.count);
        break;
    }
    case RecordType::kDrawIndexedVertices: {
        const DrawIndexedVertices& r = as<DrawIndexedVertices>(header);
        const PlayedDraw draw(r.caller);
        jet2dev_D3DDevice_DrawIndexedVertices(r.type, r.count, r.indices);
        break;
    }
    case RecordType::kDrawMesh: {
        const DrawMesh& r = as<DrawMesh>(header);
        if (r.vertices) jet2dev_D3DDevice_SetStreamSource(0, r.vertices, r.stride);
        if (r.indices) jet2dev_D3DDevice_SetIndices(r.indices, 0);
        const PlayedDraw draw(r.caller);
        jet2dev_D3DDevice_DrawIndexedVertices(r.type, r.count, r.at);
        break;
    }
    case RecordType::kDrawVerticesUP: {
        const DrawVerticesUP& r = as<DrawVerticesUP>(header);
        const PlayedDraw draw(r.caller);
        jet2dev_D3DDevice_DrawVerticesUP(r.type, r.count, tail_of(r), r.stride);
        break;
    }
    case RecordType::kBegin:
        jet2dev_D3DDevice_Begin(as<Begin>(header).type);
        break;
    case RecordType::kVertexData2f: {
        const VertexData2f& r = as<VertexData2f>(header);
        jet2dev_D3DDevice_SetVertexData2f(r.index, r.a, r.b);
        break;
    }
    case RecordType::kVertexData4f: {
        const VertexData4f& r = as<VertexData4f>(header);
        jet2dev_D3DDevice_SetVertexData4f(r.index, r.a, r.b, r.c, r.d);
        break;
    }
    case RecordType::kEnd: {
        const PlayedDraw draw(as<End>(header).caller);
        jet2dev_D3DDevice_End();
        break;
    }
    case RecordType::kSetTransform: {
        const SetTransform& r = as<SetTransform>(header);
        jet2dev_D3DDevice_SetTransform(r.state, tail_of(r));
        break;
    }
    case RecordType::kSetTexture: {
        const SetTexture& r = as<SetTexture>(header);
        jet2dev_D3DDevice_SetTexture(r.stage, r.texture);
        break;
    }
    case RecordType::kSetStreamSource: {
        const SetStreamSource& r = as<SetStreamSource>(header);
        jet2dev_D3DDevice_SetStreamSource(r.stream, r.buffer, r.stride);
        break;
    }
    case RecordType::kSetIndices: {
        const SetIndices& r = as<SetIndices>(header);
        jet2dev_D3DDevice_SetIndices(r.indices, r.base);
        break;
    }
    case RecordType::kSetVertexShader:
        jet2dev_D3DDevice_SetVertexShader(as<SetVertexShader>(header).handle);
        break;
    case RecordType::kSetVertexShaderConstant: {
        const SetVertexShaderConstant& r = as<SetVertexShaderConstant>(header);
        jet2dev_D3DDevice_SetVertexShaderConstant(r.index, tail_of(r), r.count);
        break;
    }
    case RecordType::kSetShaderConstantMode:
        jet2dev_D3DDevice_SetShaderConstantMode(as<SetShaderConstantMode>(header).mode);
        break;
    case RecordType::kSetLight: {
        const SetLight& r = as<SetLight>(header);
        jet2dev_D3DDevice_SetLight(r.index, tail_or_null(r, r.bytes));
        break;
    }
    case RecordType::kLightEnable: {
        const LightEnable& r = as<LightEnable>(header);
        jet2dev_D3DDevice_LightEnable(r.index, static_cast<int32_t>(r.enable));
        break;
    }
    case RecordType::kSetMaterial: {
        const SetMaterial& r = as<SetMaterial>(header);
        jet2dev_D3DDevice_SetMaterial(tail_or_null(r, r.bytes));
        break;
    }
    case RecordType::kSetViewport: {
        const SetViewport& r = as<SetViewport>(header);
        jet2dev_D3DDevice_SetViewport(tail_or_null(r, r.bytes));
        break;
    }
    case RecordType::kClear: {
        const Clear& r = as<Clear>(header);
        jet2dev_D3DDevice_Clear(r.count, tail_or_null(r, r.rect_bytes), r.flags, r.colour, r.z, r.stencil);
        break;
    }
    case RecordType::kBackdrop:
        jet2dev_HostBackdrop(as<Backdrop>(header).on);
        break;
    case RecordType::kEndScene:
        jet2dev_HostEndScene();
        break;
    case RecordType::kPixelShader:
        jet2dev_set_pixel_shader(as<PixelShader>(header).definition);
        break;
    case RecordType::kBindTargets: {
        const BindTargets& r = as<BindTargets>(header);
        jet2dev_bind_targets(r.colour, r.depth);
        break;
    }
    case RecordType::kLockVertexBuffer: {
        const LockVertexBuffer& r = as<LockVertexBuffer>(header);
        uint8_t* unused;   // the game has had its pointer since the record was made
        jet2dev_D3DVertexBuffer_Lock(r.buffer, r.offset, 0, &unused, 0);
        break;
    }
    case RecordType::kDrawIndexedVerticesUP: {
        const DrawIndexedVerticesUP& r = as<DrawIndexedVerticesUP>(header);
        const uint8_t* tail = static_cast<const uint8_t*>(tail_of(r));
        const PlayedDraw draw(r.caller);
        jet2dev_D3DDevice_DrawIndexedVerticesUP(r.type, r.count, tail, tail + padded_index_bytes(r.count), r.stride);
        break;
    }
    case RecordType::kPresentFrame:
        jet2dev_present(JET2_PRESENT_DEVICE);
        break;
    case RecordType::kFrameFlags: {
        const FrameFlags& r = as<FrameFlags>(header);
        jet2dev_frame_flags(r.menu, r.stage);
        break;
    }
    case RecordType::kTicks:
        play_ticks(as<Ticks>(header).ticks);
        break;
    case RecordType::kShrinkScene: {
        const ShrinkScene& r = as<ShrinkScene>(header);
        jet2dev_HostShrinkScene(r.from, r.to);
        break;
    }
    case RecordType::kBoostPicture: {
        const BoostPicture& r = as<BoostPicture>(header);
        jet2dev_HostBoostPicture(r.bump, r.ghost, r.scene, r.fade, r.alpha, r.matrix, r.depth, r.address);
        break;
    }
    case RecordType::kKeepBegin:
        s_kept.begin(as<KeepBegin>(header).compare != 0);
        break;
    case RecordType::kKeepEnd:
        if (s_kept.end()) s_differing.fetch_add(1, std::memory_order_relaxed);
        break;
    case RecordType::kRepeat:
        play_repeat(as<Repeat>(header));
        break;
    case RecordType::kReleaseSurface:
        jet2dev_D3DResource_Release(as<ReleaseSurface>(header).surface);
        break;
    default:
        assert(!"a record of an unknown type");
    }
}

void play_context(int32_t action, void* vtable, void* object) {
    s_action = action;
    s_vtable = vtable;
    s_object = object;
}

void play_ticks(uint32_t ticks) { s_ticks = ticks; }
uint32_t played_ticks() { return s_ticks; }
uint32_t differing_objects() { return s_differing.load(std::memory_order_relaxed); }

void reset_played() {
    play_context(-1, nullptr, nullptr);
    s_caller = nullptr;
    s_ticks = 0;
    s_kept.clear();
    s_differing.store(0, std::memory_order_relaxed);
}

PlayedDraw::PlayedDraw(void* caller) {   // draws do not nest
    s_caller = caller;
    s_draws++;
}
PlayedDraw::~PlayedDraw() { s_caller = nullptr; }
void* played_caller() { return s_caller; }
uint32_t played_draws() { return s_draws; }

}  // namespace jet2::calls

// The device layer's HostCurrentDrawAction and HostDrawActionObject (renamed in its files): the game's answers as the
// game thread saw them when it recorded what is being played (spec M30-D6).
extern "C" int jet2dev_HostCurrentDrawAction(void** vtable) {
    *vtable = jet2::calls::s_vtable;
    return jet2::calls::s_action;
}

extern "C" void* jet2dev_HostDrawActionObject(void) { return jet2::calls::s_object; }
