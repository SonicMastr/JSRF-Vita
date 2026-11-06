#pragma once
#include <iterator>
#include <algorithm>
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
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <rhi/address_map.h>
#include <vector>

#include <rhi/rhi.h>
#include <rhi/vertex_payload.h>

#include "fixed_vertex_key.h"
#include "frame_walk.h"
#include "gles2/combiner_source.h"
#include "gles2/stage_source.h"
#include "gxm/m17/key_table.h"
#include "gxm/m17/program_key_types.h"
#include "opaque_alpha.h"
#include "sampler_words.h"

namespace rhi::gxm::m17 {

// The canonical byte string of a key: what the bank stores, and what a lookup compares in full after the hash picks
// the candidates. Little-endian, fixed field order, self-delimiting (an NV2A key carries its word count). The layout
// is part of the bank format (bank_format.h): change it only together with kBankFormat. tools/gxmbank mirrors it.
//
//   vertex    u8 family
//             Nv2aVertex: u8 lowering, u8 points, u8 gles2_arithmetic (bank format 4), u32 word count, the words
//                         as u32
//             FixedVertex: u8 mode, u8 lighting, u8 tex_source[2], u8 tex_matrix[2], u8 diffuse_d3dcolor,
//                          u8 specular_d3dcolor, u8 point_size_input, u8 points, u8 stage_fragment,
//                          u8 gles2_arithmetic (bank format 3)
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
//
// Two ways to ask, with the same answer (tests/rhi/test_gxm_key_table.cpp checks it over random frames):
//   derive      builds the DrawKeys from scratch: the collector's and the census's way, and the reference;
//   derive_ids  the renderer's per-draw way (K1): the keys as ids of table(), with an NV2A draw's keys looked up by its
//               program snapshot instead of copying the XVS words again (see ProgramMemo below).
class KeyDeriver {
public:
    // `compat` is --gxm-gles2-compat (M17-D1's table): partial chains sample level 0 only and a texture bound at two
    // stages takes the later stage's filters and addressing at both (each stage keeps its own LOD bias). The collector derives both states of every draw.
    // `frame` supplies the vertex bytes of the opaque-alpha scan.
    DrawKeys derive(const FrameList& frame, const DrawCall& draw, bool compat) const;
    // derive()'s keys, interned in table(): table().keys(derive_ids(...)) equals derive(...) for every draw.
    DrawKeyIds derive_ids(const FrameList& frame, const DrawCall& draw, bool compat);
    // Spec M27-D2 (--gxm-native-vertex-math): a draw the bounded lowering qualifies for keys Lowering::Native instead of
    // Lowering::Bounded (its fallback stays the strict program), except under compat, whose draws keep GLES2's bounded
    // bits (M17-D1). The deriver's default is off; the renderer sets it from GpuOptions, whose default is on.
    void set_native_vertex_math(bool on) { native_vertex_math_ = on; }
    bool native_vertex_math() const { return native_vertex_math_; }
    const KeyTable& table() const { return table_; }
    KeyTable& table() { return table_; }
    // Lets go of the remembered programs nothing else holds any more (the game deleted the shader and no queued frame
    // draws it), so a deleted program's memory goes back to the heap within a frame or two instead of waiting to be
    // pushed out of the memo. Only a cache entry is dropped: the next derive_ids of that program, should another
    // snapshot take its address, starts from scratch. A renderer calls it once a frame.
    void release_unused_programs();

    // Applies the frame's texture commands (create, update, destroy) in command order.
    void apply_texture_commands(const FrameList& frame);

    // The renderer's order for a frame's textures (the GLES2 backend's too): every create and then every update, in
    // command order, before the frame's first draw; the destroys after its last. A renderer derives its keys with
    // apply_uploads before it derives any, and calls apply_destroys when the frame has been drawn, so a draw is keyed
    // by the texels it will really sample. walk() instead keys a draw by the state at its command position.
    void apply_uploads(const FrameList& frame);
    void apply_destroys(const FrameList& frame);

    // One texture command, for a caller that walks a frame itself (the shim tests' rig walks texture commands where they
    // sit, as walk() does).
    void apply_create(const TextureCreate& create) { this->create(create); }
    void apply_update(const FrameList& frame, const TextureUpdate& update) { this->update(frame, update); }
    void apply_destroy(TextureId id) { destroy(id); }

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
        detail::TextureAlphaBlocks blocks;   // spec M27-D3: the region certificate's block maps
    };
    // The NV2A programs drawn lately, one entry per program snapshot (K1). The entry holds the snapshot itself, so its
    // address cannot be reused by another program while the entry exists, and remembers what derive() would otherwise
    // compute from the program on every draw: the interned key of each lowering and primitive class (a key copies the
    // program's XVS words) and the stages whose oTn.w the program never writes (gles2::unwritten_texture_w scans the
    // program). A key is a function of the snapshot's words, the lowering and the class alone, and the bits of the
    // snapshot's program, so a remembered answer is the answer. Bounded, least recently used out: the census found
    // 18-19 NV2A programs a route (spikes note "Census, full model"), the XBE has 124.
    struct ProgramMemo {
        std::shared_ptr<const VertexProgramSnapshot> snapshot;
        KeyId keys[3][2][2] = {};   // [Lowering: strict, bounded, native][points][gles2_arithmetic], 0 until first asked
        int unit_w = -1;         // unwritten_texture_w of the program, -1 until first asked
        uint64_t last_use = 0;
    };
    static constexpr size_t kProgramMemoEntries = 64;

    void create(const TextureCreate& create);
    void update(const FrameList& frame, const TextureUpdate& update);
    void destroy(TextureId id);
    const Texture* find(TextureId id) const;
    // A deferred FVL draw's lowering, decided from the bytes it draws (derive explains why).
    static void resolve_deferred(const FrameList& frame, const DrawCall& draw);
    // `compat`: --gxm-gles2-compat, which gives a fixed-function draw its GLES2-arithmetic twin (fixed_vertex_key.h).
    VertexProgramKey vertex_key(const DrawCall& draw, bool compat) const;
    // `unit_w` is unwritten_texture_w of an NV2A combiner draw's program (0 for any other draw).
    FragmentProgramKey fragment_key(const FrameList& frame, const DrawCall& draw, bool compat, uint8_t unit_w) const;
    bool alpha_certified(const FrameList& frame, const DrawCall& draw, bool compat) const;
    SamplerWords sampler_words(const DrawCall& draw, int stage, bool compat) const;
    ProgramMemo& program_memo(const std::shared_ptr<const VertexProgramSnapshot>& snapshot);
    KeyId nv2a_key_id(ProgramMemo& memo, Lowering lowering, bool points, bool compat);

    AddressMap<TextureId, Texture> textures_;   // no division per lookup on the Cortex-A9 (rhi/address_map.h)
    KeyTable table_;
    // Spec M27-D3: the region certificate's run summaries (alpha_certified). A resident run's is kept until
    // resident_epoch() moves; an arena run's is made into arena_summary_ for the draw at hand.
    struct RunKey {
        const uint8_t* bytes = nullptr;
        uint32_t size = 0;
        uint16_t stride = 0;
        uint8_t count = 0;
        uint32_t attributes[8] = {};
        bool operator==(const RunKey& other) const {
            return bytes == other.bytes && size == other.size && stride == other.stride && count == other.count &&
                   std::equal(std::begin(attributes), std::end(attributes), std::begin(other.attributes));
        }
    };
    struct RunKeyHash {
        size_t operator()(const RunKey& key) const {
            uint64_t hash = uint64_t(reinterpret_cast<uintptr_t>(key.bytes)) * 0x9E3779B97F4A7C15ull;
            hash ^= (uint64_t(key.size) << 32 | uint64_t(key.stride) << 8 | key.count) + (hash << 6) + (hash >> 2);
            for (const uint32_t word : key.attributes) hash ^= word + 0x9E3779B9u + (hash << 6) + (hash >> 2);
            return size_t(hash);
        }
    };
    struct CachedSummary { bool valid = false; detail::RunSummary summary; };
    static constexpr size_t kMaxRunSummaries = 8192;   // a bound on the map: past it, it starts again
    static RunKey run_key(const DrawCall& draw);
    const detail::RunSummary* run_summary(const FrameList& frame, const DrawCall& draw) const;
    mutable std::unordered_map<RunKey, CachedSummary, RunKeyHash> summaries_;
    mutable uint64_t summary_epoch_ = 0;
    mutable detail::RunSummary arena_summary_;
    bool native_vertex_math_ = false;   // set_native_vertex_math
    // The lowering a bounded-qualified NV2A draw keys: Native under --gxm-native-vertex-math (not with compat, which
    // removes the differences from GLES2, M17-D1), Bounded otherwise.
    Lowering bounded_lowering(bool compat) const {
        return native_vertex_math_ && !compat ? Lowering::Native : Lowering::Bounded;
    }
    std::array<ProgramMemo, kProgramMemoEntries> programs_;
    std::array<const VertexProgramSnapshot*, kProgramMemoEntries> program_addresses_{};   // programs_[i].snapshot.get()
    size_t last_program_ = 0;
    uint64_t program_clock_ = 0;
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
