#pragma once
// Shader records behind the handles the game holds (spec M3a §4.3; notes §D). A vertex shader's program is decoded and
// its declaration parsed at creation (spec M3b §4.5); pixel shaders are stored as the combiner definition.
#include <xshader/batch.h>
#include <xshader/xshader.h>
#include <xshader/native_vertex.h>

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

#include "declaration.h"
#include "xd3d8/d3d_types.h"

namespace rhi { class VertexProgramSnapshot; }
namespace xd3d8::detail {

// A vertex shader's record in the pool: what its handle points at (handle = the record's guest address | 1). Spec
// M14-D4: a guest-visible block has an Xbox size, so the record holds fixed-width fields only and everything else is
// host state (VertexShaderState below). 16 bytes are enough because nothing outside the replaced D3D functions reads
// through a vertex-shader handle: the game's one CreateVertexShader caller (0x0014E240) only stores the handle, and
// the XDK functions that read the original's record (D3DDevice_LoadVertexShader 0x00190160, SelectVertexShader
// 0x001901C0) are called only from D3DDevice_SetVertexShader (0x00190490), which xd3d8 replaces (Ghidra callers).
struct VertexShaderRecord {
    DWORD Magic;          // kVertexShaderMagic: marks a record xd3d8 made (a check for a reader of guest memory)
    DWORD Usage;          // CreateVertexShader's Usage argument
    DWORD Reserved[2];
};
static_assert(sizeof(VertexShaderRecord) == 16);
static_assert(offsetof(VertexShaderRecord, Usage) == 4);
constexpr DWORD kVertexShaderMagic = 0x68737678;   // "xvsh"

// A vertex shader's host state, kept in a HostTable keyed by its record's guest address (spec M14-D4).
struct VertexShaderState {
    DWORD handle = 0;                 // the handle the game holds (the record's guest address | 1)
    std::vector<DWORD> declaration;   // D3DVSD tokens up to and including D3DVSD_END (0xFFFFFFFF)
    std::vector<DWORD> microcode;     // the XVS program, header included
    // Decoded once, at CreateVertexShader (spec M3b §4.5 "Decoder"). decoded = false: draws skip with "vsh".
    xshader::Program program;
    bool decoded = false;
    // The same program prepared for the batch interpreter (xshader/batch.h; spec M3b §4.5 "Cost"), which draws run.
    // `program` stays for reference (tests compare against xshader::run).
    xshader::PreparedProgram prepared;
    // M16-D6: immutable full-microcode match at creation; nullptr retains the
    // reference-checked batch path. Kernels are compiled C++, never guest code.
    xshader::NativeVertexKernel native_kernel = nullptr;
    // Immutable lowering owns a copy of the IR/declaration binding identity.
    // Queued draws retain it after the guest deletes this shader handle.
    std::shared_ptr<const rhi::VertexProgramSnapshot> gpu_program;
    // The declaration's stream-0 registers. inputs_ok = false: draws skip with "decl".
    ShaderInputs inputs;
    bool inputs_ok = false;
};

// A pixel shader's record in the pool, the whole of it: its handle is the record's guest address. Only fixed-width
// bytes, so the pool block is the Xbox's 0xF0 on every host (spec M14-D4).
struct PixelShaderRecord {
    uint8_t definition[0xF0];         // D3DPIXELSHADERDEF, as CreatePixelShader copies it (0x00199B70)
};
static_assert(sizeof(PixelShaderRecord) == 0xF0);

// The shader behind a handle: a vertex shader's host state, a pixel shader's record. nullptr for an FVF code (bit 0
// clear) or 0. A handle xd3d8 never issued is a guest bug.
VertexShaderState* vertex_shader(DWORD handle);
PixelShaderRecord* pixel_shader(DWORD handle);

// Frees every record still alive (tests: destroy_device). The game never tears its shaders down.
void forget_shaders();

}  // namespace xd3d8::detail
