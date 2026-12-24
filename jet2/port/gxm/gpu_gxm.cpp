#include "gpu_gxm.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <unordered_map>
#include <utility>

#include "../profile/ab_switch.h"
#include "create_times.h"
#include "decode.h"
#include "draw_census.h"
#include "scans.h"
#include "texture_data.h"

namespace jet2::gxm {

namespace {

// A bank file is read into blocks of 16: its programs are aligned to 16 within it (bank.h).
struct alignas(16) BankChunk {
    uint8_t bytes[16];
};

// Reads a bank file into `image` and opens `bank` over it. Empty when it did; otherwise the line for the log.
std::string open_bank(const std::string& path, std::vector<BankChunk>& image, Bank& bank) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return "gxm: no shader bank at " + path;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    bool read = false;
    if (size > 0) {
        // In ordinary memory: the CPU reads it (the patcher registers programs from it), the GPU never does.
        image.resize((static_cast<size_t>(size) + sizeof(BankChunk) - 1) / sizeof(BankChunk));
        read = std::fread(image.data(), 1, static_cast<size_t>(size), file) == static_cast<size_t>(size);
    }
    std::fclose(file);
    if (!read || !bank.open(image.data(), static_cast<size_t>(size)))
        return "gxm: shader bank " + path + ": " + (read ? bank.error() : "cannot be read");
    return std::string();
}

// What counts misses when there is no miss file.
class NoMissWriter : public MissWriter {
public:
    bool append(const void*, size_t) override { return false; }
};

uint64_t now_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

GxmDevice* g_live_device = nullptr;  // for jet2_gxm_log_stats

// What device.cpp's Watch hands over for the CreateGeometry that follows it, and what that one then got
// (jet2_gxm_vertex_types, jet2_gxm_geometry_bytes). All on the thread that creates.
struct HandedTypes {
    unsigned char types[jet2gxm::kVertexAttributes] = {};
    unsigned attributes = 0;   // 0: nothing handed over
};
HandedTypes g_handed;
// And what its runs are made for (jet2_gxm_geometry_topology).
struct HandedTopology {
    uint32_t topology = ~0u, attributes = 0;
};
HandedTopology g_handed_topology;
unsigned g_made_bytes = 0;

// The kept meshes and what they take of the geometry arena, for the log.
struct KeptMeshes {
    uint32_t meshes = 0;
    uint64_t bytes = 0, float4_bytes = 0, cdram_bytes = 0;

    void add(const jet2gxm::KeptGeometry& geometry, bool made) {
        const jet2gxm::GeometryPlan& plan = geometry.plan;
        const uint32_t granule = jet2gxm::geometry_arena_spec().granule;
        // what the same mesh would take with its vertices as float4s
        const uint64_t as_float4s =
            (uint64_t{plan.source_stride} * plan.vertex_count + plan.index_bytes + granule - 1) / granule * granule;
        const uint32_t in_cdram = geometry.in_cdram ? geometry.memory.bytes : 0;
        if (made) {
            ++meshes;
            bytes += geometry.memory.bytes;
            float4_bytes += as_float4s;
            cdram_bytes += in_cdram;
        } else {
            --meshes;
            bytes -= geometry.memory.bytes;
            float4_bytes -= as_float4s;
            cdram_bytes -= in_cdram;
        }
    }
    std::string line() const {
        return "gxm: kept meshes " + std::to_string(meshes) + ", " + std::to_string(bytes) + " bytes (" +
               std::to_string(float4_bytes) + " as float4s), " + std::to_string(cdram_bytes) + " in CDRAM, " +
               std::to_string(bytes - cdram_bytes) + " in main memory";
    }
};

// M33a: a draw does not note the frame its textures, targets and geometry are read in. Only the memory of released
// objects looks at it (retire), and Release notes the frame it records the release in, which no earlier draw's is past
// (frames only count up), so a draw's note changes nothing (tests/device: a draw's memory outlives its release).
jet2::ab::Switch release_notes_use("JET2_M33_GXM_NOTE_USE");

}  // namespace

// In front of every block: how many owners still hold it.
struct alignas(std::max_align_t) StagingHeader {
    std::atomic<uint32_t> owners;
};

void* HeapStaging::allocate(uint32_t bytes) {
    void* const raw = alloc_(sizeof(StagingHeader) + bytes);
    if (!raw) return nullptr;
    auto* const header = new (raw) StagingHeader{{1}};
    live_.fetch_add(1, std::memory_order_relaxed);
    return header + 1;
}

bool HeapStaging::share(void* block) {
    (static_cast<StagingHeader*>(block) - 1)->owners.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void HeapStaging::release(void* block) {
    if (!block) return;
    StagingHeader* const header = static_cast<StagingHeader*>(block) - 1;
    // acquire and release: the last owner frees only after the other's reads
    if (header->owners.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    live_.fetch_sub(1, std::memory_order_relaxed);
    free_(header);
}

// The members in the order they depend on each other: they are destroyed from the last to the first.
struct GxmDevice::Impl {
    Impl(std::unique_ptr<RenderPlatform> render_platform, const GxmOptions& device_options)
        : platform(std::move(render_platform)),
          options(device_options),
          staging(options.staging_alloc, options.staging_free),
          texture_arena(platform->memory(), jet2gxm::texture_arena_spec()),
          geometry_arena(platform->memory(), jet2gxm::geometry_arena_spec()),
          target_arena(platform->memory(), jet2gxm::target_arena_spec()),
          textures(texture_arena),
          geometry(geometry_arena),
          targets(target_arena) {}

    std::unique_ptr<RenderPlatform> platform;  // owns the memory device: destroyed last
    GxmOptions options;

    std::unique_ptr<WakeSignal> consumer_wake, producer_wake, gpu_wake;
    std::vector<uint32_t> ring_memory;
    std::unique_ptr<Ring> ring;
    jet2gxm::MemoryBlock slot_block;
    std::unique_ptr<jet2gxm::FrameSlots> slots;
    std::unique_ptr<GpuProgress> progress;
    HeapStaging staging;
    InlineResourceWorker worker;
    std::unique_ptr<Recorder> recorder;

    // The scans of new textures and meshes on a thread of their own (scan_queue.h); null: the device thread scans at
    // creation. After staging, whose blocks the queue releases.
    std::unique_ptr<WakeSignal> scan_wake;
    std::unique_ptr<ScanQueue> scans;
    ScanTimes scan_times;
    // The kept meshes that hold triangle cells, and the bytes of their cells, for the census.
    uint32_t cells_meshes = 0, cells_bytes = 0;
    GeometryTimes geometry_times;
    bool census = false;   // the census lines are wanted (GxmOptions::census, JET2_GXM_CENSUS)

    jet2gxm::GpuArena texture_arena, geometry_arena, target_arena;
    jet2gxm::TextureStore textures;
    // The layouts of the meshes stored in the game's formats (JET2_GXM_PACK); they outlive the geometry.
    jet2gxm::VertexLayouts layouts;
    bool pack = true;
    KeptMeshes kept_meshes;
    jet2gxm::GeometryStore geometry;
    jet2gxm::TargetPool targets;

    std::vector<BankChunk> bank_image, reference_image;
    Bank bank, reference_bank;
    bool comparing = false;  // reference_bank is open: shot frames are drawn with both
    std::unique_ptr<MissWriter> miss_writer;
    std::unique_ptr<LookupLog> lookups;

    // The backend objects the game holds, and those released and waiting for the frame `first` to be done.
    std::vector<std::unique_ptr<gpu::Shader>> shaders;
    std::unordered_map<gpu::Texture*, std::unique_ptr<gpu::Texture>> live_textures;
    std::unordered_map<gpu::Geometry*, std::unique_ptr<gpu::Geometry>> live_geometry;
    std::vector<std::pair<uint32_t, std::unique_ptr<gpu::Texture>>> dead_textures;
    std::vector<std::pair<uint32_t, std::unique_ptr<gpu::Geometry>>> dead_geometry;

    // What a sampled unit gets when the game has bound nothing the program can sample.
    gpu::Texture* white_2d = nullptr;
    // JET2_GXM_DISCARD=keep: every program keeps the game's alpha test, for comparing on the device
    bool keep_alpha_test = false;
    // JET2_GXM_DISCARD=check: draws that draw nothing are recorded too, and the sink leaves them out itself (alpha.h)
    bool record_left_out = false;
    BlendedTest blended_test = BlendedTest::kRules;   // JET2_GXM_DISCARD=keep-blended or drop-blended (alpha.h)
    gpu::Texture* white_cube = nullptr;
    gpu::Sampler stand_in_sampler{};

    // JET2_GXM_ROWS (constant_plan.h): which rows of a vertex program's constants a draw writes.
    RowsMode rows_mode = RowsMode::kMesh;
    RunPass runs;   // JET2_GXM_RUNS
    std::vector<uint32_t> checked_frames;   // of kCheck: JET2_SHOT_FRAMES
    uint64_t address_wanted = 0;   // ConstantPlan::columns of every vertex shader so far

    bool started = false;  // the render thread runs
    uint64_t frames = 0, failed_creations = 0;
    Stats logged;          // as of the last stats line
    uint64_t logged_at_ns = 0;
    uint32_t grid_serials = 0;   // numbers each texture's alpha grid (region.h RegionMemo)
};

GxmDevice::GxmDevice(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options)
    : impl_(std::make_unique<Impl>(std::move(platform), options)) {}

GxmDevice::~GxmDevice() {
    Impl& i = *impl_;
    if (g_live_device == this) g_live_device = nullptr;
    if (i.started) {
        i.recorder->shutdown();  // the sink waits for the GPU: after this nothing reads the memory
        i.platform->join();
    }
    // after the render thread, which releases its share of the blocks first; the queue releases those never scanned
    if (i.scans) {
        i.scans->stop();
        i.platform->join_scan_thread();
        i.scans.reset();
    }
    if (i.slot_block.base) i.platform->memory().unmap_block(i.slot_block);
}

void GxmDevice::log(const std::string& line) const {
    if (impl_->options.log) impl_->options.log(line.c_str());
}

bool GxmDevice::load_bank() {
    Impl& i = *impl_;
    const std::string failed = open_bank(i.options.bank_path, i.bank_image, i.bank);
    if (!failed.empty()) {
        log(failed);
        return false;
    }
    if (i.options.miss_path.empty()) i.miss_writer = std::make_unique<NoMissWriter>();
    else i.miss_writer = std::make_unique<FileMissWriter>(i.options.miss_path);
    i.lookups = std::make_unique<LookupLog>(i.miss_writer.get());
    log("gxm: shader bank " + i.options.bank_path + ": " + std::to_string(i.bank.size()) + " programs; misses go to " +
        (i.options.miss_path.empty() ? std::string("nowhere") : i.options.miss_path));
    if (i.options.reference_bank_path.empty()) return true;
    const std::string reference_failed = open_bank(i.options.reference_bank_path, i.reference_image, i.reference_bank);
    if (!reference_failed.empty()) {
        log(reference_failed);
        return false;
    }
    i.comparing = true;
    log("gxm: frame compare: shot frames are drawn twice, again with the programs of " + i.options.reference_bank_path);
    return true;
}

bool GxmDevice::make_stand_in_textures() {
    Impl& i = *impl_;
    const uint32_t white = 0xFFFFFFFFu;
    gpu::SubData faces[6];
    for (gpu::SubData& face : faces) face = gpu::SubData{&white, 4, 4};
    gpu::TextureDesc desc;  // 1x1 BGRA8
    i.white_2d = CreateTexture(desc, faces);
    desc.kind = gpu::KIND_CUBE;
    i.white_cube = CreateTexture(desc, faces);
    i.stand_in_sampler.minLinear = i.stand_in_sampler.magLinear = 1;
    for (uint8_t& address : i.stand_in_sampler.address) address = gpu::ADDRESS_CLAMP;
    i.stand_in_sampler.maxAnisotropy = 1;
    const char* discard = std::getenv("JET2_GXM_DISCARD");
    i.keep_alpha_test = discard != nullptr && std::strcmp(discard, "keep") == 0;
    i.record_left_out = discard != nullptr && std::strcmp(discard, "check") == 0;
    i.blended_test = blended_test_named(discard);
    log(discard != nullptr && std::strcmp(discard, "check") == 0 ? "gxm: alpha test check: shot frames are drawn twice"
        : i.keep_alpha_test ? "gxm: alpha test kept in every program (JET2_GXM_DISCARD=keep)"
        : i.blended_test == BlendedTest::kKeep
            ? "gxm: alpha test kept in every blended draw (JET2_GXM_DISCARD=keep-blended)"
        : i.blended_test == BlendedTest::kDrop
            ? "gxm: alpha test dropped from every blended draw: NOT the game's picture (JET2_GXM_DISCARD=drop-blended)"
            : "gxm: alpha test removed from draws where it cannot fail");
    return i.white_2d && i.white_cube;
}

void GxmDevice::read_rows_mode() {
    Impl& i = *impl_;
    const char* rows = std::getenv("JET2_GXM_ROWS");
    i.rows_mode = rows_mode_named(rows);
    if (i.rows_mode == RowsMode::kCheck) i.checked_frames = frames_named(std::getenv("JET2_SHOT_FRAMES"));
    log(i.rows_mode == RowsMode::kAll       ? "gxm: every row of a program's constants is written (JET2_GXM_ROWS=all)"
        : i.rows_mode == RowsMode::kCheck && i.checked_frames.empty()
            ? "gxm: constant row check (JET2_GXM_ROWS=check), but no shot frames: nothing is checked"
        : i.rows_mode == RowsMode::kCheck ? "gxm: constant row check: shot frames are drawn twice"
                                          : "gxm: constants: only the rows a draw reads are written");
}

// JET2_GXM_PACK: how the vertices of kept meshes are stored (README).
void GxmDevice::read_pack_mode() {
    Impl& i = *impl_;
    const char* pack = std::getenv("JET2_GXM_PACK");
    i.pack = !(pack != nullptr && std::strcmp(pack, "0") == 0);
    log(i.pack ? "gxm: kept meshes are stored in the game's vertex formats"
               : "gxm: kept meshes are stored as float4s (JET2_GXM_PACK=0)");
}

// JET2_GXM_RUNS: whether runs of kept meshes that show nothing are left out (run_pass.h, README).
void GxmDevice::read_runs_mode() {
    Impl& i = *impl_;
    i.runs.configure(std::getenv("JET2_GXM_RUNS"), std::getenv("JET2_GXM_RUNS_SIZE"),
                     std::getenv("JET2_GXM_RUNS_GAP"));
    log(i.runs.mode_line());
}

// JET2_GXM_SCANS: where new textures and meshes are scanned (README).
void GxmDevice::start_scans() {
    Impl& i = *impl_;
    const char* value = std::getenv("JET2_GXM_SCANS");
    if (value != nullptr && std::strcmp(value, "inline") == 0) {
        log("gxm: new textures and meshes are scanned at creation (JET2_GXM_SCANS=inline)");
        return;
    }
    i.scan_wake = i.platform->make_wake_signal("jet2 scans");
    if (i.scan_wake) {
        i.scans = std::make_unique<ScanQueue>(i.staging, *i.scan_wake, i.options.scan_limit_bytes);
        if (!i.platform->start_scan_thread(*i.scans)) i.scans.reset();
    }
    log(i.scans ? "gxm: new textures and meshes are scanned on a thread of their own (JET2_GXM_SCANS=worker)"
                : "gxm: no scan thread: new textures and meshes are scanned at creation");
}

bool GxmDevice::init(uint32_t width, uint32_t height) {
    Impl& i = *impl_;
    i.census = i.options.census || census_wanted();
    if (!load_bank()) return false;
    read_rows_mode();
    read_pack_mode();
    read_runs_mode();

    i.consumer_wake = i.platform->make_wake_signal("jet2 ring records");
    i.producer_wake = i.platform->make_wake_signal("jet2 ring room");
    i.gpu_wake = i.platform->make_wake_signal("jet2 gpu done");
    if (!i.consumer_wake || !i.producer_wake || !i.gpu_wake) {
        log("gxm: no wake signal");
        return false;
    }
    i.ring_memory.resize(i.options.ring_bytes / 4);
    i.ring = std::make_unique<Ring>(i.ring_memory.data(), i.options.ring_bytes, *i.consumer_wake, *i.producer_wake);

    // The frame slots: written once a frame by the CPU, so uncached main memory the GPU only reads (memory.h).
    std::string error;
    const uint32_t slot_block_bytes = jet2gxm::round_to_granule(
        jet2gxm::FrameSlots::kSlots * i.options.slot_bytes, jet2gxm::MemoryKind::UncachedMain);
    if (!i.platform->memory().map_block("jet2 frame slots", jet2gxm::MemoryKind::UncachedMain,
                                        jet2gxm::MemoryAccess::Read, slot_block_bytes, i.slot_block, error) ||
        !i.texture_arena.init(error) || !i.geometry_arena.init(error) || !i.target_arena.init(error)) {
        log("gxm: " + error);
        return false;
    }
    // Where each pool's first block is, in the boot log.
    for (const jet2gxm::ArenaSpec& spec :
         {jet2gxm::texture_arena_spec(), jet2gxm::geometry_arena_spec(), jet2gxm::target_arena_spec()})
        log(jet2gxm::budget_line({spec.name, spec.primary_kind, spec.primary_bytes, ""}));
    i.slots = std::make_unique<jet2gxm::FrameSlots>(i.slot_block.base, i.options.slot_bytes);
    i.progress = std::make_unique<GpuProgress>(*i.gpu_wake);
    i.recorder = std::make_unique<Recorder>(*i.ring, *i.slots, i.staging, *i.progress);
    if (!make_stand_in_textures()) return false;  // recorded now, played once the render thread starts

    const RenderThreadSetup setup{*i.ring,  *i.progress, i.staging, i.worker, i.bank,
                                  i.platform->memory(), width, height, i.comparing ? &i.reference_bank : nullptr,
                                  i.lookups.get()};
    if (!i.platform->start(setup)) return false;
    i.started = true;
    start_scans();   // after the stand-in textures, which are scanned at once
    for (jet2gxm::GpuArena* arena : {&i.texture_arena, &i.geometry_arena, &i.target_arena})
        arena->set_before_growth([this, arena, ring = i.ring.get()] {
            log(std::string("gxm: a graphics memory block is added to ") + arena->name() +
                "; the render thread is drained first");
            ring->drain();
        });
    i.logged_at_ns = now_ns();
    g_live_device = this;
    return true;
}

std::unique_ptr<GxmDevice> make_gxm_device(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options,
                                           uint32_t width, uint32_t height) {
    std::unique_ptr<GxmDevice> device(new GxmDevice(std::move(platform), options));
    if (!device->init(width, height)) return nullptr;
    return device;
}

// ---- memory and lifetimes ----------------------------------------------------------------------------------------

bool GxmDevice::allocate_storage(gpu::Texture& texture, std::string& error) {
    Impl& i = *impl_;
    if (texture.desc.target) texture.target = i.targets.create(texture.desc, error);
    else texture.stored = i.textures.create(texture.desc, error);
    return texture.target || texture.stored;
}

// For storage that no record names: freed at once.
void GxmDevice::release_storage(gpu::Texture& texture) {
    Impl& i = *impl_;
    if (texture.stored) {
        i.textures.mark_converted(texture.stored);
        i.textures.release(texture.stored);
        i.textures.retire(i.progress->completed());
    }
    if (texture.target) {
        i.targets.release(texture.target);
        i.targets.retire(i.progress->completed());
    }
}

void GxmDevice::retire() {
    Impl& i = *impl_;
    const uint32_t done = i.progress->completed();
    i.textures.retire(done);
    i.targets.retire(done);
    i.geometry.retire(done);
    const auto finished = [done](const auto& dead) { return frame_done(done, dead.first); };
    auto& textures = i.dead_textures;
    textures.erase(std::remove_if(textures.begin(), textures.end(), finished), textures.end());
    auto& geometry = i.dead_geometry;
    geometry.erase(std::remove_if(geometry.begin(), geometry.end(), finished), geometry.end());
}

bool GxmDevice::reclaim() {
    Impl& i = *impl_;
    if ((i.dead_textures.empty() && i.dead_geometry.empty()) || i.recorder->frame() == 0) return false;
    i.ring->wake();
    i.progress->wait_until(i.recorder->frame() - 1);
    retire();
    return true;
}

void GxmDevice::note_use(gpu::Texture* texture) {
    if (!texture) return;
    Impl& i = *impl_;
    const uint32_t frame = i.recorder->release_frame();
    if (texture->stored) i.textures.note_use(*texture->stored, frame);
    else if (texture->target) i.targets.note_use(*texture->target, frame);
}

void GxmDevice::note_use(gpu::Geometry* geometry) {
    if (geometry) impl_->geometry.note_use(*geometry->kept, impl_->recorder->release_frame());
}

// ---- the alpha test (alpha.h) -------------------------------------------------------------------------------------

namespace {

// The float at `offset` bytes of the constants; -1 when they end before it.
float float_constant(const void* constants, uint32_t bytes, uint32_t offset) {
    float value = -1;
    if (constants != nullptr && offset + sizeof value <= bytes)
        std::memcpy(&value, static_cast<const uint8_t*>(constants) + offset, sizeof value);
    return value;
}

float constant_alpha(const void* constants, uint32_t bytes, uint32_t offset) {
    const float value = float_constant(constants, bytes, offset);
    return value > 1 ? 1 : value;
}

// PixelConstants (Jet2 shaders.cpp): textureFactor.a and alphaReference.x
constexpr uint32_t kTextureFactorAlpha = 316, kAlphaReference = 320, kTextureScale = 336;

// The smallest alpha of the inputs `formula` multiplies, for this draw. `unkept`: the vertex colour is in vertices of
// the draw's own, which are not examined.
AlphaBounds alpha_bounds(const gpu::Draw& draw, const DrawInfo& info, const AlphaFormula& formula, bool& unkept) {
    AlphaBounds bounds;
    unkept = false;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = info.textures[unit];
        if (formula.texture[unit] == 0 || texture == nullptr || texture->desc.target) continue;
        float smallest = texture->min_alpha / 255.0f;
        const gpu::Sampler* sampler = info.samplers[unit];
        if (sampler != nullptr && (sampler->address[0] == gpu::ADDRESS_BORDER ||
                                   sampler->address[1] == gpu::ADDRESS_BORDER ||
                                   sampler->address[2] == gpu::ADDRESS_BORDER))
            smallest = std::min(smallest, sampler->border[3]);
        bounds.texture[unit] = smallest;
    }
    if (formula.factor != 0)
        bounds.factor = constant_alpha(draw.pixelConstants, draw.pixelConstantBytes, kTextureFactorAlpha);
    if (formula.vertex == 0) return bounds;
    const VertexAlpha& from = draw.vertexShader->vertex_alpha;
    if (from.kind == VertexAlpha::kAttribute) {
        unkept = draw.geometry == nullptr;
        const uint16_t mask = draw.vertexShader->ref.mask;
        if (!unkept && (mask >> from.attribute & 1))
            bounds.vertex = draw.geometry->min_w[attribute_offset(mask, from.attribute) / kVertexVectorBytes];
    } else {
        bounds.vertex = constant_vertex_alpha(from, draw.vertexConstants, draw.vertexConstantBytes);
    }
    return bounds;
}

// The draw's inputs as the proof that every fragment fails the test sees them (alpha.h). A game texture's texels are of
// 8 bits, so finite, as is its border colour, a D3DCOLOR; a target's content is not known. The vertices of the draw's own
// are not examined.
AlphaInputs alpha_inputs(const gpu::Draw& draw, const DrawInfo& info) {
    AlphaInputs inputs;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = info.textures[unit];
        if (texture != nullptr && !texture->desc.target) inputs.texture[unit] = AlphaInput::kFinite;
    }
    inputs.factor = alpha_input(float_constant(draw.pixelConstants, draw.pixelConstantBytes, kTextureFactorAlpha));
    const VertexAlpha& from = draw.vertexShader->vertex_alpha;
    const uint16_t mask = draw.vertexShader->ref.mask;
    if (from.kind != VertexAlpha::kAttribute) {
        inputs.vertex = constant_vertex_input(from, draw.vertexConstants, draw.vertexConstantBytes);
    } else if (draw.geometry != nullptr && (mask >> from.attribute & 1)) {
        const uint32_t slot = attribute_offset(mask, from.attribute) / kVertexVectorBytes;
        inputs.vertex = vertex_input(draw.geometry->min_w[slot], draw.geometry->max_w[slot]);
    }
    return inputs;
}

// Whether an input that the formula multiplies may be exactly 0 everywhere. Without one no draw can be proven to draw
// nothing, and nearly every draw is without one: this is all that they pay for the proof.
inline bool may_have_zero_input(const gpu::Draw& draw, const AlphaFormula& formula) {
    if (formula.factor != 0 && float_constant(draw.pixelConstants, draw.pixelConstantBytes, kTextureFactorAlpha) == 0)
        return true;
    if (formula.vertex == 0) return false;
    const VertexAlpha& from = draw.vertexShader->vertex_alpha;
    if (from.kind == VertexAlpha::kAttribute) return draw.geometry != nullptr && draw.geometry->zero_w != 0;
    return constant_vertex_input(from, draw.vertexConstants, draw.vertexConstantBytes) == AlphaInput::kZero;
}

// Out of line: it runs for a few draws a frame, and the code of the others' path stays short for the instruction cache.
[[gnu::noinline]] bool draws_nothing(const gpu::Draw& draw, const DrawInfo& info, const AlphaFormula& formula,
                                     float reference) {
    return every_fragment_fails(formula, alpha_inputs(draw, info), reference);
}

// The triangles a draw makes of its kept geometry's indices (region.h): the sink draws them all, in this topology.
CellOrder cell_order(const gpu::State& state) {
    if (state.wireframe) return CellOrder::kNone;   // the edges of a triangle of no area are drawn too
    if (state.topology == gpu::TOPOLOGY_TRIANGLES) return CellOrder::kList;
    return state.topology == gpu::TOPOLOGY_TRIANGLE_STRIP ? CellOrder::kStrip : CellOrder::kNone;
}

// Replaces the smallest alpha of each texture whose grid and coordinate box are both known by that of the texels the draw
// can read (region.h): in `by_box` as the box of its coordinates bounds them, in `by_triangles` as its triangles do too,
// which is never less. False when there was no such texture.
bool bound_by_region(const gpu::Draw& draw, const DrawInfo& info, const AlphaFormula& formula, AlphaBounds& by_box,
                     AlphaBounds& by_triangles) {
    if (draw.geometry == nullptr) return false;
    bool bounded = false;
    const uint16_t mask = draw.vertexShader->ref.mask;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = info.textures[unit];
        const gpu::Sampler* sampler = info.samplers[unit];
        const int attribute = draw.vertexShader->coordinates[unit];
        if (formula.texture[unit] == 0 || (formula.plain >> unit & 1) == 0 || texture == nullptr ||
            !texture->alpha_grid || sampler == nullptr || attribute < 0 || (mask >> attribute & 1) == 0 ||
            draw.pixelConstants == nullptr || draw.pixelConstantBytes < kTextureScale + 16u * (unit + 1))
            continue;
        // the blur's taps reach past the box, unless the program drawn has none. An anisotropic sampler needs no rule of
        // its own: the sink draws it as bilinear (state.cpp sampler_words, "anisotropic filtering is linear
        // filtering"), so a sample reads the two texels a side around its coordinate, at whichever level; the grid
        // holds every level's texels with a texel of that level as the margin (region.h fold_alpha_level).
        const float* scale = reinterpret_cast<const float*>(static_cast<const uint8_t*>(draw.pixelConstants) +
                                                            kTextureScale + 16 * unit);
        if (!info.without_blur && scale[2] != 0) continue;
        const auto repeats = [](uint8_t mode) { return mode == gpu::ADDRESS_WRAP; };
        const auto clamps = [](uint8_t mode) { return mode == gpu::ADDRESS_CLAMP; };
        const uint8_t u = sampler->address[0], v = sampler->address[1];
        if ((!repeats(u) && !clamps(u)) || (!repeats(v) && !clamps(v))) continue;
        const uint32_t slot = attribute_offset(mask, static_cast<uint8_t>(attribute)) / kVertexVectorBytes;
        const CoordinateBox& box = draw.geometry->boxes[slot];
        if (!box.known || !(scale[0] >= 0) || !(scale[1] >= 0)) continue;
        const RegionBounds smallest = remembered_min_alpha(
            draw.geometry->region_memo[unit], *texture->alpha_grid, texture->desc.width, texture->desc.height, box, slot,
            scale[0], scale[1], repeats(u), repeats(v), draw.geometry->triangle_cells, cell_order(draw.state));
        by_box.texture[unit] = smallest.box / 255.0f;
        by_triangles.texture[unit] = smallest.triangles / 255.0f;
        bounded = true;
    }
    return bounded;
}

AlphaDecision decide_alpha(const gpu::Draw& draw, const DrawInfo& info, bool keep, BlendedTest blended_test) {
    const gpu::Shader& pixel = *draw.pixelShader;
    if (pixel.discard.bits == 0) return AlphaDecision::kNoTest;
    if (keep) return AlphaDecision::kKeptSwitch;
    if (draw.state.blendEnable && blended_test == BlendedTest::kKeep) return AlphaDecision::kKeptSwitch;
    if (pixel.discard.bits != kAlphaTest) return AlphaDecision::kKeptOtherDiscard;
    const AlphaFormula& formula = pixel.formula;
    const bool has_reference = draw.pixelConstants != nullptr && draw.pixelConstantBytes >= kAlphaReference + 4;
    const float reference = has_reference ? float_constant(draw.pixelConstants, draw.pixelConstantBytes, kAlphaReference)
                                          : 255.0f;
    // First: a draw that draws nothing needs no program without the test. Not with a fallback of the bank's, which is
    // not the game's program, nor where the reference is past the game's constants (the program reads 0 there, which
    // keeps an alpha of 0 with a >= r).
    if (has_reference && !pixel.ref.fallback && !draw.vertexShader->ref.fallback &&
        may_have_zero_input(draw, formula) && draws_nothing(draw, info, formula, reference))
        return AlphaDecision::kDrawsNothing;
    if (pixel.ref.notest < 0) return AlphaDecision::kKeptNoVariant;
    // the measurement that is not the game's picture (alpha.h): the test goes even where it decides a depth write
    if (draw.state.blendEnable && blended_test == BlendedTest::kDrop && pixel.discard.greater && reference == 0)
        return AlphaDecision::kRemovedBlend;
    // a blended draw of a > 0 that writes no depth: what the test drops would have changed nothing
    if (pixel.discard.greater && reference == 0 &&
        zero_alpha(draw.state, draw.depth != nullptr) == ZeroAlpha::kChangesNothing)
        return AlphaDecision::kRemovedBlend;
    if (!formula.known) return AlphaDecision::kKeptFormula;
    bool unkept = false;
    AlphaBounds bounds = alpha_bounds(draw, info, formula, unkept);
    AlphaDecision decision = prove_alpha_test(formula, bounds, static_cast<uint32_t>(reference));
    AlphaBounds by_triangles = bounds;
    if (decision == AlphaDecision::kKeptTexture && bound_by_region(draw, info, formula, bounds, by_triangles)) {
        decision = prove_alpha_test(formula, bounds, static_cast<uint32_t>(reference));
        if (decision == AlphaDecision::kRemovedOpaque) return AlphaDecision::kRemovedRegion;
        if (decision == AlphaDecision::kKeptTexture) {
            decision = prove_alpha_test(formula, by_triangles, static_cast<uint32_t>(reference));
            if (decision == AlphaDecision::kRemovedOpaque) return AlphaDecision::kRemovedTriangles;
            if (decision == AlphaDecision::kKeptTexture) return AlphaDecision::kKeptRegion;
        }
    }
    return decision == AlphaDecision::kKeptVertex && unkept ? AlphaDecision::kKeptUnkept : decision;
}

// Whether a blended draw can be drawn without blending: its blend copies the source at alpha 1, every fragment's alpha
// is 1, and no discard is left to make it punch-through anyway. `by_region`: the whole textures do not show the alpha to
// be 1, the region the draw can read does (region.h).
bool blend_is_off(const gpu::Draw& draw, const DrawInfo& info, AlphaDecision decision, bool keep, bool& by_region) {
    by_region = false;
    if (keep || !blend_copies_at_alpha_one(draw.state)) return false;
    if (decision != AlphaDecision::kNoTest && !removes_test(decision)) return false;
    const AlphaFormula& formula = draw.pixelShader->formula;
    if (!formula.known) return false;
    bool unkept = false;
    AlphaBounds bounds = alpha_bounds(draw, info, formula, unkept);
    if (alpha_is_one(formula, bounds)) return true;
    // The grid holds the smallest alpha of each cell over every level, with the levels' margins. So where the cells that
    // the draw's coordinates can read are all 255, every texel that any sample of the draw can touch is 255, and a
    // filtered sample of such texels is 1: what the whole-texture rule assumes too. The triangles' bound is never below
    // the box's, so it alone decides.
    AlphaBounds by_box = bounds;
    by_region = bound_by_region(draw, info, formula, by_box, bounds) && alpha_is_one(formula, bounds);
    return by_region;
}

}  // namespace

// ---- publication (scans.h, scan_queue.h) --------------------------------------------------------------------------

std::unique_ptr<ScanJob> GxmDevice::scan_job(void* block, uint32_t bytes) const {
    auto job = std::make_unique<ScanJob>();
    job->block = block;
    job->bytes = bytes;
    job->float_control = float_control();
    job->created_frame = static_cast<uint32_t>(impl_->frames);
    return job;
}

void GxmDevice::publish_scans() {
    Impl& i = *impl_;
    if (!i.scans) return;
    while (const std::unique_ptr<ScanJob> job = i.scans->take_done()) {
        ScanTimes& times = i.scan_times;
        times.jobs++;
        times.bytes += job->bytes;
        times.us += job->us;
        times.most_frames = std::max(times.most_frames, static_cast<uint32_t>(i.frames) - job->created_frame);
        // neither: released, or written over, since (cancel_scan)
        if (job->texture) {
            job->texture->scan = nullptr;
            publish(*job->texture, std::move(job->texture_scan));
        } else if (job->geometry) {
            job->geometry->scan = nullptr;
            publish(*job->geometry, std::move(job->geometry_scan));
        }
    }
}

namespace {

uint32_t cells_bytes_of(const gpu::Geometry& geometry) {
    return static_cast<uint32_t>(geometry.triangle_cells.size() * sizeof(TriangleCells));
}

// The object is released or written over: what its scan finds is for nothing now.
void cancel_scan(gpu::Texture& texture) {
    if (!texture.scan) return;
    texture.scan->texture = nullptr;
    texture.scan = nullptr;
}
void cancel_scan(gpu::Geometry& geometry) {
    if (!geometry.scan) return;
    geometry.scan->geometry = nullptr;
    geometry.scan = nullptr;
}

}  // namespace

// What a scan found, into the object. What was remembered of its "not known" is forgotten (here alone: an object is
// published once).
void GxmDevice::publish(gpu::Texture& texture, TextureScan&& scan) {
    Impl& i = *impl_;
    texture.min_alpha = scan.min_alpha;
    if (scan.grid) scan.grid->serial = ++i.grid_serials;
    texture.alpha_grid = std::move(scan.grid);
    if (i.census) {
        TextureFacts facts{scan.min_alpha,   0, scan.zero_first, scan.texels_first,
                           scan.zero_rest, scan.texels_rest};
        if (texture.alpha_grid) {
            facts.has_grid = 1;
            facts.grid = *texture.alpha_grid;
        }
        i.recorder->texture_scanned(&texture, facts);
    }
}

void GxmDevice::publish(gpu::Geometry& geometry, GeometryScan&& scan) {
    std::memcpy(geometry.min_w, scan.min_w, sizeof geometry.min_w);
    std::memcpy(geometry.max_w, scan.max_w, sizeof geometry.max_w);
    geometry.zero_w = scan.zero_w;
    std::copy(std::begin(scan.boxes), std::end(scan.boxes), geometry.boxes);
    geometry.triangle_cells = std::move(scan.triangle_cells);
    if (!geometry.triangle_cells.empty()) {
        impl_->cells_meshes++;
        impl_->cells_bytes += cells_bytes_of(geometry);
    }
    geometry.address_values = std::move(scan.address_values);
    geometry.runs = std::move(scan.runs);
    if (geometry.runs) impl_->runs.held(*geometry.runs, true);
    geometry.row_memo = RowMemo();   // made without the addresses: all of c[]
    for (RegionMemo& memo : geometry.region_memo) memo = RegionMemo();
}

// ---- textures, shaders, geometry ----------------------------------------------------------------------------------

gpu::Texture* GxmDevice::CreateTexture(const gpu::TextureDesc& desc, const gpu::SubData* initial) {
    Impl& i = *impl_;
    auto texture = std::make_unique<gpu::Texture>();
    texture->desc = desc;
    const uint64_t began = create_clock_us();   // the parts of a creation from data, for the log (create_times.h)
    const bool from_data = !desc.target && initial;
    // The scan thread scans the staging block while there is room in its queue; else it is scanned here and now.
    const uint32_t bytes = from_data && i.scans ? texture_data_bytes(desc) : 0;
    const bool deferred = from_data && i.scans && i.scans->has_room(bytes);
    TextureScan scan;
    if (from_data && !deferred) scan = scan_texture(desc, initial, i.census);
    void* block = nullptr;   // the staging block, if the scan thread shares it
    const uint64_t scanned = create_clock_us();
    uint64_t staging_began = scanned, staged = scanned;
    std::string error;
    bool allocated = allocate_storage(*texture, error);
    if (!allocated && reclaim()) allocated = allocate_storage(*texture, error);
    if (allocated) {
        staging_began = create_clock_us();
        const bool recorded = i.recorder->create_texture(texture.get(), desc, initial, deferred ? &block : nullptr);
        staged = create_clock_us();
        if (!recorded) {
            release_storage(*texture);
            allocated = false;
            error = "no staging memory";
        }
    }
    if (!allocated) {
        i.failed_creations++;
        log("gxm: texture refused: " + error);
        return nullptr;
    }
    gpu::Texture* const handle = texture.get();
    i.live_textures.emplace(handle, std::move(texture));
    if (block) {
        std::unique_ptr<ScanJob> job = scan_job(block, bytes);
        job->texture = handle;
        job->is_texture = true;
        job->desc = desc;
        job->census = i.census;
        handle->scan = job.get();
        i.scans->push(std::move(job));
    } else if (from_data) {
        if (deferred) scan = scan_texture(desc, initial, i.census);   // the staging cannot share its blocks
        publish(*handle, std::move(scan));
        if (i.scans) i.scan_times.at_once++;
    }
    if (from_data) {
        CreateTimes& times = create_times();
        times.textures++;
        times.alpha_us += scanned - began;
        times.staging_us += staged - staging_began;
        times.rest_us += create_clock_us() - began - (scanned - began) - (staged - staging_began);
    }
    return handle;
}

void GxmDevice::Release(gpu::Texture* texture) {
    if (!texture) return;
    Impl& i = *impl_;
    i.recorder->release_texture(texture);
    cancel_scan(*texture);
    note_use(texture);  // the render thread reads the object until it has played the release
    if (texture->stored) i.textures.release(texture->stored);
    if (texture->target) i.targets.release(texture->target);
    const auto found = i.live_textures.find(texture);
    i.dead_textures.emplace_back(i.recorder->release_frame(), std::move(found->second));
    i.live_textures.erase(found);
}

gpu::Shader* GxmDevice::CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) {
    Impl& i = *impl_;
    auto shader = std::make_unique<gpu::Shader>();
    shader->ref = resolve_shader(i.bank, *i.lookups, stage, source, attributes);
    shader->reference = shader->ref;
    if (i.comparing) {
        bool covered;
        shader->reference = resolve_reference(i.bank, i.reference_bank, shader->ref, &covered);
        if (!covered) {
            char line[96];
            std::snprintf(line, sizeof line, "gxm: frame compare: the reference bank lacks shader %016llx",
                          static_cast<unsigned long long>(shader->ref.hash));
            log(line);
        }
    }
    if (stage == gpu::STAGE_PIXEL) {
        shader->discard = discard_facts(source);
        shader->formula = alpha_formula(source);
    } else {
        shader->vertex_alpha = vertex_alpha(source);
        // the claim is read off the source: it holds for the programs compiled from it, not for a fallback
        if (i.runs.mode() != RunsMode::kOff && !shader->ref.fallback && !shader->reference.fallback)
            shader->position = position_form(source);
        for (int set = 0; set < 4; ++set)
            shader->coordinates[set] = static_cast<int8_t>(coordinate_attribute(source, set));
    }
    // Every program a draw with this shader may take, the frame compare's included, draws with what the device sets up
    // for any of them.
    for (const ShaderRef* ref : {&shader->ref, &shader->reference}) {
        for (const int32_t entry : {ref->full, ref->noblur, ref->notest, ref->noblur_notest, ref->noblur_noscale,
                                    ref->noblur_notest_noscale}) {
            if (entry < 0) continue;
            const uint32_t number = static_cast<uint32_t>(entry);
            const BankProgram program =
                number < i.bank.size() ? i.bank.at(number) : i.reference_bank.at(number - i.bank.size());
            shader->buffer_bytes = std::max(shader->buffer_bytes, program.buffer_bytes);
            shader->samplers |= program.samplers;
            shader->cubes |= program.cubes;
        }
    }
    if (stage == gpu::STAGE_VERTEX && i.rows_mode != RowsMode::kAll) plan_constants(*shader, source, attributes);
    i.recorder->create_shader(shader.get(), stage, attributes);
    i.shaders.push_back(std::move(shader));
    return i.shaders.back().get();
}

// Which rows of its constants a vertex shader's draws read. The claim is read off the source, so it holds for the
// programs compiled from it, not for a fallback, and no row of it may lie past the block the programs are given.
void GxmDevice::plan_constants(gpu::Shader& shader, const std::string& source, uint16_t attributes) {
    Impl& i = *impl_;
    ConstantPlan plan = constant_plan(source, attributes);
    if (shader.ref.fallback || shader.reference.fallback || plan.rows * kRowBytes > shader.buffer_bytes) return;
    if (plan.narrow) i.address_wanted |= plan.columns;
    else if (plan.relative) {
        char line[112];
        std::snprintf(line, sizeof line, "gxm: shader %016llx reads all of c[]: its a0 is not plainly a vertex input",
                      static_cast<unsigned long long>(shader.ref.hash));
        log(line);
    }
    shader.constants = std::move(plan);
}

gpu::Geometry* GxmDevice::CreateGeometry(const float* vertices, UINT stride, UINT vertex_count, const uint32_t* indices,
                                         UINT index_count) {
    Impl& i = *impl_;
    std::string error;
    const uint64_t began = create_clock_us();
    auto geometry = std::make_unique<gpu::Geometry>();
    // the types handed over for these vertices; they are one mesh's
    const jet2gxm::VertexLayout* layout = nullptr;
    if (i.pack && g_handed.attributes != 0 &&
        stride == vertex_stride(static_cast<uint16_t>(g_handed.attributes)))
        layout = i.layouts.intern(static_cast<uint16_t>(g_handed.attributes), g_handed.types);
    g_handed.attributes = 0;
    g_made_bytes = 0;
    const RunSettings runs = i.runs.settings(g_handed_topology.topology, g_handed_topology.attributes);
    g_handed_topology = HandedTopology();
    geometry->kept = i.geometry.reserve(stride, vertex_count, index_count, error, layout);
    // as a texture: by the scan thread from the staging block (vertices, then indices) while there is room
    const uint32_t bytes = stride * vertex_count + index_count * 4;
    const bool deferred = geometry->kept && i.scans && i.scans->has_room(bytes);
    GeometryScan scan;
    if (geometry->kept && !deferred)
        scan = scan_geometry(vertices, stride, vertex_count, indices, index_count, i.address_wanted, runs);
    void* block = nullptr;
    const uint64_t scanned = create_clock_us();
    if (geometry->kept && !i.recorder->create_geometry(geometry.get(), vertices, stride, vertex_count, indices,
                                                       index_count, deferred ? &block : nullptr)) {
        i.geometry.release(geometry->kept);  // never drawn: freed by the next retire
        geometry->kept = nullptr;
        error = "no staging memory";
    }
    const uint64_t staged = create_clock_us();
    if (!geometry->kept) {
        i.failed_creations++;
        log("gxm: geometry not kept: " + error);
        return nullptr;  // device.cpp draws without it
    }
    gpu::Geometry* const handle = geometry.get();
    g_made_bytes = handle->kept->memory.bytes;
    i.kept_meshes.add(*handle->kept, true);
    i.live_geometry.emplace(handle, std::move(geometry));
    if (block) {
        std::unique_ptr<ScanJob> job = scan_job(block, bytes);
        job->geometry = handle;
        job->stride = stride;
        job->vertex_count = vertex_count;
        job->index_count = index_count;
        job->address_wanted = i.address_wanted;
        job->runs = runs;
        handle->scan = job.get();
        i.scans->push(std::move(job));
    } else {
        if (deferred)
            scan = scan_geometry(vertices, stride, vertex_count, indices, index_count, i.address_wanted, runs);
        publish(*handle, std::move(scan));
        if (i.scans) i.scan_times.at_once++;
    }
    GeometryTimes& times = i.geometry_times;
    times.meshes++;
    times.scan_us += scanned - began;
    times.staging_us += staged - scanned;
    times.rest_us += create_clock_us() - staged;
    return handle;
}

void GxmDevice::Release(gpu::Geometry* geometry) {
    if (!geometry) return;
    Impl& i = *impl_;
    i.recorder->release_geometry(geometry);
    cancel_scan(*geometry);
    if (!geometry->triangle_cells.empty()) {
        i.cells_meshes--;
        i.cells_bytes -= cells_bytes_of(*geometry);
    }
    if (geometry->runs) i.runs.held(*geometry->runs, false);
    note_use(geometry);
    i.kept_meshes.add(*geometry->kept, false);
    i.geometry.release(geometry->kept);
    const auto found = i.live_geometry.find(geometry);
    i.dead_geometry.emplace_back(i.recorder->release_frame(), std::move(found->second));
    i.live_geometry.erase(found);
}

// ---- drawing ------------------------------------------------------------------------------------------------------

void GxmDevice::fill_sampled_units(const gpu::Shader& pixel, DrawInfo& info) const {
    const Impl& i = *impl_;
    for (uint32_t unit = 0; unit < 4; unit++) {
        if (!(pixel.samplers >> unit & 1)) continue;
        const bool cube = pixel.cubes >> unit & 1;
        const gpu::Texture* bound = info.textures[unit];
        if (bound && (bound->desc.kind == gpu::KIND_CUBE) == cube) continue;
        info.textures[unit] = cube ? i.white_cube : i.white_2d;
        info.samplers[unit] = &i.stand_in_sampler;
    }
}

namespace {

// The rows of a geometry drawn by a program with a scale it was not last drawn with. Out of line: once a geometry,
// program and scale.
[[gnu::noinline]] void fill_row_memo(const gpu::Shader& vertex, gpu::Geometry& geometry, uint32_t scale_bits) {
    float scale;
    std::memcpy(&scale, &scale_bits, sizeof scale);
    RowMemo& memo = geometry.row_memo;
    memo.program = &vertex;
    memo.scale = scale_bits;
    memo.whole = !address_rows(vertex.constants, geometry.address_values, scale, memo.rows);
}

// Whether JET2_GXM_ROWS=check compares the draws of this frame. Out of line: the check's alone.
[[gnu::noinline]] bool frame_checked(const std::vector<uint32_t>& checked, uint32_t frame) {
    return std::find(checked.begin(), checked.end(), frame) != checked.end();
}

// The rows a draw with a program that reads through a0 reads: those its kept geometry's addresses reach, else all of
// c[] (the claim already in info).
void narrow_rows(const gpu::Shader& vertex, const gpu::Draw& draw, DrawInfo& info) {
    const ConstantPlan& plan = vertex.constants;
    gpu::Geometry* const geometry = draw.geometry;
    if (plan.narrow && geometry != nullptr) {
        uint32_t scale = 0;   // past the game's constants the block is zero
        if (draw.vertexConstants != nullptr && draw.vertexConstantBytes >= 4 &&
            plan.scale_at <= draw.vertexConstantBytes - 4)
            std::memcpy(&scale, static_cast<const uint8_t*>(draw.vertexConstants) + plan.scale_at, 4);
        const RowMemo& memo = geometry->row_memo;
        if (memo.program != &vertex || memo.scale != scale) fill_row_memo(vertex, *geometry, scale);
        if (!memo.whole) {
            info.vertex_rows = &memo.rows;
            return;
        }
    }
    info.whole_palette = true;
}

}  // namespace

// The path every draw takes: no allocation, no hashing, and the constants are copied only when their generation says
// they are new (encode.h).
void GxmDevice::Submit(const gpu::Draw& draw) {
    if (!draw.vertexShader || !draw.pixelShader) return;  // device.cpp sends no such draw
    Impl& i = *impl_;
    DrawInfo info(draw);
#ifdef JET2_GPU_CONSTANT_GENERATIONS
    info.vertex_generation = draw.vertexConstantsGeneration;
    info.pixel_generation = draw.pixelConstantsGeneration;
#endif
    const gpu::Shader& pixel = *draw.pixelShader;
    info.vertex_buffer_bytes = draw.vertexShader->buffer_bytes;
    info.pixel_buffer_bytes = pixel.buffer_bytes;
    // Decided here, from the game's constants in cached memory (programs.h).
    info.without_blur =
        pixel.ref.noblur >= 0 && blur_is_off(i.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
    info.without_scale =
        info.without_blur && scale_is_one(i.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
    if (pixel.samplers) fill_sampled_units(pixel, info);
    const AlphaDecision decision = decide_alpha(draw, info, i.keep_alpha_test, i.blended_test);
    // A draw whose every fragment fails the test changes nothing: it is not submitted, only counted for the census
    // (alpha.h). JET2_GXM_DISCARD=check records it all the same: the sink leaves it out of a shot's first drawing and
    // draws it in the second, with the test, and the comparison shows on the device that no pixel differs.
    if (decision == AlphaDecision::kDrawsNothing && !i.record_left_out) {
        i.recorder->leave_out(draw.indexCount);
        return;
    }
    info.alpha = static_cast<uint8_t>(decision);
    bool by_region = false;
    info.blend_off = blend_is_off(draw, info, decision, i.keep_alpha_test, by_region);
    info.blend_off_by_region = by_region;
    const gpu::Shader& vertex = *draw.vertexShader;
    if (vertex.constants.known) {
        info.vertex_rows = &vertex.constants.claim;
        if (vertex.constants.relative) narrow_rows(vertex, draw, info);
    }
    if (i.rows_mode == RowsMode::kCheck) info.check_rows = frame_checked(i.checked_frames, i.recorder->frame());

    for (const gpu::Texture* texture : info.textures)
        if (texture != nullptr) info.samples_target |= texture->desc.target;
    if (!release_notes_use.on()) {
        note_use(draw.colour);
        note_use(draw.depth);
        for (gpu::Texture* texture : info.textures) note_use(texture);
        note_use(draw.geometry);
    }
    if (i.runs.mode() == RunsMode::kCount) i.runs.count(draw, now_ns);
    i.recorder->submit(draw, info);
}

void GxmDevice::ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) {
    note_use(target);
    impl_->recorder->clear_colour(target, rgba, rects, count);
}

void GxmDevice::ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) {
    note_use(target);
    impl_->recorder->clear_depth(target, depth, stencil, z, s);
}

void GxmDevice::Copy(gpu::Texture* to, gpu::Texture* from) {
    if (to) {
        cancel_scan(*to);   // a scan under way would bring the old texels' answer back
        to->min_alpha = 0;
        to->alpha_grid.reset();
    }
    note_use(to);
    note_use(from);
    impl_->recorder->copy(to, from);
}

bool GxmDevice::Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) {
    if (!texture) return false;
    note_use(texture);
    return impl_->recorder->read(texture, pixels, width, height);
}

void GxmDevice::EndFrame(gpu::Texture* back, UINT width, UINT height) {
    note_use(back);
    impl_->recorder->set_cells_held(impl_->cells_meshes, impl_->cells_bytes);
    impl_->recorder->end_frame(back, width, height);
}

void GxmDevice::Present() {
    impl_->recorder->present();
    impl_->frames++;
    retire();
    publish_scans();
}

void GxmDevice::SetVSync(bool on) { impl_->recorder->set_vsync(on); }

void GxmDevice::drain() { impl_->ring->drain(); }

// ---- counters -----------------------------------------------------------------------------------------------------

Stats GxmDevice::stats() const {
    const Impl& i = *impl_;
    const RecorderStats recorder = i.recorder->stats();
    const RingStats& ring = i.ring->stats();
    Stats stats;
    stats.frames = i.frames;
    stats.draws = recorder.draws;
    stats.dropped_draws = recorder.dropped_draws;
    stats.slot_bytes = recorder.slot_bytes;
    stats.vertex_constant_bytes = recorder.vertex_constant_bytes;
    stats.vertex_constant_blocks = recorder.vertex_constant_blocks;
    stats.pixel_constant_bytes = recorder.pixel_constant_bytes;
    stats.pixel_constant_blocks = recorder.pixel_constant_blocks;
    stats.stream_bytes = recorder.stream_bytes;
    stats.stream_blocks = recorder.stream_blocks;
    stats.whole_palette_draws = recorder.whole_palette_draws;
    stats.slot_overflows = recorder.slot_overflows;
    stats.gpu_waits = recorder.gpu_waits;
    stats.gpu_wait_ns = recorder.gpu_wait_ns;
    stats.render_waits = ring.full_waits + ring.frame_waits + ring.drains;
    stats.render_wait_ns = ring.full_wait_ns + ring.frame_wait_ns + ring.drain_wait_ns;
    stats.failed_creations = i.failed_creations;
    stats.bank_hits = i.lookups->hits();
    stats.bank_misses = i.lookups->misses();
    return stats;
}

void GxmDevice::log_stats() {
    Impl& i = *impl_;
    const uint64_t now = now_ns();
    if (now - i.logged_at_ns < i.options.stats_interval_ns) return;
    char created[256];
    // nothing in a second without creations
    if (create_times().report(created, sizeof created)) log(created);
    if (i.geometry_times.report(created, sizeof created)) log(created);
    if (i.scan_times.report(created, sizeof created)) log(created);
    if (i.kept_meshes.meshes != 0) log(i.kept_meshes.line());
    const Stats current = stats();
    std::string runs;
    if (i.runs.report(current.frames - i.logged.frames, runs)) log(runs);
    log(stats_line(current - i.logged, now - i.logged_at_ns));
    i.logged = current;
    i.logged_at_ns = now;
}

}  // namespace jet2::gxm

extern "C" void jet2_gxm_vertex_types(const unsigned char* types, unsigned attributes) {
    std::memcpy(jet2::gxm::g_handed.types, types, sizeof jet2::gxm::g_handed.types);
    jet2::gxm::g_handed.attributes = attributes & 0xFFFFu;
}

extern "C" void jet2_gxm_geometry_topology(unsigned topology, unsigned attributes) {
    jet2::gxm::g_handed_topology = {topology, attributes & 0xFFFFu};
}

extern "C" unsigned jet2_gxm_geometry_bytes(unsigned float4_bytes) {
    const unsigned made = jet2::gxm::g_made_bytes;
    jet2::gxm::g_made_bytes = 0;
    return made != 0 ? made : float4_bytes;
}

extern "C" void jet2_gxm_log_stats(void) {
    if (jet2::gxm::g_live_device) jet2::gxm::g_live_device->log_stats();
}
