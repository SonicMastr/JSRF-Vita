#pragma once
// M17 native GXM renderer: the program keys (spec M17-D10; plan Task 12). Portable code. program_keys.h documents what
// each key holds and derives them from draws; key_table.h interns them to small ids. The types live here so that both
// can include them.
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <rhi/rhi.h>

#include "fixed_vertex_key.h"
#include "gles2/combiner_source.h"
#include "gles2/stage_source.h"
#include "sampler_words.h"

namespace rhi::gxm::m17 {

// The numbers are part of the key encoding (encode_key) and so of the bank format.
enum class Family : uint8_t { Nv2aVertex = 0, FixedVertex = 1, Combiner = 2, Stage = 3 };

// The NV2A vertex arithmetic the program was lowered with (xshader::VertexArithmetic).
// Native (spec M27-D2): the bounded lowering's selection with the USSE's own arithmetic (xshader VertexArithmetic::Native),
// keyed instead of Bounded when --gxm-native-vertex-math is on.
enum class Lowering : uint8_t { Strict = 0, Bounded = 1, Native = 2 };

struct VertexProgramKey {
    Family family = Family::Nv2aVertex;     // Nv2aVertex or FixedVertex
    std::vector<uint32_t> xvs;              // Nv2aVertex: the XVS words, header included (VertexProgramSnapshot::microcode)
    Lowering lowering = Lowering::Strict;   // Nv2aVertex
    bool points = false;                    // the primitive class: a point draw also exports PSIZE and the auxiliary outputs
    // Nv2aVertex, --gxm-gles2-compat (spec M17-D1 "vertex arithmetic"): the same program compiled at vitaGL's settings
    // (-O1, fast math off, as GLES2 compiles every NV2A pair). The bank's -O3 compile reassociates the window tail's
    // depth, (p.z * rcp(t.z)) * w, as p.z * (rcp(t.z) * w), so its depths differ from GLES2's in the last bits.
    bool gles2_arithmetic = false;
    FixedVertexKey fixed;                   // FixedVertex (whose own gles2_arithmetic is FixedVertexKey's)

    // Equality looks only at the fields the family uses, exactly the fields encode_key writes.
    friend bool operator==(const VertexProgramKey& a, const VertexProgramKey& b);
    friend bool operator!=(const VertexProgramKey& a, const VertexProgramKey& b) { return !(a == b); }
};

// How one sampled stage reads its texture.
struct StageReadBits {
    BiasForm bias = BiasForm::Dropped;   // Dropped and ControlWord sample with tex2D, ShaderBias with tex2Dbias (M17-D8)
    bool unit_q = false;                 // the stage's coordinates have w = 1: read .xy without the PROJECT2D divide
    bool fold_u = false, fold_v = false; // Mirror on a LINEAR colour target: fold the coordinate in the shader (M17-D7)

    friend bool operator==(const StageReadBits& a, const StageReadBits& b) {
        return a.bias == b.bias && a.unit_q == b.unit_q && a.fold_u == b.fold_u && a.fold_v == b.fold_v;
    }
    friend bool operator!=(const StageReadBits& a, const StageReadBits& b) { return !(a == b); }
};

struct FragmentProgramKey {
    Family family = Family::Combiner;       // Combiner or Stage
    // Only the half the family names is filled; the other stays zero so equal draws compare equal. The two direct-read
    // fields of CombinerKey and StageProgramKey stay zero as well: NativeCg ignores them, `reads` replaces them.
    gles2::CombinerKey combiner;
    gles2::StageProgramKey stage;
    std::array<StageReadBits, 4> reads{};
    // The alpha compare the program emits. For the stage family it is Always exactly when the opaque-alpha certificate
    // passed (M17-D20), and it is also written to stage.values.back(), where build_stage_source reads it. For the
    // combiner family it is the draw's compare (the certificate does not cover combiners).
    CompareFunc certified_alpha = CompareFunc::Always;

    friend bool operator==(const FragmentProgramKey& a, const FragmentProgramKey& b);
    friend bool operator!=(const FragmentProgramKey& a, const FragmentProgramKey& b) { return !(a == b); }
};

// Everything one draw asks of the bank.
struct DrawKeys {
    VertexProgramKey vertex;
    FragmentProgramKey fragment;
    // A draw whose vertex program is the bounded lowering also names the strict one, drawn when the bank lacks the
    // bounded program (M17-D11). The collector writes it next to the bounded key.
    std::optional<VertexProgramKey> strict_fallback;
};

}  // namespace rhi::gxm::m17
