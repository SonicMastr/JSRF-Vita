#pragma once
// The patched-program cache of the M17 native GXM renderer (spec M17-D10, D11; plan Task 30). Vita only.
//
// The offline bank (bank_format.h, resident in Device::bank) holds the compiled GXPs. libgxm draws only with patched
// programs, so this class
//   - registers each bank GXP with the shader patcher on first use (sceGxmProgramCheck, then
//     sceGxmShaderPatcherRegisterProgram; a registered program must stay in memory until it is unregistered, which the
//     resident bank block guarantees);
//   - patches a vertex program per (bank vertex key, attribute layout): the SceGxmVertexAttribute array comes from
//     vertex_inputs.h with each register taken from the compiled program's own reflection;
//   - patches a fragment program per (bank fragment key, blend key), always with the RGBA8 output (UCHAR4) and no vertex
//     program (the interpolants are contiguous from TEXCOORD0, M17-D9);
//   - keeps every cache bounded and keyed by the FULL key (never by a hash alone), with a failure memo so a patch that
//     failed is not tried again;
//   - applies the miss policy of miss_policy.h to each draw, and counts the outcome.
//
// Keys arrive interned (key_table.h, K1): a draw names its programs by the ids of the KeyTable it shares with the
// renderer's KeyDeriver, and its vertex inputs by an id this cache gives them. So a repeat of the last draw's pair is
// five integer compares, and any other pair one hash of five integers; the canonical bytes of a key are built only
// when a pair is first seen (the bank lookup, the miss file).
//
// Nothing is compiled on the device. A create that fails (out of vertex or fragment USSE memory 0x805B0023/0x805B0024,
// patcher buffer or host memory) or a full cache fails the draw with an error naming the pool: the pools and caches are
// census-sized, so a failure means the budget is wrong, not a draw to drop (M17-D10).
//
// Single-threaded: the render thread owns it (M17-D2).
#include <psp2/gxm.h>

#include <deque>
#include <functional>
#include <string>
#include <unordered_map>
#include <rhi/address_map.h>

#include "gxm/blend_keys.h"
#include "gxm/m17/bank_format.h"
#include "gxm/m17/key_table.h"
#include "gxm/m17/miss_policy.h"
#include "gxm/m17/statistics.h"
#include "gxm/m17/vertex_inputs.h"
#include "gxm/m17/vita/device.h"

namespace rhi::gxm::m17::vita {

// Sony's gxm/error.h values for the patcher's pools. VitaSDK's SceGxmErrorCode lacks them (and its
// SCE_GXM_ERROR_INVALID_TEXTURE is Sony's INVALID_THREAD), so they are defined here.
constexpr int kErrorOutOfHostMemory = static_cast<int>(0x805B0021u);
constexpr int kErrorOutOfBufferMemory = static_cast<int>(0x805B0022u);
constexpr int kErrorOutOfVertexUsseMemory = static_cast<int>(0x805B0023u);
constexpr int kErrorOutOfFragmentUsseMemory = static_cast<int>(0x805B0024u);

// A patched vertex program and what the draw code needs from its compiled program.
struct PatchedVertex {
    uint32_t id = 0;                              // unique for the cache's life, never 0 (the shadow's kUnused)
    SceGxmVertexProgram* program = nullptr;
    const SceGxmProgram* gxp = nullptr;
    unsigned stream_count = 1;                    // 2 when an input reads the constant block (stream 1)
    // The program is a bounded NV2A key's: a relative-addressed one reads the padded constant block
    // (UniformPlanner::nv2a_constants). False for a strict NV2A program, the strict fallback of a bounded key included.
    bool bounded_nv2a = false;
    // The default uniforms of an NV2A program (M17-D6), looked up by name. Null where the compiler stripped the uniform
    // or the program is not NV2A (nv2a_vertex_cg.h).
    const SceGxmProgramParameter* nv_target = nullptr;
    const SceGxmProgramParameter* nv_texture_scale01 = nullptr;
    const SceGxmProgramParameter* nv_texture_scale23 = nullptr;
    const SceGxmProgramParameter* nv_special = nullptr;

    bool has_default_uniforms() const { return nv_target || nv_texture_scale01 || nv_texture_scale23 || nv_special; }
};

struct PatchedFragment {
    uint32_t id = 0;                              // unique, never 0
    SceGxmFragmentProgram* program = nullptr;
};

// A synthetic pair (present or clear): both patched without a blend.
struct SyntheticPrograms {
    const PatchedVertex* vertex = nullptr;
    const PatchedFragment* fragment = nullptr;
};

// What a draw binds.
struct DrawPrograms {
    const PatchedVertex* vertex = nullptr;
    const PatchedFragment* fragment = nullptr;
    Resolution resolution = Resolution::Exact;
    // The fragment program is the magenta miss program: it samples nothing and reads no uniform block, so the draw binds
    // no textures and no fragment block.
    bool magenta = false;
};

// The id the state shadow and the default-uniform planner use for "the pair of programs bound": the libgxm reservation of
// a default uniform buffer is lost when a program is set, and the SDK does not say which stage's, so both stages are
// treated alike (state_shadow.h). Ids are below 65,536 (the caches are bounded far below that).
inline uint32_t joint_program_id(uint32_t vertex_id, uint32_t fragment_id) { return (vertex_id << 16) | fragment_id; }

struct ProgramCacheConfig {
    // 36 patched vertex and 25 patched fragment programs per route at most (spec census, notes/2026-10-17-m17-gxm-spikes.md);
    // the four routes' union is larger, so the defaults leave headroom. A cache that fills logs once and fails the draw.
    size_t max_vertex_programs = 96;
    size_t max_fragment_programs = 64;
    // --gxm-strict-bank or a deterministic run: any bank miss fails the draw (M17-D11).
    bool fail_on_miss = false;
};

class ProgramCache {
public:
    using Log = std::function<void(const std::string&)>;

    // `bank` must be a view over Device::bank (registered programs have to stay resident). `keys` is the table the
    // draws' key ids come from (the renderer's KeyDeriver::table()). The references must outlive the cache.
    ProgramCache(Device& device, const BankView& bank, KeyTable& keys, const ProgramCacheConfig& config,
                 BackendStats& stats, MissLog& misses, Log log = {});
    ~ProgramCache();
    ProgramCache(const ProgramCache&) = delete;
    ProgramCache& operator=(const ProgramCache&) = delete;

    // Registers the five synthetic programs and patches the present and clear pairs (no blend), so a later failure to do
    // so cannot surprise a frame.
    bool initialize(std::string& err);

    // The id of `inputs` (how a draw's vertex bytes reach its vertex program) for resolve(). Equal inputs, equal ids.
    KeyId intern_inputs(const VertexInputs& inputs);

    // The programs for one draw, by the miss policy (M17-D11): `keys` are the draw's bank keys as ids of the cache's
    // KeyTable, `inputs` an id from intern_inputs, `blend` the effective blend (state_shadow.h effective_blend). False
    // with `err` set when the draw cannot be drawn: no usable vertex program, any miss in a strict run, or a patch
    // failure. The outcome is counted in the statistics on every call, including calls answered from the cache.
    bool resolve(const DrawKeyIds& keys, KeyId inputs, const BlendKey& blend, DrawPrograms& out, std::string& err);
    // The same for keys and inputs that are not interned yet: interns them, then resolves.
    bool resolve(const DrawKeys& keys, const VertexInputs& inputs, const BlendKey& blend, DrawPrograms& out,
                 std::string& err);

    // Spec M18-D4.15: a draw that runs with its fragment program disabled binds the magenta miss program (one per
    // blend) in place of `out.fragment`, and `out.magenta` is set so the draw writes no fragment block and binds no
    // texture. The GPU takes a draw's pass type from the bound program: a disabled program that holds a discard (an
    // alpha test) lost every fragment of the shadow volumes on the device, stencil updates included, while the magenta
    // program never discards and reads no interpolant, so it is valid after any vertex program. Not counted as a miss.
    bool fragment_free(const BlendKey& blend, DrawPrograms& out, std::string& err);

    // The synthetic pairs for the display queue (Task 27) and the clear geometry (Task 29). The present pair draws
    // present_vertex_inputs() vertices, the clear pair clear_vertex_inputs() vertices (vertex_inputs.h).
    const SyntheticPrograms& present() const { return present_; }
    const SyntheticPrograms& clear() const { return clear_; }

    size_t vertex_program_count() const { return vertex_live_; }
    size_t fragment_program_count() const { return fragment_live_; }

    // Releases every patched program and unregisters every program. The GPU must be done with them (the caller ran
    // finish_device, spec M17-D2); this unbinds them from the context first (SDK graphics guide 4.6). Also run by the
    // destructor.
    void shutdown();

private:
    struct VertexSlot {
        PatchedVertex* program = nullptr;   // null for a memoised failure
        std::string error;
    };
    struct FragmentSlot {
        PatchedFragment* program = nullptr;
        std::string error;
    };
    struct PairSlot {
        DrawPrograms programs;
        bool ok = false;
        std::string error;
    };

    const PairSlot& pair_for(const PairKey& key, const BlendKey& blend);
    PairSlot build_pair(const PairKey& key, const BlendKey& blend);
    const VertexSlot& vertex_for(KeyId vertex, KeyId inputs);
    const FragmentSlot& fragment_for(KeyId fragment, const BlendKey& blend);
    const FragmentSlot& magenta_for(const BlendKey& blend);

    bool register_program(const BankProgram& program, const char* what, SceGxmShaderPatcherId& id, std::string& err);
    PatchedVertex* patch_vertex(const BankProgram& bank_program, const VertexInputs& inputs, const char* what,
                                std::string& err);
    PatchedFragment* patch_fragment(const BankProgram& bank_program, const BlendKey* blend, const char* what,
                                    std::string& err);
    bool patcher_failed(const char* what, int code, std::string& err);
    void log(const std::string& line) const;

    Device& device_;
    const BankView& bank_;
    KeyTable& keys_;
    ProgramCacheConfig config_;
    BackendStats& stats_;
    MissLog& misses_;
    Log log_;

    std::unordered_map<const SceGxmProgram*, SceGxmShaderPatcherId> registered_;
    std::deque<PatchedVertex> vertex_store_;
    std::deque<PatchedFragment> fragment_store_;
    // The component caches, by ids: (vertex key, inputs), (fragment key, blend bits) and the magenta program's blend
    // bits, each packed into 64 bits.
    std::unordered_map<uint64_t, VertexSlot> vertices_;
    std::unordered_map<uint64_t, FragmentSlot> fragments_;
    AddressMap<uint64_t, FragmentSlot> magentas_;   // per fragment-free draw: no division per lookup on the Cortex-A9 (rhi/address_map.h)
    IdMap<VertexInputs> inputs_;
    // The pairs: PairKey to an id, the id to its slot (pairs_[id - 1]).
    IdMap<PairKey> pair_ids_;
    std::deque<PairSlot> pairs_;
    size_t vertex_live_ = 0, fragment_live_ = 0;     // programs made for draws (the synthetic pairs are not counted)
    bool vertex_full_logged_ = false, fragment_full_logged_ = false;
    uint32_t next_id_ = 1;
    // The last pair answered: consecutive draws mostly repeat it.
    bool recent_valid_ = false;
    PairKey recent_key_;
    const PairSlot* recent_slot_ = nullptr;
    SyntheticPrograms present_, clear_;
    bool shut_down_ = false;
};

}  // namespace rhi::gxm::m17::vita
