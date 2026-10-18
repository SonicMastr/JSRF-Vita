#include <rhi/gxm_diagnostic.h>
#include "diagnostic_support.h"
#include "memory_vita.h"
#include "display_vita.h"
#include "stream_slots.h"
#include "fragment_programs_vita.h"
#include "combiner_programs_vita.h"
#include "vertex_programs_vita.h"
#include "vertex_fallback.h"
#include "point_programs_vita.h"
#include "texture_memory_vita.h"
#include "gxm_diagnostic_shaders.h"
#include "raster_vita.h"
#include "target_surfaces_vita.h"
#include "../pass_clear.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#if defined(JSRF_ENABLE_RAZOR)
#include <xplat/profile.h>
#endif

namespace rhi {
namespace {
constexpr uint32_t kSlotCount = gxm::kDiagnosticSlotCount, kSlotBytes = gxm::kDiagnosticSlotBytes;
void* host_allocate(void*, SceSize bytes) { return std::malloc(bytes); }
void host_free(void*, void* memory) { std::free(memory); }
struct FallbackDraw {
    FrameList storage;
    DrawCall draw;
};

class Diagnostic final : public GxmDiagnosticBackend {
public:
    Diagnostic(const GpuOptions& options, GxmVertexBank bank, GxmCombinerBank combiners, GxmTextureBudget textures) :
        options_(options), vertex_bank_(bank), combiner_bank_(combiners), texture_budget_(textures),
        textures_(textures.bytes,textures.images), texture_memory_(textures.bytes) {}
    ~Diagnostic() override;
    bool initialize(GxmStreamPool pool, std::string& err);
    bool execute(const FrameList& frame, std::string& err) override;
    const char* name() const override { return "gxm-diagnostic"; }
    bool read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) override;
    bool read_display_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) override;
    bool poison_completed_geometry(std::string& err) override;
    void report_statistics() override;
    GxmTextureStatistics texture_statistics() const override;
    GxmVertexStatistics vertex_statistics() const override;
    GxmCombinerStatistics combiner_statistics() const override {
        return {combiners_.specialized_draws(),combiners_.generic_draws(),combiners_.bank_misses(),combiners_.budget_rejections()};
    }
private:
    bool acquire(gxm::StreamLease& lease, std::string& err);
    bool end_scene(const gxm::StreamLease& lease, std::string& err);
    bool flush_geometry(gxm::StreamLease& lease, std::string& err);
    bool clear(const ClearOp&, const Viewport&, gxm::StreamLease&, std::string&);
    void poll();
    GpuOptions options_;
    GxmVertexBank vertex_bank_;
    GxmCombinerBank combiner_bank_;
    GxmTextureBudget texture_budget_;
    gxm::VertexPrograms native_programs_;
    gxm::CombinerPrograms combiners_;
    gxm::PointPrograms points_;
    NativeVertexFallback native_fallback_;
    gxm::StreamSlots slots_{kSlotCount, kSlotBytes, gxm::CompletionStage::Vertex};
    std::array<gxm::MappedMemory, 4> rings_;
    std::array<gxm::MappedMemory, 3> patch_memory_;
    gxm::MappedMemory geometry_, color_, depth_memory_;
    gxm::Display display_;
    void* host_memory_ = nullptr;
    SceGxmContext* context_ = nullptr;
    SceGxmShaderPatcher* patcher_ = nullptr;
    SceGxmShaderPatcherId vertex_id_ = nullptr, fragment_id_ = nullptr;
    SceGxmVertexProgram* vertex_ = nullptr;
    SceGxmVertexProgram* wide_vertex_ = nullptr;
    std::array<SceGxmVertexProgram*,2> texture_vertices_{};
    SceGxmShaderPatcherId texture_vertex_id_ = nullptr, texture_fragment_id_ = nullptr;
    SceGxmShaderPatcherId linear_fragment_id_ = nullptr;
    std::array<const SceGxmProgramParameter*, 2> texture_uniforms_{};
    std::array<const SceGxmProgramParameter*, 5> linear_uniforms_{};
    gxm::FragmentPrograms fragments_;
    gxm::FragmentPrograms texture_fragments_;
    gxm::FragmentPrograms linear_fragments_;
    gxm::TextureHeap textures_;
    gxm::TextureMemory texture_memory_;
    gxm::TargetSurfaces targets_;
    uint64_t completed_textures_ = 0, texture_waits_ = 0;
    SceGxmRenderTarget* target_ = nullptr;
    SceGxmColorSurface surface_{};
    SceGxmDepthStencilSurface depth_{};
    SceGxmDepthStencilSurface unused_depth_{};
    bool depth_history_ = false;
    volatile unsigned* notifications_ = nullptr;
    uint32_t fragment_serial_ = 0;
    uint64_t frames_ = 0, bytes_ = 0, waits_ = 0, flushes_ = 0;
    uint64_t depth_scenes_ = 0, depth_loads_ = 0;
    uint64_t scenes_ = 0;
    bool initialized_ = false, scene_open_ = false, failed_ = false, reported_ = false;
};

bool Diagnostic::initialize(GxmStreamPool pool, std::string& err) {
    using namespace gxm;
    SceGxmInitializeParams init{};
    init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    display_.configure(init);
    if (!check(sceGxmInitialize(&init), "initialize", err)) return false;
    initialized_ = true;
    notifications_ = sceGxmGetNotificationRegion();
    for (unsigned i = 0; i <= kSlotCount; ++i) notifications_[i] = 0;
    const uint32_t sizes[] = {SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE, SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE,
        SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE, SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE};
    for (unsigned i = 0; i < rings_.size(); ++i) {
        // SDK context.h: the vertex ring is 2 MiB of GPU-readable PDS/uniform
        // storage. Uncached contiguous LPDDR2 preserves its access and size
        // while leaving ordinary main pages for future host thread stacks.
        const auto ring_pool = i == 1 ? MemoryPool::UncachedContiguous : MemoryPool::UncachedMain;
        if (!rings_[i].allocate(sizes[i], ring_pool, i == 3 ? Mapping::FragmentUsse : Mapping::Data, err)) return false;
    }
    host_memory_ = std::calloc(1, SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    if (!host_memory_) { err = "GXM context host allocation failed"; return false; }
    SceGxmContextParams cp{};
    cp.hostMem = host_memory_; cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    cp.vdmRingBufferMem = rings_[0].data(); cp.vdmRingBufferMemSize = rings_[0].size();
    cp.vertexRingBufferMem = rings_[1].data(); cp.vertexRingBufferMemSize = rings_[1].size();
    cp.fragmentRingBufferMem = rings_[2].data(); cp.fragmentRingBufferMemSize = rings_[2].size();
    cp.fragmentUsseRingBufferMem = rings_[3].data(); cp.fragmentUsseRingBufferMemSize = rings_[3].size();
    cp.fragmentUsseRingBufferOffset = rings_[3].usse_offset();
    if (!check(sceGxmCreateContext(&cp, &context_), "create context", err)) return false;
    if (!patch_memory_[0].allocate(64u << 10, MemoryPool::UncachedMain, Mapping::Data, err) ||
        // M16 live-bank replay: the eighth measured program exhausts the
        // former 64 KiB at 62,984 allocated bytes (OUT_OF_VERTEX_USSE_MEMORY).
        // Reserve 128 KiB; verify live pixels and the unchanged host reserve.
        !patch_memory_[1].allocate(128u << 10, MemoryPool::UncachedMain, Mapping::VertexUsse, err) ||
        // M16-D8: at most 32 full fixed pairs plus 32 native pairs can
        // retain the generic combiner. Its strict GXP is about 38 KiB;
        // 3 MiB includes those 64 copies, simple families and patcher overhead.
        // M16 memory ruling: use uncached contiguous LPDDR2 for shader code
        // to leave ordinary main RAM for the guest, depth backing and rings.
        !patch_memory_[2].allocate(3u << 20, MemoryPool::UncachedContiguous, Mapping::FragmentUsse, err)) return false;
    SceGxmShaderPatcherParams pp{};
    pp.hostAllocCallback = host_allocate; pp.hostFreeCallback = host_free;
    pp.bufferMem = patch_memory_[0].data(); pp.bufferMemSize = patch_memory_[0].size();
    pp.vertexUsseMem = patch_memory_[1].data(); pp.vertexUsseMemSize = patch_memory_[1].size();
    pp.vertexUsseOffset = patch_memory_[1].usse_offset();
    pp.fragmentUsseMem = patch_memory_[2].data(); pp.fragmentUsseMemSize = patch_memory_[2].size();
    pp.fragmentUsseOffset = patch_memory_[2].usse_offset();
    if (!check(sceGxmShaderPatcherCreate(&pp, &patcher_), "create patcher", err)) return false;
    const auto* vp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmDiagnosticVertex);
    const auto* fp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmDiagnosticFragment);
    if (!check(sceGxmProgramCheck(vp), "check vertex binary", err) ||
        !check(sceGxmProgramCheck(fp), "check fragment binary", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, vp, &vertex_id_), "register vertex", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, fp, &fragment_id_), "register fragment", err)) return false;
    SceGxmVertexAttribute attributes[2]{};
    const char* names[] = {"position", "color"};
    for (unsigned i = 0; i < 2; ++i) {
        const auto* parameter = sceGxmProgramFindParameterByName(vp, names[i]);
        if (!parameter || sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
            sceGxmProgramParameterGetComponentCount(parameter) != 4) {
            err = "GXM diagnostic attribute reflection mismatch"; return false;
        }
        attributes[i].streamIndex = 0; attributes[i].offset = i * 16;
        attributes[i].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; attributes[i].componentCount = 4;
        attributes[i].regIndex = sceGxmProgramParameterGetResourceIndex(parameter);
    }
    const SceGxmVertexStream stream{32, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_, vertex_id_, attributes, 2, &stream, 1, &vertex_),
            "patch vertex", err) ||
        !fragments_.initialize(patcher_, fragment_id_, vp, err)) return false;
    const SceGxmVertexStream wide_stream{48, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_, vertex_id_, attributes, 2, &wide_stream, 1, &wide_vertex_),
            "patch wide color vertex", err)) return false;
    const auto* texture_vp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmTextureVertex);
    const auto* texture_fp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmTextureFragment);
    if (!check(sceGxmProgramCheck(texture_vp), "texture vertex binary", err) ||
        !check(sceGxmProgramCheck(texture_fp), "texture fragment binary", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, texture_vp, &texture_vertex_id_), "register texture vertex", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, texture_fp, &texture_fragment_id_), "register texture fragment", err))
        return false;
    const char* texture_names[] = {"position", "color", "uv"};
    SceGxmVertexAttribute texture_attributes[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        const auto* parameter = sceGxmProgramFindParameterByName(texture_vp, texture_names[i]);
        if (!parameter || sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
            sceGxmProgramParameterGetComponentCount(parameter) != 4) {
            err = "GXM texture attribute reflection mismatch"; return false;
        }
        texture_attributes[i].streamIndex = 0; texture_attributes[i].offset = i * 16;
        texture_attributes[i].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; texture_attributes[i].componentCount = 4;
        texture_attributes[i].regIndex = sceGxmProgramParameterGetResourceIndex(parameter);
    }
    const auto* sampler = sceGxmProgramFindParameterByName(texture_fp, "source");
    if (!sampler || sceGxmProgramParameterGetCategory(sampler) != SCE_GXM_PARAMETER_CATEGORY_SAMPLER ||
        sceGxmProgramParameterGetResourceIndex(sampler) != 0) {
        err = "GXM texture sampler reflection mismatch"; return false;
    }
    const char* uniform_names[] = {"stage_color", "stage_alpha"};
    for (unsigned i = 0; i < texture_uniforms_.size(); ++i) {
        texture_uniforms_[i] = sceGxmProgramFindParameterByName(texture_fp, uniform_names[i]);
        if (!texture_uniforms_[i] ||
            sceGxmProgramParameterGetCategory(texture_uniforms_[i]) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM ||
            sceGxmProgramParameterGetComponentCount(texture_uniforms_[i]) != 4) {
            err = "GXM texture uniform reflection mismatch"; return false;
        }
    }
    const SceGxmVertexStream texture_streams[]={{48,SCE_GXM_INDEX_SOURCE_INDEX_16BIT},
                                               {0,SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
    for (unsigned variant=0; variant<texture_vertices_.size(); ++variant) {
        // This compact layout has only UV0. Selecting absent UV1 fetches
        // default xy=(0,0) from the existing immutable native zero stream.
        texture_attributes[2].streamIndex=uint16_t(variant);
        texture_attributes[2].offset=variant ? 0 : 32;
        if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_,texture_vertex_id_,texture_attributes,3,
                   texture_streams,2,&texture_vertices_[variant]),"patch texture UV selection",err)) return false;
    }
    if (!texture_fragments_.initialize(patcher_,texture_fragment_id_,texture_vp,err,FragmentFamily::Point)) return false;
    const auto* linear_fp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmTextureLinearFragment);
    if (!check(sceGxmProgramCheck(linear_fp), "linear texture fragment binary", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, linear_fp, &linear_fragment_id_), "register linear texture", err))
        return false;
    const auto* linear_sampler = sceGxmProgramFindParameterByName(linear_fp, "source");
    if (!linear_sampler || sceGxmProgramParameterGetCategory(linear_sampler) != SCE_GXM_PARAMETER_CATEGORY_SAMPLER ||
        sceGxmProgramParameterGetResourceIndex(linear_sampler) != 0) {
        err = "GXM linear texture sampler reflection mismatch"; return false;
    }
    const char* linear_names[] = {"stage_color", "stage_alpha", "sampling", "sampling_filters", "sampling_addressing"};
    for (unsigned i = 0; i < linear_uniforms_.size(); ++i) {
        linear_uniforms_[i] = sceGxmProgramFindParameterByName(linear_fp, linear_names[i]);
        if (!linear_uniforms_[i] ||
            sceGxmProgramParameterGetCategory(linear_uniforms_[i]) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM ||
            sceGxmProgramParameterGetComponentCount(linear_uniforms_[i]) != 4) {
            err = "GXM linear texture uniform reflection mismatch"; return false;
        }
    }
    if (!linear_fragments_.initialize(patcher_, linear_fragment_id_, texture_vp, err, FragmentFamily::Linear)) return false;
    if (!points_.initialize(patcher_,err) || !combiners_.initialize(patcher_,combiner_bank_,err) || !native_programs_.initialize(patcher_,vertex_bank_,
        {fragment_id_,texture_fragment_id_,linear_fragment_id_,combiners_.fragment_id()},err)) return false;
    if (!color_.allocate(640 * 480 * 4, MemoryPool::Cdram, Mapping::Data, err) ||
        !geometry_.allocate(kSlotCount * kSlotBytes,
            pool == GxmStreamPool::Cdram ? MemoryPool::Cdram : MemoryPool::UncachedMain, Mapping::Data, err)) return false;
    // M3b back-buffer contract: the first frame is black, and a frame without
    // a color clear retains prior pixels. Initialize once, outside submission.
    auto* pixels = static_cast<uint32_t*>(color_.data());
    for (unsigned i = 0; i < 640 * 480; ++i) pixels[i] = 0xFF000000;
    SceGxmRenderTargetParams rp{};
    rp.width = 640; rp.height = 480; rp.scenesPerFrame = 1;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
    if (!check(sceGxmCreateRenderTarget(&rp, &target_), "create target", err) ||
        !check(sceGxmColorSurfaceInit(&surface_, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
            SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 640, 480, 640, color_.data()),
            "create surface", err) ||
        // SDK graphics 3.2: uncached physical-contiguous LPDDR2 also supports
        // writable GPU surfaces. Keep DF32/S8 bytes and history, leaving
        // ordinary main pages available for the host's future thread reserve.
        !depth_memory_.allocate(640 * 480 * 5, MemoryPool::UncachedContiguous, Mapping::Data, err) ||
        !check(sceGxmDepthStencilSurfaceInit(&depth_, SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
            SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR, 640, depth_memory_.data(),
            static_cast<uint8_t*>(depth_memory_.data()) + 640 * 480 * 4), "create depth/stencil surface", err) ||
        !check(sceGxmDepthStencilSurfaceInitDisabled(&unused_depth_), "disable unused depth surface", err)) return false;
    // SDK surface.h: background seeds initial tile values, force store/load
    // preserve later history; DF32/S8 avoids a quantization on scene reload.
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&depth_, 1);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&depth_, 0);
    sceGxmDepthStencilSurfaceSetForceStoreMode(&depth_, SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED);
    return display_.initialize(patcher_, color_.data(), err);
}

void Diagnostic::poll() {
    for (uint32_t i = 0; i < kSlotCount; ++i)
        slots_.observe(i, gxm::CompletionStage::Vertex, notifications_[i]);
}

bool Diagnostic::acquire(gxm::StreamLease& lease, std::string& err) {
    poll();
    if (slots_.acquire(lease)) return true;
    // Only wait on a bounded pool's pending vertex stage. No per-draw memory
    // allocations or global finish in the submission loop (M16-D8).
    for (uint32_t i = 0; i < kSlotCount; ++i) {
        const auto pending = slots_.pending(i);
        if (!pending) continue;
        const SceGxmNotification done{notifications_ + i, pending->notification};
        ++waits_;
        if (!gxm::check(sceGxmNotificationWait(&done), "wait for geometry", err)) return false;
        poll();
        if (slots_.acquire(lease)) return true;
    }
    err = "GXM geometry ownership exhausted";
    return false;
}

bool Diagnostic::end_scene(const gxm::StreamLease& lease, std::string& err) {
    ++fragment_serial_;
    if (!fragment_serial_) ++fragment_serial_;
    const SceGxmNotification vertex_done{notifications_ + lease.slot, lease.notification};
    const SceGxmNotification fragment_done{notifications_ + kSlotCount, fragment_serial_};
    const int status = sceGxmEndScene(context_, &vertex_done, &fragment_done);
    scene_open_ = status < 0;
    // Even a failed submission never releases possibly referenced bytes. The
    // failed backend can only drain and tear down, not accept another frame.
    if (!slots_.submit(lease)) { err = "GXM invalid submission lease"; failed_ = true; return false; }
    if (!gxm::check(status, "end scene", err)) { failed_ = true; return false; }
    return true;
}

bool Diagnostic::flush_geometry(gxm::StreamLease& lease, std::string& err) {
    // SDK sceGxmMidSceneFlush / VitaSDK SceGxmMidSceneFlags: submit vertex
    // work with a retirement notification while keeping the same scene open.
    // This avoids a full-frame pool or splitting a pass into new scenes.
    const SceGxmNotification done{notifications_ + lease.slot, lease.notification};
    const int status = sceGxmMidSceneFlush(context_, SCE_GXM_MIDSCENE_PRESERVE_DEFAULT_UNIFORM_BUFFERS, nullptr, &done);
    if (!slots_.submit(lease) || !gxm::check(status, "flush geometry", err)) { failed_ = true; return false; }
    ++flushes_;
    return acquire(lease, err);
}

bool Diagnostic::clear(const ClearOp& op, const Viewport& viewport, gxm::StreamLease& lease, std::string& err) {
    if (!op.color && !op.depth && !op.stencil) return true;
    constexpr uint32_t vertex_bytes = 3 * 32 + 32, index_bytes = 16;
    const auto remaining = slots_.remaining(lease);
    if (!remaining) { err = "GXM clear has no recording lease"; return false; }
    if (*remaining < vertex_bytes + index_bytes && !flush_geometry(lease, err)) return false;
    const auto vertices = slots_.allocate(lease, vertex_bytes, 16);
    const auto indices = slots_.allocate(lease, index_bytes, 16);
    if (!vertices || !indices) { err = "GXM clear geometry reservation differs"; return false; }
    auto* base = static_cast<uint8_t*>(geometry_.data());
    float values[3][8]{};
    gxm::clear_vertices(op, values);
    std::memcpy(base + vertices->offset, values, sizeof values);
    std::memset(base + vertices->offset + sizeof values, 0, vertex_bytes - sizeof values);
    auto* order = reinterpret_cast<uint16_t*>(base + indices->offset);
    order[0] = 0; order[1] = 1; order[2] = 2;
    sceGxmSetVertexProgram(context_, vertex_);
    sceGxmSetFragmentProgram(context_, fragments_.get({}));
    gxm::set_raster(context_, gxm::clear_state(op));
    // SDK context.h: primitive and polygon mode are independent. A preceding
    // line draw must not turn this triangle-based clear into an outline.
    sceGxmSetFrontPolygonMode(context_, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    gxm::set_viewport(context_, viewport);
    // SDK graphics 2/11: clears are geometry inside the current scene. HSR
    // can eliminate covered clear fragments without a surface round trip.
    bytes_ += sizeof values + 6;
    return gxm::check(sceGxmSetVertexStream(context_, 0, base + vertices->offset), "clear stream", err) &&
        gxm::check(sceGxmDraw(context_, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, order, 3), "ordered clear", err);
}

bool Diagnostic::execute(const FrameList& frame, std::string& err) {
#if defined(JSRF_ENABLE_RAZOR)
    xplat::ProfileScope profile("GXM RHI execute");
#endif
    if (failed_) { err = "GXM backend failed earlier"; return false; }
    err = gxm::diagnostic_error(frame);
    if (!err.empty()) return false;
    if (frames_ && notifications_[kSlotCount] == fragment_serial_) completed_textures_ = frames_;
    targets_.retire(textures_, completed_textures_);
    auto proposed_textures = textures_;
    gxm::TexturePlan texture_plan;
    gxm::TextureFailure texture_failure;
    for (unsigned attempt=0;;++attempt) {
        proposed_textures = textures_;
        const bool prepared = proposed_textures.prepare(frame, frames_ + 1, completed_textures_, texture_plan, err, &texture_failure);
        if (prepared) {
            err = gxm::diagnostic_target_error(frame, texture_plan);
            if (!err.empty()) return false;
            if (targets_.admits(texture_plan, err)) break;
        } else if (texture_failure != gxm::TextureFailure::BudgetExceeded) return false;
        if (attempt || completed_textures_ == frames_) return false;
        // Only pool pressure waits on fragments. Replan once; live resources
        // and same-scene revisions cannot be recovered by waiting here.
        const SceGxmNotification done{notifications_ + kSlotCount, fragment_serial_};
        ++texture_waits_;
        if (!gxm::check(sceGxmNotificationWait(&done), "wait for texture pool", err)) { failed_ = true; return false; }
        completed_textures_ = frames_;
        targets_.retire(textures_, completed_textures_);
    }
    // Every family preflights before any creates a missing variant.
    if (!combiners_.admits(frame,err)) return false;
    if (!fragments_.admits(frame, err) || !texture_fragments_.admits(frame, err) || !linear_fragments_.admits(frame, err))
        return false;
    std::vector<std::optional<unsigned>> native_draws;
    // Fixed vertices share native's bounded pair cache. Check it before any
    // fragment family patches GPU handles, so overflow leaves live keys intact.
    const auto vertex_admitted=native_programs_.admits(frame,err,combiners_.preview(frame));
    if (vertex_admitted!=gxm::PrepareResult::Ready) return false;
    const auto combiner_prepared=combiners_.prepare(frame,err);
    if (combiner_prepared!=gxm::PrepareResult::Ready) {
        failed_=combiner_prepared==gxm::PrepareResult::DriverFailure; return false;
    }
    const auto native_prepared = native_programs_.prepare(frame,native_draws,err,combiners_.selections());
    if (native_prepared != gxm::PrepareResult::Ready) {
        failed_ = native_prepared == gxm::PrepareResult::DriverFailure; return false;
    }
    // Both paths read owned snapshots only. Admitted draws retain their raw
    // compact arena; rejected draws become bounded diagnostic CPU vertices.
    std::vector<std::unique_ptr<FallbackDraw>> fallbacks(frame.draws().size());
    for (size_t i=0;i<fallbacks.size();++i) if (frame.draws()[i].program.vertex == VertexMode::Nv2a && !native_draws[i]) {
        auto fallback = std::make_unique<FallbackDraw>();
        if (!gxm::vertex_fallback(frame,frame.draws()[i],native_fallback_,fallback->storage,fallback->draw,err)) return false;
        fallbacks[i] = std::move(fallback);
    }
    const auto prepared = fragments_.prepare(frame, err);
    if (prepared != gxm::PrepareResult::Ready) {
        // A budget rejection is recoverable and changed no programs or GPU
        // state. A patcher failure drains/tears down without retrying handles.
        failed_ = prepared == gxm::PrepareResult::DriverFailure;
        return false;
    }
    const auto texture_prepared = texture_fragments_.prepare(frame, err);
    if (texture_prepared != gxm::PrepareResult::Ready) {
        failed_ = texture_prepared == gxm::PrepareResult::DriverFailure;
        return false;
    }
    const auto linear_prepared = linear_fragments_.prepare(frame, err);
    if (linear_prepared != gxm::PrepareResult::Ready) {
        failed_ = linear_prepared == gxm::PrepareResult::DriverFailure;
        return false;
    }
    std::vector<gxm::TextureDescriptors> texture_descriptors;
    if (!texture_memory_.descriptors(frame, texture_plan, texture_descriptors, err)) { failed_ = true; return false; }
    const auto target_prepared = targets_.prepare(texture_plan, texture_memory_, err);
    if (target_prepared != gxm::PrepareResult::Ready) {
        failed_ = target_prepared == gxm::PrepareResult::DriverFailure; return false;
    }
    texture_memory_.upload(frame, texture_plan);
    textures_ = std::move(proposed_textures);
    gxm::StreamLease lease{};
    const auto depth_work = gxm::depth_stencil_work_by_pass(frame);
    bool uses_depth = false, loads_depth = false, depth_attachment = true;
    bool* stored_depth = nullptr;
    Viewport target_viewport{};
    auto* base = static_cast<uint8_t*>(geometry_.data());
    size_t draw_index = 0;
    size_t clear_index = 0;
    size_t pass_index = 0;
    SceGxmVertexProgram* last_vertex = nullptr;
    std::optional<gxm::RasterState> last_raster;
    std::optional<SceGxmPolygonMode> last_polygon;
    for (const auto command : frame.commands()) {
        if (command == Command::BeginPass) {
            const auto& pass = texture_plan.passes[pass_index];
            auto op = frame.pass_clear(pass_index);
            auto* render_target = target_;
            auto* color_surface = &surface_;
            auto* depth_surface = &depth_;
            stored_depth = &depth_history_;
            target_viewport = {};
            bool history = depth_history_;
            if (pass.color) {
                const auto binding = targets_.binding(pass);
                render_target = binding.target; color_surface = binding.color;
                depth_surface = binding.depth; stored_depth = binding.depth_written;
                history = stored_depth && *stored_depth;
                bool absent_depth = true;
                op = detail::first_use_clear(op, *binding.color_written,
                    stored_depth ? *stored_depth : absent_depth);
                target_viewport.width = float(pass.color->desc.width);
                target_viewport.height = float(pass.color->desc.height);
            }
            depth_attachment = depth_surface != nullptr;
            if (!depth_attachment) op.depth = op.stencil = false;
            uses_depth = depth_attachment && (depth_work[pass_index] || op.depth || op.stencil);
            loads_depth = uses_depth && history && !(op.depth && op.stencil);
            ++pass_index;
            if (!acquire(lease, err)) { failed_ = true; break; }
            if (depth_surface) sceGxmDepthStencilSurfaceSetForceLoadMode(depth_surface,
                loads_depth ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
            if (!gxm::check(sceGxmBeginScene(context_, 0, render_target, nullptr, nullptr, nullptr, color_surface,
                uses_depth ? depth_surface : &unused_depth_), "begin scene", err)) {
                slots_.abort(lease); failed_ = true; break;
            }
            scene_open_ = true;
            // libgxm's 1e-5 W clamp stays on (its default, SDK context.h), as in the M17 renderer (spec M17-D4, amended
            // 2026-10-18): the GPU divides by w before it culls and clips, so a vertex behind the camera (the NV2A tail
            // keeps w's sign) would otherwise land mirrored and cull near-camera triangles.
            sceGxmSetWClampEnable(context_, SCE_GXM_WCLAMP_MODE_ENABLED);
            last_vertex = nullptr; last_raster.reset(); last_polygon.reset();
            if (!clear(op, target_viewport, lease, err)) { failed_ = true; break; }
            continue;
        }
        if (command == Command::EndPass) {
            if (!end_scene(lease, err)) { failed_ = true; break; }
            // SDK Graphics guide 3.5: fragment scenes execute in submission
            // order. The last scene notification therefore fences this frame's
            // target images; vertex-texture dependencies are not admitted.
            ++scenes_;
            if (uses_depth) { *stored_depth = true; ++depth_scenes_; }
            if (loads_depth) ++depth_loads_;
            continue;
        }
        if (command == Command::Clear) {
            auto op = frame.clears()[clear_index++];
            if (!depth_attachment) op.depth = op.stencil = false;
            if (!clear(op, target_viewport, lease, err)) { failed_ = true; break; }
            if (op.color || op.depth || op.stencil) { last_vertex = nullptr; last_raster.reset(); last_polygon.reset(); }
            continue;
        }
        if (command != Command::Draw) continue;
        const size_t i = draw_index;
        const auto& draw = fallbacks[i] ? fallbacks[i]->draw : frame.draws()[i];
        const auto native_index = native_draws[draw_index];
        const auto& source = fallbacks[i] ? fallbacks[i]->storage : frame;
        const auto& descriptors = texture_descriptors[draw_index++];
        const auto& texture = descriptors[0];
        const bool full = gxm::full_fragment(draw);
        const bool linear = texture && gxm::manual_texture_filter(draw.textures[0].sampler);
        auto* vertex = native_index ? native_programs_.vertex(*native_index) : draw.prim==Prim::PointList ? points_.vertex(draw) : full ? combiners_.vertex(draw) :
            (texture ? texture_vertices_[gxm::diagnostic_uv_variant(draw)&1] : (draw.layout.stride == 48 ? wide_vertex_ : vertex_));
        if (last_vertex != vertex) { sceGxmSetVertexProgram(context_, vertex); last_vertex = vertex; }
        auto* fragment = native_index ? native_programs_.fragment(*native_index) : full ? combiners_.fragment(draw.pipeline,draw_index-1) :
            (texture ? (linear ? linear_fragments_ : texture_fragments_) : fragments_).get(draw.pipeline);
        if (!fragment) { err = "GXM missing prepared fragment program"; failed_ = true; break; }
        sceGxmSetFragmentProgram(context_, fragment);
        const auto raster = gxm::raster_state(draw.pipeline, depth_attachment);
        if (!last_raster || !(*last_raster == raster)) { gxm::set_raster(context_, raster); last_raster = raster; }
        const bool lines = draw.prim == Prim::LineList || draw.prim == Prim::LineStrip;
        const auto polygon=draw.prim==Prim::PointList ? SCE_GXM_POLYGON_MODE_POINT :
            lines ? SCE_GXM_POLYGON_MODE_LINE : SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;
        if (!last_polygon || *last_polygon != polygon) {
            sceGxmSetFrontPolygonMode(context_, polygon);
            if (lines) sceGxmSetFrontPointLineWidth(context_, 1);
            last_polygon = polygon;
        }
        // Native tails already apply Xbox window-space/depth transforms.
        gxm::set_viewport(context_, frame.draws()[i].program.vertex == VertexMode::Nv2a ? target_viewport : draw.viewport);
        const auto remaining = slots_.remaining(lease);
        if (!remaining) { err = "GXM invalid recording lease"; failed_ = true; break; }
        if (*remaining < gxm::diagnostic_draw_bytes(draw) && !flush_geometry(lease, err)) {
            failed_ = true; break;
        }
        // Default uniform reservations are per draw, not sticky. Reserve
        // after any mid-scene geometry flush (SDK graphics guide 4.9/4.11).
        if (native_index && (!native_programs_.uniforms(context_,*native_index,draw,err) ||
            !native_programs_.zero_stream(context_,err))) { failed_ = true; break; }
        if (!native_index && texture && !full && (gxm::diagnostic_uv_variant(draw)&1) &&
            !native_programs_.zero_stream(context_,err)) { failed_=true; break; }
        if (full && !combiners_.uniforms(context_,draw,texture_plan.draws[draw_index-1],descriptors,err,draw_index-1)) {
            failed_=true; break;
        }
        if (texture && !full) {
            void* uniform_buffer = nullptr;
            const auto& stage = draw.program.stages[0];
            const float color_key[] = {float(stage.color_op), float(stage.color_arg1), float(stage.color_arg2), 0};
            const float alpha_key[] = {float(stage.alpha_op), float(stage.alpha_arg1), float(stage.alpha_arg2), 0};
            const auto& image = *texture_plan.draws[draw_index - 1][0];
            const auto sampling=gxm::texture_sampling(image.desc,draw.textures[0].sampler);
            const auto* color_parameter = linear ? linear_uniforms_[0] : texture_uniforms_[0];
            const auto* alpha_parameter = linear ? linear_uniforms_[1] : texture_uniforms_[1];
            if (!gxm::check(sceGxmSetFragmentTexture(context_, 0, &*texture), "set sampled texture", err) ||
                !gxm::check(sceGxmReserveFragmentDefaultUniformBuffer(context_, &uniform_buffer), "texture uniform reserve", err) ||
                !gxm::check(sceGxmSetUniformDataF(uniform_buffer, color_parameter, 0, 4, color_key), "texture color key", err) ||
                !gxm::check(sceGxmSetUniformDataF(uniform_buffer, alpha_parameter, 0, 4, alpha_key), "texture alpha key", err) ||
                (linear && (!gxm::check(sceGxmSetUniformDataF(uniform_buffer, linear_uniforms_[2], 0, 4, sampling.size.data()), "texture sampling size", err) ||
                    !gxm::check(sceGxmSetUniformDataF(uniform_buffer, linear_uniforms_[3], 0, 4, sampling.filters.data()), "texture sampling filters", err) ||
                    !gxm::check(sceGxmSetUniformDataF(uniform_buffer, linear_uniforms_[4], 0, 4, sampling.addressing.data()), "texture sampling addressing", err)))) {
                failed_ = true; break;
            }
        }
        const auto vertex_bytes=gxm::diagnostic_vertex_bytes(draw);
        const auto vertices = slots_.allocate(lease, (size_t(vertex_bytes) + 15) / 16 * 16 + 32, 16);
        const auto index_count = static_cast<uint32_t>(gxm::diagnostic_index_count(draw));
        const auto indices = slots_.allocate(lease, (size_t(index_count) * 2 + 15) / 16 * 16, 16);
        if (!vertices || !indices) {
            err = "GXM geometry preflight disagrees with allocation"; failed_ = true; break;
        }
        gxm::diagnostic_write_vertices(source,draw,base+vertices->offset);
        std::memset(base + vertices->offset + vertex_bytes, 0, vertices->size - size_t(vertex_bytes));
        auto* order = reinterpret_cast<uint16_t*>(base + indices->offset);
        gxm::diagnostic_write_indices(source, draw, order);
        bytes_ += vertex_bytes + uint64_t(index_count) * 2;
        const auto primitive = draw.prim == Prim::TriangleList ? SCE_GXM_PRIMITIVE_TRIANGLES :
            draw.prim == Prim::TriangleStrip ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP :
            draw.prim == Prim::PointList ? SCE_GXM_PRIMITIVE_POINTS : SCE_GXM_PRIMITIVE_LINES;
        if (!gxm::check(sceGxmSetVertexStream(context_, 0, base + vertices->offset), "set stream", err) ||
            !gxm::check(sceGxmDraw(context_, primitive, SCE_GXM_INDEX_FORMAT_U16, order, index_count), "draw", err)) {
            failed_ = true; break;
        }
    }
    const std::string draw_error = err;
    // A failed flush may already have submitted this lease. Close the scene
    // without reusing or submitting that lease again, then drain on teardown.
    if (scene_open_ && failed_ && !slots_.remaining(lease)) {
        const int status = sceGxmEndScene(context_, nullptr, nullptr);
        scene_open_ = status < 0;
        (void)gxm::check(status, "end failed scene", err);
    } else if (scene_open_) (void)end_scene(lease, err);
    if (failed_ && !draw_error.empty()) err = draw_error;
    if (failed_) return false;
    if (!display_.present(context_, err)) { failed_ = true; return false; }
    ++frames_;
    return true;
}

bool Diagnostic::read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
    if (failed_ || !frames_ || x >= 640 || y >= 480) { err = "GXM invalid readback"; return false; }
    const SceGxmNotification done{notifications_ + kSlotCount, fragment_serial_};
    if (!gxm::check(sceGxmNotificationWait(&done), "wait for readback", err)) return false;
    std::memcpy(rgba, static_cast<const uint8_t*>(color_.data()) + (size_t(y) * 640 + x) * 4, 4);
    return true;
}

bool Diagnostic::poison_completed_geometry(std::string& err) {
    if (failed_) { err = "GXM backend failed earlier"; return false; }
    for (uint32_t i = 0; i < kSlotCount; ++i) {
        const auto pending = slots_.pending(i);
        if (pending) {
            const SceGxmNotification done{notifications_ + i, pending->notification};
            if (!gxm::check(sceGxmNotificationWait(&done), "wait before poisoning geometry", err)) return false;
        }
    }
    poll();
    std::memset(geometry_.data(), 0xA5, geometry_.size());
    return true;
}

bool Diagnostic::read_display_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
    if (failed_) { err = "GXM backend failed earlier"; return false; }
    return display_.read_pixel(x, y, rgba, err);
}

void Diagnostic::report_statistics() {
    if (reported_) return;
    reported_ = true;
    if (!options_.log) return;
    // Keep the pair/source fields even when all five draw counters grow to
    // their full 64-bit decimal width (M16 admission statistics contract).
    char line[512];
    std::snprintf(line,sizeof line,"GXM texture budget: %u bytes; %u images; writable CDRAM",
        texture_budget_.bytes,texture_budget_.images);
    options_.log(line);
    std::snprintf(line, sizeof line, "GXM diagnostic: %llu frames, %llu geometry bytes, %llu vertex waits, %llu mid-scene flushes; %u-byte fixed pool; %u fragment programs",
        static_cast<unsigned long long>(frames_), static_cast<unsigned long long>(bytes_),
        static_cast<unsigned long long>(waits_), static_cast<unsigned long long>(flushes_), geometry_.size(),
        fragments_.size() + texture_fragments_.size() + linear_fragments_.size() + combiners_.size());
    options_.log(line);
    std::snprintf(line, sizeof line, "GXM depth history: %llu scenes, %llu forced loads; %u-byte back-buffer uncached-contiguous-main backing",
        static_cast<unsigned long long>(depth_scenes_), static_cast<unsigned long long>(depth_loads_), depth_memory_.size());
    options_.log(line);
    std::snprintf(line, sizeof line, "GXM passes: %llu scenes; %u native color targets, %u depth images",
        static_cast<unsigned long long>(scenes_), unsigned(targets_.colors()), unsigned(targets_.depths()));
    options_.log(line);
    // SDK shader_patcher.h: report actual allocations, independently of the
    // reserved mapped pools and geometry/texture traffic.
    if (patcher_) {
        std::snprintf(line,sizeof line,
            "GXM patcher: %u host bytes, %u buffer bytes, %u vertex USSE bytes, %u fragment USSE bytes / %u reserved in uncached contiguous main",
            sceGxmShaderPatcherGetHostMemAllocated(patcher_),sceGxmShaderPatcherGetBufferMemAllocated(patcher_),
            sceGxmShaderPatcherGetVertexUsseMemAllocated(patcher_),sceGxmShaderPatcherGetFragmentUsseMemAllocated(patcher_),
            unsigned(patch_memory_[2].size()));
        options_.log(line);
    }
    const auto combo=combiner_statistics();
    std::snprintf(line,sizeof line,"GXM combiner admission: %llu specialized, %llu generic draws; %llu bank misses, %llu budget rejects",
        static_cast<unsigned long long>(combo.specialized_draws),static_cast<unsigned long long>(combo.generic_draws),
        static_cast<unsigned long long>(combo.bank_misses),static_cast<unsigned long long>(combo.budget_rejections));
    options_.log(line);
    const auto native = vertex_statistics();
    std::snprintf(line,sizeof line,"GXM fixed vertex admission: %llu GPU draws; shared 32-pair bound",
        static_cast<unsigned long long>(native.fixed_gpu_draws));
    options_.log(line);
    std::snprintf(line,sizeof line,"GXM native vertex admission: %llu GPU, %llu CPU draws; %llu bank misses, %llu numeric rejects, %llu budget rejects; %u retained program pairs; %u registered vertex sources",
        static_cast<unsigned long long>(native.gpu_draws),static_cast<unsigned long long>(native.cpu_draws),
        static_cast<unsigned long long>(native.bank_misses),static_cast<unsigned long long>(native.numeric_rejections),
        static_cast<unsigned long long>(native.budget_rejections),native.programs,native.registered_sources);
    options_.log(line);
    const auto texture = texture_statistics();
    std::snprintf(line, sizeof line,
        "GXM textures: %llu uploaded bytes, %llu initialized bytes, %llu copy-on-write images, %llu pool fragment waits; %u images, %u resident bytes; %llu preserved mip bytes",
        static_cast<unsigned long long>(texture.uploaded_bytes), static_cast<unsigned long long>(texture.initialized_bytes),
        static_cast<unsigned long long>(texture.copied_images), static_cast<unsigned long long>(texture.fragment_waits),
        unsigned(texture.resident_images), texture.resident_bytes,
        static_cast<unsigned long long>(texture.preserved_bytes));
    options_.log(line);
}

GxmTextureStatistics Diagnostic::texture_statistics() const {
    return {texture_memory_.upload_bytes(), texture_memory_.initialized_bytes(), texture_memory_.copied_images(),
            texture_waits_, textures_.resident_bytes(), textures_.resident_images(),texture_memory_.preserved_bytes()};
}
GxmVertexStatistics Diagnostic::vertex_statistics() const {
    const auto& s = native_programs_.statistics();
    return {s.gpu_draws,s.cpu_draws,s.bank_misses,s.numeric_rejections,s.budget_rejections,native_programs_.size(),s.fixed_gpu_draws,native_programs_.registered_sources()};
}

Diagnostic::~Diagnostic() {
    report_statistics();
    if (context_) {
        display_.close_scene(context_);
        if (scene_open_) (void)sceGxmEndScene(context_, nullptr, nullptr);
        sceGxmFinish(context_);
        // SDK graphics guide 4.10: drain and unbind before releasing programs.
        (void)sceGxmDestroyContext(context_);
    }
    std::free(host_memory_);
    display_.reset();
    targets_.reset();
    if (patcher_) {
        native_programs_.reset();
        points_.reset();
        combiners_.reset();
        if (vertex_) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_, vertex_);
        if (wide_vertex_) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_, wide_vertex_);
        for (auto* vertex : texture_vertices_)
            if (vertex) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_,vertex);
        fragments_.reset();
        texture_fragments_.reset();
        linear_fragments_.reset();
        if (vertex_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, vertex_id_);
        if (fragment_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, fragment_id_);
        if (texture_vertex_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, texture_vertex_id_);
        if (texture_fragment_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, texture_fragment_id_);
        if (linear_fragment_id_) (void)sceGxmShaderPatcherUnregisterProgram(patcher_, linear_fragment_id_);
        (void)sceGxmShaderPatcherDestroy(patcher_);
    }
    if (target_) (void)sceGxmDestroyRenderTarget(target_);
    geometry_.reset(); color_.reset(); depth_memory_.reset(); texture_memory_.reset();
    for (auto& memory : patch_memory_) memory.reset();
    for (auto& memory : rings_) memory.reset();
    if (initialized_) (void)sceGxmTerminate();
}
} // namespace

std::unique_ptr<GxmDiagnosticBackend> create_gxm_diagnostic_backend(
    GxmStreamPool pool, const GpuOptions& options, std::string& err, GxmVertexBank vertices, GxmCombinerBank combiners, GxmTextureBudget textures) {
    err=gxm::texture_budget_error(textures);
    if (!err.empty()) return nullptr;
    auto backend = std::make_unique<Diagnostic>(options,vertices,combiners,textures);
    if (!backend->initialize(pool, err)) return nullptr;
    return backend;
}
} // namespace rhi
