#pragma once
// A vertex shader's host state (spec M3a §4.3, M3b §4.5). Spec M18-D4.1, D4.4: packets name a VertexShaderState by
// pointer, so it lives in the back (xd3d8_back), and it never changes after D3DDevice_CreateVertexShader has filled it
// and published its handle; DeleteVertexShader retires it through the recorder, which frees it only after every packet
// that names it has run.
#include <xshader/batch.h>
#include <xshader/native_vertex.h>
#include <xshader/xshader.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "xd3d8_back/d3d_layouts.h"
#include "xd3d8_back/declaration.h"

namespace rhi { class VertexProgramSnapshot; }

namespace xd3d8::detail {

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

    // How many states have been destroyed, on any thread: spec M18-D4.9's check that a retired state outlives the
    // packets that name it (tests/xd3d8/test_recorder_modes.cpp). One relaxed increment per DeleteVertexShader.
    static uint64_t destroyed() { return Lifetime::count().load(std::memory_order_relaxed); }

private:
    struct Lifetime {
        static std::atomic<uint64_t>& count() {
            static std::atomic<uint64_t> n{0};
            return n;
        }
        ~Lifetime() { count().fetch_add(1, std::memory_order_relaxed); }
    };
    Lifetime lifetime_;
};

}  // namespace xd3d8::detail
