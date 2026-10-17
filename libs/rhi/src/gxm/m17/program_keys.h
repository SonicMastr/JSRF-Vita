#pragma once
// M17 native GXM renderer: program keys and their derivation from a draw (spec M17-D10; plan Task 12). Portable code.
//
// A key names one program of the offline bank: every input that changes the program's source and nothing else. The PC
// collector (plan Task 22) and the device renderer run this same derivation, so the keys the bank builder compiled are
// the keys the renderer looks up.
//
//   NV2A vertex   the XVS words, the lowering and the primitive class. The wrapper declares every input register the
//                 program reads and feeds one the vertex declaration lacks from the zero stream, so the layout is not
//                 in the key and the XBE scan can enumerate the family.
//   combiner      the 42 words of gles2::CombinerKey plus, per sampled stage, the read bits below.
//   stage         the stage key (with the certified alpha compare) plus the same per-stage bits.
//   fixed vertex  M17-D9a's key.
//
// The per-stage read bits are what the Cg samples with: the bias form (M17-D8), the PROJECT2D divide (unit_q) and the
// mirror fold of a colour target (M17-D7). They come from sampler_words.h, so a bit the device acts on is a bit the
// bank was built for. A stage the program does not sample holds the default bits.
//
// Lever states (M17-D12) are not here: they change emitted programs, so the plan's later tasks add them to the keys
// that lever touches, and the collector derives each state while a lever is under measurement.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <rhi/rhi.h>

#include "fixed_vertex_key.h"
#include "frame_walk.h"
#include "gles2/combiner_source.h"
#include "gles2/stage_source.h"
#include "opaque_alpha.h"
#include "sampler_words.h"

namespace rhi::gxm::m17 {

// The numbers are part of the key encoding (encode_key) and so of the bank format.
enum class Family : uint8_t { Nv2aVertex = 0, FixedVertex = 1, Combiner = 2, Stage = 3 };

// The NV2A vertex arithmetic the program was lowered with (xshader::VertexArithmetic).
enum class Lowering : uint8_t { Strict = 0, Bounded = 1 };

struct VertexProgramKey {
    Family family = Family::Nv2aVertex;     // Nv2aVertex or FixedVertex
    std::vector<uint32_t> xvs;              // Nv2aVertex: the XVS words, header included (VertexProgramSnapshot::microcode)
    Lowering lowering = Lowering::Strict;   // Nv2aVertex
    bool points = false;                    // the primitive class: a point draw also exports PSIZE and the auxiliary outputs
    FixedVertexKey fixed;                   // FixedVertex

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

// The canonical byte string of a key: what the bank stores, and what a lookup compares in full after the hash picks
// the candidates. Little-endian, fixed field order, self-delimiting (an NV2A key carries its word count). The layout
// is part of the bank format (bank_format.h): change it only together with kBankFormat. tools/gxmbank mirrors it.
//
//   vertex    u8 family
//             Nv2aVertex: u8 lowering, u8 points, u32 word count, the words as u32
//             FixedVertex: u8 mode, u8 lighting, u8 tex_source[2], u8 tex_matrix[2], u8 diffuse_d3dcolor,
//                          u8 specular_d3dcolor, u8 point_size_input, u8 points, u8 stage_fragment
//   fragment  u8 family, u8 certified_alpha, four times (u8 bias, u8 flags: bit 0 unit_q, 1 fold_u, 2 fold_v)
//             Combiner: u8 lod_free, u8 unit_q (CombinerKey's own fields), the 42 words as u32
//             Stage: u8 lod_free, the 13 stage values
std::vector<uint8_t> encode_key(const VertexProgramKey&);
std::vector<uint8_t> encode_key(const FragmentProgramKey&);

// The exact inverse of encode_key (plan Task 22: the bank builder and the identity files read keys back from their
// bytes). True and `key` set when `bytes` is a complete encoding of a key of the matching kind (a vertex family for the
// VertexProgramKey overload, Combiner or Stage for the fragment one) with every enumerated byte in range and nothing
// left over; otherwise false and `key` unchanged. A fixed-function key comes back with `points` equal to
// `fixed.points`, as key derivation sets it. For every key k, decode_key(encode_key(k), out) gives out == k and
// encode_key(out) == encode_key(k).
bool decode_key(const std::vector<uint8_t>& bytes, VertexProgramKey& key);
bool decode_key(const std::vector<uint8_t>& bytes, FragmentProgramKey& key);

// The one spelling of a key's canonical bytes outside the bank: lower-case hex, two digits per byte. The miss file
// ("vertex <hex>", miss_policy.h) and the identity files (host_common/gxm_identities.h) both use it, so a key is named
// the same way in both and either can feed the bank builder. parse_key_hex reads it back (either case) and is false
// for an odd length or a character that is not a hex digit; `bytes` is replaced only on success.
std::string key_hex(const std::vector<uint8_t>& bytes);
bool parse_key_hex(const std::string& hex, std::vector<uint8_t>& bytes);

// FNV-1a 64 of a canonical byte string; the bank's table is sorted by it and tools/gxmbank computes the same.
uint64_t hash_bytes(const uint8_t* bytes, size_t size);
inline uint64_t hash_bytes(const std::vector<uint8_t>& bytes) { return hash_bytes(bytes.data(), bytes.size()); }
inline uint64_t hash_key(const VertexProgramKey& key) { return hash_bytes(encode_key(key)); }
inline uint64_t hash_key(const FragmentProgramKey& key) { return hash_bytes(encode_key(key)); }

// Levels needed to reach 1x1 from the larger side: the rule GLES2 uses to call a chain whole (gles2::whole_mip_chain,
// which rhi_gxm cannot link; tests/rhi/test_gxm_program_keys.cpp checks the two agree).
bool has_whole_mip_chain(const TextureDesc& desc);

// The control words stage `stage` of `draw` asks for (M17-D7, D8): the one decision both the key derivation and the
// device's texture binding make, so the bits a bank program was built for are the bits the device acts on.
// `desc` is the description of the texture bound at the stage, or null for the 1x1 white texture (texture id 0) and for
// an id the caller does not know (a draw on a texture that does not exist, which rhi::validate refuses). `compat` is
// --gxm-gles2-compat (see KeyDeriver::derive).
SamplerWords draw_sampler_words(const DrawCall& draw, int stage, bool compat, const TextureDesc* desc);

// Derives the keys of a recorded draw. It keeps the persistent state the keys read, from the first frame on: each
// live texture's description (its bound mip count) and its opaque-alpha levels (M17-D20).
//
// A texture the deriver has not seen is treated as a one-level sampled texture that is not opaque; that is a draw on a
// texture that does not exist, which rhi::validate refuses before a renderer runs it.
class KeyDeriver {
public:
    // `compat` is --gxm-gles2-compat (M17-D1's table): partial chains sample level 0 only and a texture bound at two
    // stages takes the later stage's filters and addressing at both (each stage keeps its own LOD bias). The collector derives both states of every draw.
    // `frame` supplies the vertex bytes of the opaque-alpha scan.
    DrawKeys derive(const FrameList& frame, const DrawCall& draw, bool compat) const;

    // Applies the frame's texture commands (create, update, destroy) in command order.
    void apply_texture_commands(const FrameList& frame);

    // The renderer's order for a frame's textures (the GLES2 backend's too): every create and then every update, in
    // command order, before the frame's first draw; the destroys after its last. A renderer derives its keys with
    // apply_uploads before it derives any, and calls apply_destroys when the frame has been drawn, so a draw is keyed
    // by the texels it will really sample. walk() instead keys a draw by the state at its command position.
    void apply_uploads(const FrameList& frame);
    void apply_destroys(const FrameList& frame);

    // Walks `frame` in command order: texture commands update the state where they sit, and `on_draw` is called at
    // each draw, where derive() sees the textures a renderer would have at that point. Use this, not
    // apply_texture_commands, when a frame updates a texture between draws.
    template <class OnDraw>
    void walk(const FrameList& frame, OnDraw&& on_draw) {
        struct Visitor {
            KeyDeriver& self;
            const FrameList& frame;
            OnDraw& on_draw;
            void begin_frame(uint64_t) {}
            void begin_pass(const PassBegin&) {}
            void clear(const ClearOp&) {}
            void end_pass() {}
            void present() {}
            void draw(const DrawCall& call) { on_draw(call); }
            void create_texture(const TextureCreate& create) { self.create(create); }
            void update_texture(const TextureUpdate& update) { self.update(frame, update); }
            void destroy_texture(TextureId id) { self.destroy(id); }
        };
        Visitor visitor{*this, frame, on_draw};
        walk_frame(frame, visitor);
    }

private:
    struct Texture {
        TextureDesc desc;
        detail::TextureAlphaLevels alpha;
    };
    void create(const TextureCreate& create);
    void update(const FrameList& frame, const TextureUpdate& update);
    void destroy(TextureId id);
    const Texture* find(TextureId id) const;
    VertexProgramKey vertex_key(const DrawCall& draw) const;
    FragmentProgramKey fragment_key(const FrameList& frame, const DrawCall& draw, bool compat) const;
    bool alpha_certified(const FrameList& frame, const DrawCall& draw) const;
    SamplerWords sampler_words(const DrawCall& draw, int stage, bool compat) const;

    std::unordered_map<TextureId, Texture> textures_;
};

}  // namespace rhi::gxm::m17

namespace std {
template <>
struct hash<rhi::gxm::m17::VertexProgramKey> {
    size_t operator()(const rhi::gxm::m17::VertexProgramKey& key) const { return size_t(rhi::gxm::m17::hash_key(key)); }
};
template <>
struct hash<rhi::gxm::m17::FragmentProgramKey> {
    size_t operator()(const rhi::gxm::m17::FragmentProgramKey& key) const { return size_t(rhi::gxm::m17::hash_key(key)); }
};
}  // namespace std
