// Vertex and pixel shaders (spec M3a §4.3). The XDK formats below were read in Ghidra for plan Task 9, Step 1.
//
// CreateVertexShader (0x0018FF90):
//  * The declaration is parsed by 0x0018FCF0 and measured/copied by 0x0018FE90. Both walk D3DVSD tokens until the token
//    0xFFFFFFFF (D3DVSD_END: its top three bits, 0xE0000000, match no handled token type, so 0x0018FCF0 returns). A
//    D3DVSD_CONST token (top three bits 0x80000000, a constant count in bits 25-28) is followed by count * 4 data
//    dwords, which both walkers skip without looking at them.
//  * The program: its first dword is a header, type in the low 16 bits (0x2078 = "xvs", a normal program; 0x7378 =
//    "xvss", a vertex state shader; 0x7778 = "xvsw", a read/write shader: xemu vsh_regs.h, M3b facts §3) and
//    instruction count in the high 16 bits. The original copies count * 4 dwords starting
//    after the header (0x0018FC80, source pFunction + 4). Each instruction is 16 bytes. xd3d8 keeps the header too, so
//    a record's microcode is 1 + count * 4 dwords.
//
// CreatePixelShader (0x00199B70): a 0xFC-byte block {refcount = 1, flag = 1, pointer to +0xC, 0x3C dwords (0xF0 bytes)
// of the D3DPIXELSHADERDEF at +0xC}; *pHandle is the block address. xd3d8's pixel shader record holds the same 0xF0
// bytes. Its vertex shader record is 16 bytes, and the shader's host state lives in a table (shaders.h; spec M14-D4).
//
// SetPixelShader (0x00199BE0), for a non-zero handle: device+0x374 = def[0x24] | def[0x20], device+0x378 = def[0xEC] &
// 0x100, device+0x37C = def[0xD8], ORs dirty 0x4000, then, if device flag 0x10 is clear, copies 0x39 dwords of the
// definition to 0x0019E0E0 (D3D_g_RenderState[0..0x38]) and writes [0x0019E2B4] = def[0xD8]. Nothing in the image sets
// device flag 0x10: byte-pattern searches for OR [reg+8],0x10 (83 /1, 80 /1 and 81 /1 forms) find only a data
// address (0x001ADA6F), so xd3d8, which never creates the original device structure, always does the copy.
// For handle 0 it ORs 0x4800 (+0x2000 while device+0x374 is non-zero) and re-issues SetRenderState_TextureFactor with
// [0x0019E2E4] (0x0018ECC0, which with the NULL shader rewrites the same value: no shadow change).
//
// SetPixelShaderConstant (0x00199DB0) also writes D3D_g_RenderState: see mirror_constant_into_render_state below.
//
// SetVertexShader (0x00190490) always ORs 0x70; it ORs 0x400 only when the new shader +0x10 (the declaration
// texture-coordinate format bits) differs from the old one, and 0x1200 only when its +4 flags differ. xd3d8 does not
// build those fields, so it ORs all three every time. The game own writes to 0x0019DED8 only OR bits in, and the
// readers are the (replaced) draw paths, so the surplus bits are harmless.
#include "shaders.h"
#include <rhi/vertex_payload.h>

#include <xkrnl/functions.h>
#include <xkrnl/host_table.h>
#include <xkrnl/log.h>

#include <xshader/combiner.h>
#include <xshader/xshader.h>

#include <cstring>
#include <set>
#include <map>
#include <string>
#include <type_traits>

#include "bindings.h"
#include "device.h"
#include "front_log.h"
#include "guest_ptr.h"
#include "shadows.h"
#include "vertex_program.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {
namespace {

constexpr DWORD kDeclarationEnd = 0xFFFFFFFF;        // D3DVSD_END
constexpr DWORD kDeclarationTypeMask = 0xE0000000;   // the top three bits of a token give its type
constexpr DWORD kDeclarationConstType = 0x80000000;  // D3DVSD_CONST: count (bits 25-28) * 4 data dwords follow
constexpr size_t kMaxDeclarationDwords = 1024;       // a bound for a corrupt declaration; real ones are short

constexpr DWORD kVertexShaderTag = 1;                // bit 0 marks a shader handle, as opposed to an FVF code

// Every handle xd3d8 issued, so a stale or foreign handle is caught instead of dereferenced.
std::set<DWORD> g_vertex_handles;
std::set<DWORD> g_pixel_handles;

// The vertex shaders' host state, keyed by their records' guest addresses (spec M14-D4).
xkrnl::HostTable<VertexShaderState> g_vertex_states;
// GPU-only270: retain the lowerer's exact rejection for draw-time diagnostics.
// Like g_vertex_states, this is host state with the shader handle's lifetime.
std::map<DWORD, std::string> g_gpu_vertex_program_failures;
// The handles vertex_shader found, and their states, in 16 slots chosen by the handle (Fibonacci hashing). Without
// them the lookup is a std::set search and a HostTable search at every vertex-program draw (the front-cost audit's item
// 6: about 0.2 ms a heavy frame on the Vita), and heavy alternates between several shaders, which one remembered
// handle missed (the resident build's PC profile). delete_vertex_shader forgets the deleted handle's slot, so no slot
// ever names a deleted shader's state.
struct FoundShader {
    DWORD handle = 0;
    VertexShaderState* state = nullptr;
};
FoundShader g_found_vertex_shaders[16];
FoundShader& found_slot(DWORD handle) {
    return g_found_vertex_shaders[(handle * 2654435761u) >> 28];
}

// A zeroed pool record of the fixed-size type T (nullptr when the pool is full).
template <typename T>
T* new_record() {
    static_assert(std::is_trivially_copyable_v<T>, "a pool record holds fixed-width fields only (spec M14-D4)");
    void* p = detail::pool_alloc(sizeof(T));
    if (p) std::memset(p, 0, sizeof(T));
    return static_cast<T*>(p);
}

DWORD vertex_record_address(DWORD handle) {
    return handle & ~kVertexShaderTag;
}

// Frees a vertex shader's record and takes its host state out of the table; the caller retires or destroys it.
std::unique_ptr<VertexShaderState> delete_vertex_shader(DWORD handle) {
    if (found_slot(handle).handle == handle) found_slot(handle) = FoundShader{};
    const DWORD record = vertex_record_address(handle);
    std::unique_ptr<VertexShaderState> state = g_vertex_states.remove(record);
    g_gpu_vertex_program_failures.erase(handle);
    detail::pool_free(guest_ptr<VertexShaderRecord>(record));
    return state;
}

// The XVS program length in dwords: the header, then its instructions of 4 dwords each. The instruction count is
// the header high 16 bits (Ghidra 0x0018FF90).
size_t program_dwords(const DWORD* program) {
    return 1 + size_t(program[0] >> 16) * 4;
}

// The declaration length in dwords, D3DVSD_END included (the walk of 0x0018FE90).
size_t declaration_dwords(const DWORD* declaration) {
    size_t i = 0;
    while (i < kMaxDeclarationDwords) {
        const DWORD token = declaration[i++];
        if (token == kDeclarationEnd) return i;
        if ((token & kDeclarationTypeMask) == kDeclarationConstType) i += size_t((token >> 25) & 0xF) * 4;
    }
    xkrnl::warn_once("D3DDevice_CreateVertexShader", DWORD(i), "declaration without D3DVSD_END; truncated");
    return kMaxDeclarationDwords;
}

// One colour channel the way SetPixelShaderConstant packs it (0x00199E00-0x00199F24): clamp to [0, 1] (the compares
// against 1.0 at 0x001C4578 and 0.0 at 0x001C43D0), v * 255.0 (0x001C4CCC) + 0.5 (0x001C4550), stored as a float,
// then CVTTSS2SI (0x00192A80, truncating), of which only the low byte is kept. The x87 arithmetic is exact in
// extended precision before the store rounds it to float; double gives the same single rounding. A NaN passes the
// clamps unchanged and CVTTSS2SI turns it into 0x80000000, whose low byte is 0.
uint8_t color_channel(float value) {
    if (value != value) return 0;
    if (value > 1.0f) value = 1.0f;
    else if (value < 0.0f) value = 0.0f;
    const float scaled = float(double(value) * 255.0 + 0.5);
    return uint8_t(int32_t(scaled));
}

// The nibble-packed register maps of a D3DPIXELSHADERDEF: PSC0Mapping (def+0xE4, 8 nibbles), PSC1Mapping (def+0xE8,
// 8 nibbles) and PSFinalCombinerConstants (def+0xEC, 2 nibbles), the constant register each combiner constant reads.
constexpr DWORD kPsc0MappingOffset = 0xE4;
constexpr DWORD kPsc1MappingOffset = 0xE8;
constexpr DWORD kFinalCombinerOffset = 0xEC;
// The D3D_g_RenderState states those constants live in: PSC0_0.. = 0x0A, PSC1_0.. = 0x12, PSFinalCombinerConstant0.. = 0x2B.
constexpr DWORD kPsc0FirstState = 0x0A;
constexpr DWORD kPsc1FirstState = 0x12;
constexpr DWORD kFinalCombinerFirstState = 0x2B;

// Writes `color` to state `first_state + i` for every nibble i (of `nibble_count`) of the map at `map_offset` that names
// `reg`. The original calls SetRenderStateNotInline, which for a state below 0x52 stores [0x0019E0E0 + state * 4] and
// ORs no dirty bit (0x0018E960-0x0018E97D).
void write_mapped_states(const PixelShaderRecord& shader, DWORD map_offset, DWORD nibble_count, DWORD first_state,
                         DWORD reg, DWORD color) {
    DWORD map;
    std::memcpy(&map, shader.definition + map_offset, sizeof map);
    for (DWORD i = 0; i < nibble_count; ++i) {
        if (((map >> (i * 4)) & 0xF) == reg) shadows().write(kRenderStateBase + (first_state + i) * 4, color);
    }
}

// SetPixelShaderConstant for one register (0x00199E00-0x00199FD6): packs the constant into an ARGB D3DCOLOR (x -> R,
// y -> G, z -> B, w -> A, 0x00199F29-0x00199F43) and writes it to every combiner-constant state the current pixel
// shader maps to `reg`. Loops at 0x00199F52 (PSC0, 8 nibbles), 0x00199F82 (PSC1, 8) and 0x00199FB0 (final combiner, 2).
void mirror_constant_into_render_state(const PixelShaderRecord& shader, DWORD reg, const float* xyzw) {
    const DWORD color = (DWORD(color_channel(xyzw[3])) << 24) | (DWORD(color_channel(xyzw[0])) << 16) |
                        (DWORD(color_channel(xyzw[1])) << 8) | DWORD(color_channel(xyzw[2]));
    write_mapped_states(shader, kPsc0MappingOffset, 8, kPsc0FirstState, reg, color);
    write_mapped_states(shader, kPsc1MappingOffset, 8, kPsc1FirstState, reg, color);
    write_mapped_states(shader, kFinalCombinerOffset, 2, kFinalCombinerFirstState, reg, color);
}

}  // namespace

VertexShaderState* vertex_shader(DWORD handle) {
    if ((handle & kVertexShaderTag) == 0) return nullptr;
    FoundShader& slot = found_slot(handle);
    if (slot.handle == handle && slot.state) return slot.state;
    if (!g_vertex_handles.count(handle)) {
        xkrnl::warn_once("vertex_shader", handle, "a vertex-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    VertexShaderState* state = g_vertex_states.find(vertex_record_address(handle));
    slot = FoundShader{handle, state};
    return state;
}

const char* gpu_vertex_program_failure(DWORD handle) {
    const auto found = g_gpu_vertex_program_failures.find(handle);
    return found == g_gpu_vertex_program_failures.end() ? "GPU vertex program is unavailable" : found->second.c_str();
}

PixelShaderRecord* pixel_shader(DWORD handle) {
    if (handle == 0) return nullptr;
    if (!g_pixel_handles.count(handle)) {
        xkrnl::warn_once("pixel_shader", handle, "a pixel-shader handle xd3d8 did not issue; treated as none");
        return nullptr;
    }
    return guest_ptr<PixelShaderRecord>(handle);
}

void forget_shaders() {
    // Teardown, after the recorder has run every packet (destroy_device): the states are destroyed here.
    for (DWORD handle : g_vertex_handles) delete_vertex_shader(handle);
    for (DWORD handle : g_pixel_handles) pool_free(guest_ptr<PixelShaderRecord>(handle));
    g_vertex_handles.clear();
    g_pixel_handles.clear();
    g_vertex_states.clear();
    g_gpu_vertex_program_failures.clear();
}

}  // namespace detail

HRESULT XBOXAPI D3DDevice_CreateVertexShader(GuestPtr<const DWORD> declaration, GuestPtr<const DWORD> function,
                                             GuestPtr<DWORD> pHandle, DWORD Usage) {
    detail::check_front_entry();
    const DWORD* pDeclaration = declaration.get();
    const DWORD* pFunction = function.get();
    auto* record = detail::new_record<detail::VertexShaderRecord>();
    if (!record) return kOutOfMemory;
    record->Magic = detail::kVertexShaderMagic;
    record->Usage = Usage;
    const DWORD address = detail::guest_address(record);
    const DWORD handle = address | detail::kVertexShaderTag;   // bit 0: a shader, not an FVF code
    detail::VertexShaderState* rec = &detail::g_vertex_states.add(address);
    rec->handle = handle;
    if (pDeclaration) {
        rec->declaration.assign(pDeclaration, pDeclaration + detail::declaration_dwords(pDeclaration));
        DWORD bad_token = 0;
        rec->inputs_ok = detail::parse_declaration(rec->declaration, rec->inputs, bad_token);
        if (!rec->inputs_ok)
            xkrnl::warn_once("D3DDevice_CreateVertexShader", bad_token,
                             "a declaration token xd3d8 cannot read (it reads stream 0 with FLOAT1-4 and PBYTE4); draws "
                             "with this shader are skipped (decl)");
    }
    if (pFunction) {
        rec->microcode.assign(pFunction, pFunction + detail::program_dwords(pFunction));
        // M3b section 4.5 / M16-D6: decode and bind once. Prepared CPU state
        // remains available when GPU recording is explicitly disabled.
        std::string err;
        rec->decoded = xshader::decode(rec->microcode.data(), rec->microcode.size(), rec->program, err);
        if (rec->decoded) {
            rec->prepared = xshader::prepare(rec->program);
            rec->native_kernel = xshader::find_native_vertex(rec->microcode.data(), rec->microcode.size());
            if (detail::gpu_vertex_recording_enabled() && rec->inputs_ok) {
                xshader::VertexGlslLimits limits;
                // GPU-only270: the creation-time GPU lowerer decides support,
                // independently of CPU reference opcode coverage. The NV2A
                // constant file remains the complete 192-row relative array.
                limits.constants = 192;
                limits.relative_constants = true;
#if JSRF_FAST_VERTEX_LOWERING
                // Also build the bounded program; draws whose bindings qualify
                // select it (rhi::VertexDrawData::lowering, M16 GPU vertex-cost note).
                limits.arithmetic = xshader::VertexArithmetic::Bounded;
#endif
                limits.declared_inputs = 0;
                for (uint8_t i = 0; i < rec->inputs.count; ++i)
                    limits.declared_inputs |= uint16_t(1u << rec->inputs.registers[i].reg);
                std::string creation_reason;
                rec->gpu_program = rhi::VertexProgramSnapshot::create_microcode(
                    rec->microcode.data(),rec->microcode.size(),limits,creation_reason,rec->native_kernel);
                if (!rec->gpu_program)
                    detail::g_gpu_vertex_program_failures[handle] = creation_reason.empty() ?
                        "GPU vertex program creation failed without a diagnostic" : creation_reason;
            } else if (rec->inputs_ok) {
                detail::g_gpu_vertex_program_failures[handle] =
                    "GPU recording was disabled at vertex shader creation";
            }
        }
        if (!rec->decoded) {
            const std::string what = "vertex program not decoded (" + err + "); draws with this shader are skipped (vsh)";
            xkrnl::warn_once("D3DDevice_CreateVertexShader", rec->microcode[0], what.c_str());
        }
    }
    detail::g_vertex_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle) {
    detail::check_front_entry();
    if (detail::vertex_shader(Handle)) {
        detail::g_vertex_handles.erase(Handle);
        // Spec M18-D4.4: a packet the back has not run yet may name the shader's state, so the state is retired
        // through the recorder, after every such packet, instead of destroyed now.
        detail::RetirePacket retire;
        retire.state = detail::delete_vertex_shader(Handle);
        detail::device().recorder.send(std::move(retire));
    }
}

void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle) {
    detail::check_front_entry();
    detail::device().state.vertex_shader = Handle;
    detail::shadows().or_dirty(0x70 | 0x400 | 0x1200);   // 0x00190490 ORs the last two conditionally (see the top)
}

void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, GuestPtr<const float> pConstantData, DWORD ConstantCount) {
    detail::check_front_entry();
    const INT first = Register + 96;   // c[-96..95] are stored at index 0..191 (umbrella spec §9.3)
    if (first < 0 || first >= 192 || ConstantCount > DWORD(192 - first)) {
        xkrnl::warn_once("D3DDevice_SetVertexShaderConstant", DWORD(Register), "constants outside c[-96..95]; ignored");
        return;
    }
    // Spec M18-D4.1: only production reads the constants, so they are the back's; the rows are copied from the guest's
    // data (16 bytes a register) into the pending state batch (M24-D3), or sent as their own packet in `inline` mode.
    const auto* rows = reinterpret_cast<const uint8_t*>(pConstantData.get());
    detail::device().recorder.send_vertex_constants(uint32_t(first), rows, ConstantCount);
}

HRESULT XBOXAPI D3DDevice_CreatePixelShader(GuestPtr<const BYTE> pPSDef, GuestPtr<DWORD> pHandle) {
    detail::check_front_entry();
    auto* rec = detail::new_record<detail::PixelShaderRecord>();
    if (!rec) return kOutOfMemory;
    std::memcpy(rec->definition, pPSDef.get(), sizeof rec->definition);
    // A register the combiners cannot honour is drawn as the reference reads it (spec M5 §2.2), and said once.
    uint32_t words[57];
    std::memcpy(words, rec->definition, sizeof words);
    if (const uint32_t reg = xshader::combiner::invalid_register(xshader::combiner::from_definition_words(words, 0)))
        xkrnl::warn_once("pixel shader register", reg, "a reserved input or a write to a read-only register; reads 0, "
                         "or the write is dropped");
    const DWORD handle = detail::guest_address(rec);   // pixel-shader handles are the plain address (notes §D)
    detail::g_pixel_handles.insert(handle);
    *pHandle = handle;
    return kS_OK;
}

void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle) {
    detail::check_front_entry();
    if (detail::PixelShaderRecord* rec = detail::pixel_shader(Handle)) {
        detail::g_pixel_handles.erase(Handle);
        detail::pool_free(rec);
    }
}

void detail::bind_pixel_shader(Bindings& s, bool guest, DWORD Handle) {
    s.pixel_shader = Handle;
    const detail::PixelShaderRecord* rec = detail::pixel_shader(Handle);
    if (!rec) {
        if (guest) detail::shadows().or_dirty(0x4800 | (s.pixel_shader_flags ? 0x2000 : 0));   // 0x00199BFC-0x00199C1F
        return;
    }
    auto definition_dword = [rec](DWORD offset) {
        DWORD v;
        std::memcpy(&v, rec->definition + offset, sizeof v);
        return v;
    };
    s.pixel_shader_flags = definition_dword(0x24) | definition_dword(0x20);   // device+0x374 (0x00199C5B-0x00199C65)
    if (!guest) return;
    detail::shadows().or_dirty(0x4000);
    // 0x00199D84-0x00199D9E: the definition first 0x39 dwords become D3D_g_RenderState[0..0x38], which the game can
    // read back through GetRenderState (0x001507C0), and [0x0019E2B4] gets the dword at offset 0xD8 (notes §2.2).
    for (DWORD i = 0; i < 0x39; ++i) detail::shadows().write(detail::kRenderStateBase + i * 4, definition_dword(i * 4));
    detail::shadows().write(0x0019E2B4, definition_dword(0xD8));
}

void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle) {
    detail::check_front_entry();
    detail::bind_pixel_shader(detail::device().state, !detail::front_replaying(), Handle);
}

bool detail::pixel_constants_in_range(DWORD Register, DWORD ConstantCount) {
    return Register < 16 && ConstantCount <= 16 - Register;
}

void detail::write_pixel_constant_states(const Bindings& s, DWORD Register, const float* constants,
                                         DWORD ConstantCount) {
    const detail::PixelShaderRecord* shader = detail::pixel_shader(s.pixel_shader);
    if (!shader) {
        // The original reads [device+0x370]+8 unconditionally (0x00199DBA-0x00199DC0) and would fault.
        xkrnl::warn_once("D3DDevice_SetPixelShaderConstant", Register,
                         "no pixel shader is set; the render-state slots are not updated");
        return;
    }
    for (DWORD k = 0; k < ConstantCount; ++k)
        detail::mirror_constant_into_render_state(*shader, Register + k, constants + k * 4);
}

void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, GuestPtr<const float> pConstantData, DWORD ConstantCount) {
    detail::check_front_entry();
    detail::StateBlock& s = detail::device().state;
    if (!detail::pixel_constants_in_range(Register, ConstantCount)) {
        xkrnl::warn_once("D3DDevice_SetPixelShaderConstant", Register, "constants past c15; ignored");
        return;
    }
    std::memcpy(s.ps_constants[Register], pConstantData.get(), ConstantCount * 16);
    // ConstantCount registers of four floats, into the render-state slots the shader maps them to: a write the game
    // can read, which the game thread made at the call when the front runs on its own core (spec M26-D4).
    if (!detail::front_replaying()) detail::write_pixel_constant_states(s, Register, pConstantData.get(), ConstantCount);
}

}  // namespace xd3d8
