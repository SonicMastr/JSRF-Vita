#pragma once
// Spec M26-D2..D4: each D3D row's front entry, the adapter the native host installs in --d3d-front deferred and thread
// mode. In inline mode (no log) every one runs the row's adapter, as before.
//   sync_row:   drain the log, then the row on the game thread (run_sync).
//   game_row:   the row on the game thread at the call; its shadow writes reach the front as store records.
//               (The vblank wait and the raster status stay sync rows: a wait moves the virtual clock in
//               deterministic mode, and front work run after it read a later time than inline's: the frame digests of
//               integration_front_deferred differed.)
//   logged_row: the row's guest writes at the call (Effect), the call and its captured bytes (Capture) into the log,
//               and the return: the front runs the row's adapter from the record later.
#include <xkrnl/adapter.h>
#include <xkrnl/xdk_replacement.h>
#include <xmem/guest.h>

#include <cstdint>
#include <cstring>

#include "bindings.h"
#include "device.h"
#include "front_log.h"
#include "shadows.h"
#include "surfaces.h"

namespace xd3d8::detail {

// The log's producer is the device's owner, the game thread (check_front_entry's stack range, device.h). A D3D call
// from any other thread runs as inline mode runs it, and never touches the log: the vblank wait and the raster status
// are exempt from the entry check (other guest threads call BlockUntilVerticalBlank), and such a call made a drain
// and the mirror's copy from a second thread, beside the game thread's appends (the mirror mismatches of
// 2026-11-05; devkit session s82's bank miss).
inline FrontLog* owner_front_log() {
    FrontLog* log = active_front_log();
    if (!log || g_front_stack_high == 0) return log;
    const char probe = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&probe);
    return here >= g_front_stack_low && here < g_front_stack_high ? log : nullptr;
}

template <typename T>
T* guest_arg(uint32_t address) {
    return address ? xmem::host<T>(address) : nullptr;
}

// ---- Captured bytes (spec M26-D3): `bytes(args, out)` sets out[i] for each stack argument i the call copies ----
struct NoCapture {
    static void bytes(const uint32_t*, uint32_t*) {}
};
// Argument `Arg` points at `Bytes` bytes (a matrix, a material, a light, a viewport).
template <size_t Arg, uint32_t Bytes>
struct CaptureFixed {
    static void bytes(const uint32_t*, uint32_t* out) { out[Arg] = Bytes; }
};
// SetVertexShaderConstant(Register, pConstantData, ConstantCount): 16 bytes a register, when the call reads them (c[-96]
// to c[95], shaders.cpp).
struct CaptureVertexConstants {
    static void bytes(const uint32_t* a, uint32_t* out) {
        const int64_t first = int64_t(int32_t(a[0])) + 96;
        if (first >= 0 && first < 192 && a[2] <= uint32_t(192 - first)) out[1] = a[2] * 16;
    }
};
// SetPixelShaderConstant(Register, pConstantData, ConstantCount): c0..c15.
struct CapturePixelConstants {
    static void bytes(const uint32_t* a, uint32_t* out) {
        if (pixel_constants_in_range(a[0], a[2])) out[1] = a[2] * 16;
    }
};
// Clear(Count, pRects, ...): Count rectangles of 16 bytes. A count past the log's quarter makes the record oversize.
struct CaptureClear {
    static void bytes(const uint32_t* a, uint32_t* out) { out[1] = a[0] <= (1u << 24) ? a[0] * 16 : 0xFFFFFFFFu; }
};
// DrawIndexedVertices(PrimitiveType, VertexCount, pIndexData): VertexCount 16-bit indices.
struct CaptureIndices {
    static void bytes(const uint32_t* a, uint32_t* out) { out[2] = a[1] <= (1u << 28) ? a[1] * 2 : 0xFFFFFFFFu; }
};
// DrawVerticesUP(PrimitiveType, VertexCount, pVertexStreamZeroData, VertexStreamZeroStride).
struct CaptureVerticesUP {
    static void bytes(const uint32_t* a, uint32_t* out) {
        const uint64_t n = uint64_t(a[1]) * a[3];
        out[2] = n <= (1u << 28) ? uint32_t(n) : 0xFFFFFFFFu;
    }
};
// DrawIndexedVerticesUP(PrimitiveType, VertexCount, pIndexData, pVertexStreamZeroData, VertexStreamZeroStride): the
// indices, and the vertices up to the largest index, which is what the call reads (draws.cpp).
struct CaptureIndexedVerticesUP {
    static void bytes(const uint32_t* a, uint32_t* out) {
        if (a[1] > (1u << 28)) {
            out[2] = 0xFFFFFFFFu;
            return;
        }
        out[2] = a[1] * 2;
        if (a[1] == 0 || a[2] == 0) return;
        const uint16_t* indices = xmem::host<const uint16_t>(a[2]);
        uint16_t largest = 0;
        for (uint32_t i = 0; i < a[1]; ++i) {
            uint16_t v;
            std::memcpy(&v, indices + i, 2);
            largest = v > largest ? v : largest;
        }
        const uint64_t n = (uint64_t(largest) + 1) * a[4];
        out[3] = n <= (1u << 28) ? uint32_t(n) : 0xFFFFFFFFu;
    }
};

// ---- Guest writes at the call (spec M26-D4) ----
// `sync(mirror, args)` returns why the call must run whole after a drain (SyncReason::Count: it need not); `apply`
// makes the call's writes to guest memory the game can read, on the game thread, from the mirror.
constexpr SyncReason kNoSync = SyncReason::Count;

struct NoEffect {
    static SyncReason sync(const Bindings&, const uint32_t*) { return kNoSync; }
    static void apply(Bindings&, const uint32_t*) {}
    // After the call's record is in the log.
    static void logged(FrontLog&) {}
};
// A dirty-flag OR the row makes whatever its arguments (SetMaterial, SetLight, LightEnable 0x1000; SetViewport 0x100;
// SetShaderConstantMode 0x1600; SetVertexShader 0x70 | 0x400 | 0x1200).
template <DWORD Bits>
struct EffectDirty : NoEffect {
    static void apply(Bindings&, const uint32_t*) { shadows().or_dirty(Bits); }
};
// SetTransform(State, pMatrix): the transform's dirty bits, for a state the call takes (state.cpp).
struct EffectTransform : NoEffect {
    static void apply(Bindings&, const uint32_t* a) {
        if (a[0] < 10) shadows().or_dirty(transform_dirty(a[0]));
    }
};
// SetTexture(Stage, pTexture).
struct EffectTexture : NoEffect {
    static SyncReason sync(const Bindings& b, const uint32_t* a) {
        if (a[0] >= b.textures.size()) return kNoSync;
        D3DBaseTexture* old = b.textures[a[0]];
        if (old && old != guest_arg<D3DBaseTexture>(a[1]) && drop_destroys(reinterpret_cast<D3DResource*>(old)))
            return SyncReason::Destroys;
        return kNoSync;
    }
    static void apply(Bindings& b, const uint32_t* a) { bind_texture(b, true, a[0], guest_arg<D3DBaseTexture>(a[1])); }
};
// SetStreamSource(StreamNumber, pStreamData, Stride).
struct EffectStream : NoEffect {
    static SyncReason sync(const Bindings& b, const uint32_t* a) {
        if (a[0] >= b.streams.size()) return kNoSync;
        D3DVertexBuffer* old = b.streams[a[0]].buffer;
        if (old && old != guest_arg<D3DVertexBuffer>(a[1]) && drop_destroys(old)) return SyncReason::Destroys;
        return kNoSync;
    }
    static void apply(Bindings& b, const uint32_t* a) { bind_stream(b, true, a[0], guest_arg<D3DVertexBuffer>(a[1]), a[2]); }
};
// SetIndices(pIndexData, BaseVertexIndex).
struct EffectIndices : NoEffect {
    static SyncReason sync(const Bindings& b, const uint32_t* a) {
        if (b.indices && b.indices != guest_arg<D3DIndexBuffer>(a[0]) && drop_destroys(b.indices))
            return SyncReason::Destroys;
        return kNoSync;
    }
    static void apply(Bindings& b, const uint32_t* a) { bind_indices(b, true, guest_arg<D3DIndexBuffer>(a[0])); }
};
// SetPixelShader(Handle).
struct EffectPixelShader : NoEffect {
    static void apply(Bindings& b, const uint32_t* a) { bind_pixel_shader(b, true, a[0]); }
};
// SetPixelShaderConstant(Register, pConstantData, ConstantCount): the render-state slots the shader maps them to.
struct EffectPixelConstants : NoEffect {
    static void apply(Bindings& b, const uint32_t* a) {
        if (pixel_constants_in_range(a[0], a[2])) write_pixel_constant_states(b, a[0], guest_arg<const float>(a[1]), a[2]);
    }
};
// DrawVertices and DrawIndexedVertices read stream 0's vertex buffer where it lies when the front runs them. A buffer
// D3D created is rewritten only after a Lock, a sync row; one the game built itself (XGSetVertexBufferHeader over its
// own memory) may be rewritten at any time, so such a draw runs whole after a drain.
struct EffectStreamDraw : NoEffect {
    static SyncReason sync(const Bindings& b, const uint32_t*) {
        const D3DVertexBuffer* buffer = b.streams[0].buffer;
        return buffer && (buffer->Common & kCommonD3DCreated) == 0 ? SyncReason::GameBuffer : kNoSync;
    }
    // The front reads the buffer when it runs this record: a Lock of it waits for the record (vertex_lock_without_drain).
    static void logged(FrontLog& log) {
        if (const D3DVertexBuffer* buffer = log.mirror().streams[0].buffer) log.note_stream_read(buffer->Data);
    }
};

// ---- The entries ----
template <auto F, xkrnl::CallConv C>
struct SyncEntry {
    static void call(xkrnl::GuestFrame& f) {
        constexpr xkrnl::NativeEntry plain = xkrnl::adapter<F, C>();
        if (FrontLog* log = owner_front_log())
            log->run_sync(f, plain, SyncReason::Row);
        else
            plain(f);
    }
};

template <auto F, xkrnl::CallConv C>
struct GameEntry {
    static void call(xkrnl::GuestFrame& f) {
        if (FrontLog* log = owner_front_log()) log->count_game_row();
        xkrnl::adapter<F, C>()(f);
    }
};

template <auto F, xkrnl::CallConv C, class Capture, class Effect>
struct LoggedEntry {
    static constexpr xkrnl::CallShape kShape = xkrnl::call_shape<F, C>();
    static_assert(!kShape.result_in_eax && !kShape.result_in_edx, "a logged row returns nothing (spec M26-D2)");
    static constexpr uint32_t kWords = kShape.stack_bytes / 4;

    static void call(xkrnl::GuestFrame& f) {
        constexpr xkrnl::NativeEntry plain = xkrnl::adapter<F, C>();
        FrontLog* log = owner_front_log();
        if (!log) {
            plain(f);
            return;
        }
        uint32_t args[kWords ? kWords : 1] = {};
        std::memcpy(args, xmem::host<const uint8_t>(f.esp + 4), kWords * 4);   // above the return address
        SyncReason why = Effect::sync(log->mirror(), args);
        uint32_t capture[kWords ? kWords : 1] = {};
        Capture::bytes(args, capture);
        const uint32_t bytes = why == kNoSync ? log->call_bytes(kWords, capture) : 0;
        if (why == kNoSync && bytes == 0) why = SyncReason::Oversize;
        if (why != kNoSync) {
            log->run_sync(f, plain, why);
            return;
        }
        // The guest writes first, where the original made them inside the call, then the record.
        Effect::apply(log->mirror(), args);
        log->append_call(plain, f.ecx, f.edx, args, kWords, capture, bytes);
        Effect::logged(*log);
        f.esp += 4 + kShape.popped();   // the return address, and the arguments the callee pops
    }
};

// ---- The same three, as word invokers (spec M20-D3): decompiled code's calls through the guest-call registry, with
// ECX, EDX and the stack argument dwords given instead of read from the guest stack ----
template <auto F, xkrnl::CallConv C>
struct SyncWords {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, xkrnl::GuestFrame& f) {
        constexpr xkrnl::WordInvoker plain = xkrnl::word_invoker<F, C>();
        FrontLog* log = owner_front_log();
        if (!log) {
            plain(ecx, edx, words, f);
            return;
        }
        log->begin_sync(xkrnl::adapter<F, C>(), SyncReason::Row);
        plain(ecx, edx, words, f);
        log->end_sync();
    }
};

template <auto F, xkrnl::CallConv C>
struct GameWords {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, xkrnl::GuestFrame& f) {
        if (FrontLog* log = owner_front_log()) log->count_game_row();
        xkrnl::word_invoker<F, C>()(ecx, edx, words, f);
    }
};

template <auto F, xkrnl::CallConv C, class Capture, class Effect>
struct LoggedWords {
    static constexpr uint32_t kWords = LoggedEntry<F, C, Capture, Effect>::kWords;

    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, xkrnl::GuestFrame& f) {
        constexpr xkrnl::WordInvoker plain = xkrnl::word_invoker<F, C>();
        FrontLog* log = owner_front_log();
        if (!log) {
            plain(ecx, edx, words, f);
            return;
        }
        uint32_t args[kWords ? kWords : 1] = {};
        std::memcpy(args, words, kWords * 4);
        SyncReason why = Effect::sync(log->mirror(), args);
        uint32_t capture[kWords ? kWords : 1] = {};
        Capture::bytes(args, capture);
        const uint32_t bytes = why == kNoSync ? log->call_bytes(kWords, capture) : 0;
        if (why == kNoSync && bytes == 0) why = SyncReason::Oversize;
        if (why != kNoSync) {
            log->begin_sync(xkrnl::adapter<F, C>(), why);
            plain(ecx, edx, words, f);
            log->end_sync();
            return;
        }
        Effect::apply(log->mirror(), args);
        log->append_call(xkrnl::adapter<F, C>(), ecx, edx, args, kWords, capture, bytes);
        Effect::logged(*log);
    }
};

// ---- D3DVertexBuffer_Lock (spec M26, front_log.h vertex_lock_without_drain): the fast path when the front's plan for
// the write is empty, the sync row otherwise. `Fast` is the game thread's part of a fast Lock (the bookkeeping record,
// the out-pointer, S_OK), called through the same adapter as the row, so the registers and the stack come out alike. ----
template <auto F, auto Fast, xkrnl::CallConv C>
struct LockEntry {
    static void call(xkrnl::GuestFrame& f) {
        FrontLog* log = owner_front_log();
        if (!log) {
            xkrnl::adapter<F, C>()(f);
            return;
        }
        const uint32_t buffer = *xmem::host<const uint32_t>(f.esp + 4);   // pVB, above the return address
        const uint32_t data = guest_arg<D3DVertexBuffer>(buffer)->Data;
        if (log->vertex_lock_without_drain(data)) {
            xkrnl::adapter<Fast, C>()(f);
            return;
        }
        log->run_sync(f, xkrnl::adapter<F, C>(), SyncReason::Row);
        log->note_vertex_lock(data);
    }
};

template <auto F, auto Fast, xkrnl::CallConv C>
struct LockWords {
    static void call(uint32_t ecx, uint32_t edx, const uint32_t* words, xkrnl::GuestFrame& f) {
        FrontLog* log = owner_front_log();
        if (!log) {
            xkrnl::word_invoker<F, C>()(ecx, edx, words, f);
            return;
        }
        const uint32_t data = guest_arg<D3DVertexBuffer>(words[0])->Data;
        if (log->vertex_lock_without_drain(data)) {
            xkrnl::word_invoker<Fast, C>()(ecx, edx, words, f);
            return;
        }
        log->begin_sync(xkrnl::adapter<F, C>(), SyncReason::Row);
        xkrnl::word_invoker<F, C>()(ecx, edx, words, f);
        log->end_sync();
        log->note_vertex_lock(data);
    }
};

template <auto F, xkrnl::CallConv C>
xkrnl::XdkReplacement sync_row(const char* name) {
    xkrnl::XdkReplacement row = xkrnl::xdk_row<F, C>(name);
    row.front = &SyncEntry<F, C>::call;
    row.front_direct = &SyncWords<F, C>::call;
    row.front_class = xkrnl::FrontClass::Sync;
    return row;
}

// A sync row whose call may skip the drain (LockEntry); its class stays Sync.
template <auto F, auto Fast, xkrnl::CallConv C>
xkrnl::XdkReplacement lock_row(const char* name) {
    xkrnl::XdkReplacement row = xkrnl::xdk_row<F, C>(name);
    row.front = &LockEntry<F, Fast, C>::call;
    row.front_direct = &LockWords<F, Fast, C>::call;
    row.front_class = xkrnl::FrontClass::Sync;
    return row;
}

template <auto F, xkrnl::CallConv C>
xkrnl::XdkReplacement game_row(const char* name) {
    xkrnl::XdkReplacement row = xkrnl::xdk_row<F, C>(name);
    row.front = &GameEntry<F, C>::call;
    row.front_direct = &GameWords<F, C>::call;
    row.front_class = xkrnl::FrontClass::Game;
    return row;
}

template <auto F, xkrnl::CallConv C, class Capture = NoCapture, class Effect = NoEffect>
xkrnl::XdkReplacement logged_row(const char* name) {
    xkrnl::XdkReplacement row = xkrnl::xdk_row<F, C>(name);
    row.front = &LoggedEntry<F, C, Capture, Effect>::call;
    row.front_direct = &LoggedWords<F, C, Capture, Effect>::call;
    row.front_class = xkrnl::FrontClass::Logged;
    return row;
}

}  // namespace xd3d8::detail
