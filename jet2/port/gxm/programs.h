// The programs of the GXM renderer: from the HLSL the game's device asks for to the patched libgxm programs a draw
// sets. Jet2's host/gpu.h is compiled against from the user's clone; nothing of it is copied here.
//
// Two steps, on two threads:
//   resolve_shader   at gpu::CreateShader, on the calling thread: hash the source once and find it in the bank. A
//                    source that is not there gets a built-in fallback and goes into the miss log, so this never fails.
//   ProgramCache     at each draw, on the render thread, which owns the shader patcher: the vertex and fragment
//                    programs patched for the draw's vertex layout and blend state. Where the bank holds a vertex
//                    program written for what the pixel program reads (its outputs word, bank.h), the pair takes it;
//                    otherwise it takes the whole vertex program and asks the miss log for the one it wants.
// The libgxm calls are behind PatcherBackend (programs_vita.cpp; the tests have a fake).
//
// Lifetimes (SDK Graphics Internals Guide 3.10, 4.3, 4.6): the bank's image stays in memory and unmodified as long as
// the cache lives, because registered programs point into it. Programs are cached by bank entry, not by gpu::Shader,
// so releasing a gpu::Shader releases nothing here. The cache releases every program and unregisters every id when it
// is destroyed, which must be after sceGxmFinish and with no program left set on a context that will draw again.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "bank.h"
#include "gpu.h"
#include "vertex_layout.h"

namespace jet2::gxm {

// What the device keeps in a gpu::Shader.
struct ShaderRef {
    uint64_t hash = 0;       // of the source
    uint16_t mask = 0;       // the attributes of gpu::CreateShader
    ShaderStage stage = ShaderStage::kVertex;
    bool fallback = false;
    int32_t full = -1;       // bank entry
    int32_t noblur = -1;     // the pixel program without blur taps, or -1
    // the pixel program and its noblur one without the alpha test's discard (alpha.h), or -1
    int32_t notest = -1, noblur_notest = -1;
    // noblur and noblur_notest with each plain read's coordinate as it is, without the texture scale, or -1
    int32_t noblur_noscale = -1, noblur_notest_noscale = -1;
};

// Thread-safe.
ShaderRef resolve_shader(const Bank& bank, LookupLog& log, gpu::Stage stage, std::string_view source,
                         uint16_t attributes);

// The frame compare (JET2_REFERENCE_BANK): the same shader drawn with another bank's programs, built from the same
// sources without the change under test (build_bank.py --reference). A variant whose program is the same bytes in both
// keeps its main entry, so that the patcher registers it once (a second registration of one program is an error,
// Graphics Internals Guide line 789); one that differs is numbered after the main bank's entries (bank.size() + its
// index in the reference bank), which a ProgramCache given that bank reads. *covered is false when the reference bank
// lacks a variant, which is then drawn with the main program. Fallbacks are not swapped.
ShaderRef resolve_reference(const Bank& bank, const Bank& reference, const ShaderRef& main, bool* covered);

// Whether a draw with this pixel shader and these pixel constants may use the program without blur taps: there is one,
// and every stage the shader samples has textureScale[stage].z == 0 (byte 336 + 16 * stage + 8 of the constants).
bool blur_is_off(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes);

// Whether a draw that takes the program without blur taps may also take it without the texture scale: there is one, and
// every 2D unit the program samples has textureScale[unit].xy == (1, 1) (a cube's coordinate is not scaled).
bool scale_is_one(const Bank& bank, const ShaderRef& pixel, const void* pixel_constants, size_t bytes);

// SceGxmOutputRegisterFormat values (programs_vita.cpp checks them, as it checks the blend ones).
enum class OutputFormat : uint8_t { kUchar4 = 1, kHalf4 = 5 };
enum class BlendFunc : uint8_t { kNone = 0, kAdd, kSubtract, kReverseSubtract, kMin, kMax };
enum class BlendFactor : uint8_t {
    kZero = 0, kOne, kSrcColor, kOneMinusSrcColor, kSrcAlpha, kOneMinusSrcAlpha, kDstColor, kOneMinusDstColor,
    kDstAlpha, kOneMinusDstAlpha, kSrcAlphaSaturate, kDstAlphaSaturate
};

// What the patcher bakes into a fragment program.
struct FragmentPatch {
    OutputFormat format = OutputFormat::kUchar4;
    bool blended = false;   // false: no SceGxmBlendInfo, the program overwrites all four channels
    uint8_t color_mask = 0; // SceGxmColorMask: 1 a, 2 r, 4 g, 8 b
    BlendFunc color_func = BlendFunc::kNone, alpha_func = BlendFunc::kNone;
    BlendFactor color_src = BlendFactor::kOne, color_dst = BlendFactor::kZero;
    BlendFactor alpha_src = BlendFactor::kOne, alpha_dst = BlendFactor::kZero;
};

// The patch for a draw state and a colour target. *approximated is set when libgxm has no equal: the constant blend
// factor is taken from the source alpha instead (renderer design 2.3).
FragmentPatch fragment_patch(const gpu::State& state, gpu::Format target, bool* approximated);

// Whether nothing of the draw's colour reaches the target: no channel is written, or the blend adds zero of the source
// to one of the destination.
bool colour_unused(const gpu::State& state);

struct VertexSlot {
    uint16_t offset;
    uint8_t reg;   // SceGxmVertexAttribute::regIndex
    jet2gxm::AttributeFormat format = jet2gxm::AttributeFormat::kF32;
    uint8_t components = 4;
};

// What the patcher bakes into a vertex program: one stream of attributes, float4s or a kept geometry's layout
// (vertex_layout.h). The program reads float4s either way: the patcher's code unpacks them.
struct VertexPatch {
    uint16_t stride = 0;
    bool index32 = false;   // the stream's indexSource
    uint8_t count = 0;      // 0: no attributes and no stream (a program that reads only the vertex index)
    VertexSlot slots[kMaximumAttributes] = {};
};

// The libgxm calls the cache makes. An id is a SceGxmShaderPatcherId.
class PatcherBackend {
public:
    virtual ~PatcherBackend() = default;
    virtual bool register_program(const void* gxp, uint32_t size, uintptr_t* id) = 0;
    virtual void* create_vertex_program(uintptr_t id, const VertexPatch& patch) = 0;       // null on failure
    virtual void* create_fragment_program(uintptr_t id, const FragmentPatch& patch) = 0;   // null on failure
    virtual void release_vertex_program(void* program) = 0;
    virtual void release_fragment_program(void* program) = 0;
    virtual void unregister_program(uintptr_t id) = 0;
};

// An open-addressing table of fixed size with two-word keys. It never grows: an insert fails at three quarters full.
template <typename Value, uint32_t kSlots>
class FlatTable {
public:
    static_assert((kSlots & (kSlots - 1)) == 0, "a power of two");

    const Value* find(uint64_t a, uint64_t b) const {
        for (uint32_t at = hash(a, b);; at = (at + 1) & (kSlots - 1)) {
            const Slot& slot = slots_[at];
            if (!slot.used) return nullptr;
            if (slot.a == a && slot.b == b) return &slot.value;
        }
    }
    // The key must not be in the table.
    bool insert(uint64_t a, uint64_t b, const Value& value) {
        if (full()) return false;
        uint32_t at = hash(a, b);
        while (slots_[at].used) at = (at + 1) & (kSlots - 1);
        slots_[at] = Slot{a, b, value, true};
        ++count_;
        return true;
    }
    bool full() const { return count_ >= kSlots / 4 * 3; }
    template <typename Function>
    void for_each(Function function) const {
        for (const Slot& slot : slots_)
            if (slot.used) function(slot.value);
    }

private:
    struct Slot {
        uint64_t a, b;
        Value value;
        bool used;
    };
    static uint32_t hash(uint64_t a, uint64_t b) {
        uint64_t mixed = (a ^ (b * 0x9E3779B97F4A7C15u)) * 0xFF51AFD7ED558CCDu;
        return static_cast<uint32_t>(mixed >> 40) & (kSlots - 1);
    }
    std::array<Slot, kSlots> slots_{};
    uint32_t count_ = 0;
};

struct DrawSetup {
    const ShaderRef* vertex = nullptr;
    const ShaderRef* pixel = nullptr;
    const gpu::State* state = nullptr;
    gpu::Format target = gpu::FORMAT_BGRA8;
    uint16_t stride = 0;        // the draw's vertex stride
    // The layout of kept geometry whose vertices are stored packed; null: float4s, stride bytes a vertex.
    const jet2gxm::VertexLayout* layout = nullptr;
    bool index32 = false;
    bool without_blur = false;  // blur_is_off(...)
    bool without_test = false;  // the alpha test cannot fail (alpha.h)
    bool without_scale = false;  // scale_is_one(...), used with without_blur
    bool whole_vertex = false;   // the whole vertex program, whatever the pixel program reads
};

struct DrawPrograms {
    void* vertex = nullptr;     // SceGxmVertexProgram*
    void* fragment = nullptr;   // SceGxmFragmentProgram*
    uint16_t vertex_buffer_bytes = 0, pixel_buffer_bytes = 0;   // 0: nothing to set as uniform buffer 0
    uint8_t samplers = 0, cubes = 0;                            // of the fragment program
    bool vertex_fallback = false, pixel_fallback = false;
    bool fragment_discards_or_writes_depth = false;   // of the fragment program that is bound (bank flags)
    bool vertex_trimmed = false;                      // the vertex program writes only an outputs word
};

struct ProgramStats {
    uint32_t last_used_hits = 0, table_hits = 0;
    uint32_t vertex_programs = 0, fragment_programs = 0, registered = 0;
    uint32_t failures = 0;           // draws that got no programs: the patcher refused, or a table is full
    uint32_t approximated_blends = 0;   // fragment programs patched with an approximated blend
    // pairs made (not draws) with a vertex program written for a word, and pairs that wanted one the bank lacks
    uint32_t trimmed_pairs = 0, wanted_pairs = 0;
};

// About 300 KB: allocate it on the heap. Not thread-safe: the render thread's, as the patcher is.
class ProgramCache {
public:
    static constexpr uint32_t kVertexSlots = 1024, kFragmentSlots = 2048, kPairSlots = 4096;

    // `reference`: the bank of the frame compare's second programs (resolve_reference), or null. `log`: where the
    // vertex programs the bank lacks are asked for, or null.
    ProgramCache(const Bank& bank, PatcherBackend& backend, const Bank* reference = nullptr, LookupLog* log = nullptr);
    ~ProgramCache();
    ProgramCache(const ProgramCache&) = delete;
    ProgramCache& operator=(const ProgramCache&) = delete;

    // The programs for a draw. Nothing is allocated when the combination has been drawn before. False when there are
    // none (counted in stats().failures): the draw must be skipped.
    bool programs_for(const DrawSetup& setup, DrawPrograms* out);

    const ProgramStats& stats() const { return stats_; }

private:
    struct Key {
        uint64_t a, b;
        bool operator==(const Key& other) const { return a == other.a && b == other.b; }
    };
    enum class Registration : uint8_t { kNone, kDone, kFailed };

    // The program of an entry number: the main bank's below its size, the reference bank's from there.
    BankProgram program_at(int32_t entry) const;
    // The entry of the vertex program written for `outputs`, the word of the fragment program it is paired with, or
    // -1: there is nothing to trim, or (with *wanted set) the bank lacks it.
    int32_t trimmed_vertex(const DrawSetup& setup, uint16_t outputs, bool* wanted) const;
    bool registered(int32_t entry, uintptr_t* id);
    // The vertex program for a draw's vertices: of setup.layout, or float4s of setup.stride bytes.
    void* vertex_program(int32_t entry, uint16_t mask, const DrawSetup& setup);
    void* fragment_program(int32_t entry, const FragmentPatch& patch, bool approximated);

    const Bank& bank_;
    const Bank* reference_;
    PatcherBackend& backend_;
    LookupLog* log_;
    std::vector<uintptr_t> ids_;   // by entry number (program_at)
    std::vector<Registration> registrations_;
    FlatTable<void*, kVertexSlots> vertex_programs_;
    FlatTable<void*, kFragmentSlots> fragment_programs_;
    FlatTable<DrawPrograms, kPairSlots> pairs_;
    Key last_key_{~uint64_t{0}, ~uint64_t{0}};
    DrawPrograms last_;
    ProgramStats stats_;
};

}  // namespace jet2::gxm
