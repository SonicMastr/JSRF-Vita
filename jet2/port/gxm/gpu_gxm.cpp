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

#include "backend.h"
#include "create_times.h"
#include "decider.h"
#include "decode.h"
#include "draw_census.h"
#include "msaa.h"
#include "packets.h"
#include "scans.h"
#include "texture_data.h"

namespace jet2::gxm {

namespace {

// The open bank of the device, for jet2_gxm_vertex_banked (M52). Set once, before the first draw.
const Bank* s_asked_bank;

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

// M33a: where the device's calls are recorded, the draws' decisions with them (backend.h): here, on a thread of their
// own behind a ring of packets (packets.h), or there with every draw also sent whole and compared. Read once at start.
enum class EncodeMode { kInline, kThread, kCheck };
EncodeMode encode_mode() {
    const char* value = std::getenv("JET2_GXM_ENCODE");
    if (value == nullptr) return EncodeMode::kThread;
    if (std::strcmp(value, "inline") == 0) return EncodeMode::kInline;
    return std::strcmp(value, "check") == 0 ? EncodeMode::kCheck : EncodeMode::kThread;
}

// The encode thread's: what it works with, set before it starts.
struct EncodeThread {
    Ring* packets = nullptr;
    PacketPlayer* player = nullptr;
    uint32_t float_control = 0;   // the device thread's (scan_queue.h): the decisions compare floats as it would
    std::atomic<bool> stop{false};
};

void encode_main(void* argument) {
    EncodeThread& thread = *static_cast<EncodeThread*>(argument);
    set_float_control(thread.float_control);
    thread.player->run(*thread.packets, thread.stop);
}

// What a scan of a texture found for the decisions.
struct TextureScanned final : ScanResult {
    gpu::Texture* texture = nullptr;
    uint8_t min_alpha = 0;
    std::unique_ptr<AlphaGrid> grid;
    void apply() override {
        texture->min_alpha = min_alpha;
        texture->alpha_grid = std::move(grid);
        texture->facts_changed();
    }
};

// And of a mesh. What was remembered of its "not known" is forgotten (here alone: an object is published once).
struct GeometryScanned final : ScanResult {
    gpu::Geometry* geometry = nullptr;
    RunPass* run_pass = nullptr;   // holds the runs
    GeometryScan scan;
    void apply() override {
        std::memcpy(geometry->min_w, scan.min_w, sizeof geometry->min_w);
        std::memcpy(geometry->max_w, scan.max_w, sizeof geometry->max_w);
        geometry->zero_w = scan.zero_w;
        std::copy(std::begin(scan.boxes), std::end(scan.boxes), geometry->boxes);
        geometry->triangle_cells = std::move(scan.triangle_cells);
        geometry->runs = std::move(scan.runs);
        geometry->run_box = run_box_of(geometry->runs.get());
        run_pass->keep(*geometry);
        for (RegionMemo& memo : geometry->region_memo) memo = RegionMemo();
        geometry->decision_memo = DecisionMemo();
        geometry->address_values = std::move(scan.address_values);
        geometry->row_memo = RowMemo();   // made without the addresses: all of c[]
    }
};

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
    std::unique_ptr<Decider> decider;   // the draws' decisions (decider.h), on the recording thread
    // What the calls go to (backend.h): the backend, or the packets' writer while the encode thread plays them into it.
    std::unique_ptr<Backend> backend;
    std::unique_ptr<WakeSignal> packet_wake, packet_room_wake;
    std::vector<uint32_t> packet_memory;
    std::unique_ptr<Ring> packets;
    std::unique_ptr<PacketWriter> writer;
    std::unique_ptr<PacketPlayer> player;
    Calls* calls = nullptr;
    EncodeThread encode;
    bool encoding = false;   // the encode thread runs
    bool ended = false;      // end_frame given, present not yet (release_frame)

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
    Decider::Options decisions;   // JET2_GXM_DISCARD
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
    DecisionCounts logged_decisions;   // and the decider's, for JET2_M49_COUNT's line
    RecorderStats logged_rows;   // and the recorder's counts, for JET2_M49_COUNT's line
    bool count_rows = false;     // JET2_M49_COUNT=1
    uint64_t logged_at_ns = 0;
    uint64_t logged_packet_bytes = 0;
    uint32_t grid_serials = 0;   // numbers each texture's alpha grid (region.h RegionMemo)
};

GxmDevice::GxmDevice(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options)
    : impl_(std::make_unique<Impl>(std::move(platform), options)) {}

GxmDevice::~GxmDevice() {
    Impl& i = *impl_;
    if (g_live_device == this) g_live_device = nullptr;
    if (i.started) {
        i.calls->shutdown();  // the sink waits for the GPU: after this nothing reads the memory
        i.platform->join();
    }
    // the encode thread has played every packet
    if (i.encoding) {
        i.encode.stop.store(true, std::memory_order_seq_cst);
        i.packets->wake_consumer();
        i.platform->join_encode_thread();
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
    s_asked_bank = &i.bank;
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
    i.decisions.keep_alpha_test = discard != nullptr && std::strcmp(discard, "keep") == 0;
    i.decisions.record_left_out = discard != nullptr && std::strcmp(discard, "check") == 0;
    i.decisions.blended_test = blended_test_named(discard);
    log(i.decisions.record_left_out ? "gxm: alpha test check: shot frames are drawn twice"
        : i.decisions.keep_alpha_test ? "gxm: alpha test kept in every program (JET2_GXM_DISCARD=keep)"
        : i.decisions.blended_test == BlendedTest::kKeep
            ? "gxm: alpha test kept in every blended draw (JET2_GXM_DISCARD=keep-blended)"
        : i.decisions.blended_test == BlendedTest::kDrop
            ? "gxm: alpha test dropped from every blended draw: NOT the game's picture (JET2_GXM_DISCARD=drop-blended)"
            : "gxm: alpha test removed from draws where it cannot fail");
    return i.white_2d && i.white_cube;
}

void GxmDevice::read_rows_mode() {
    Impl& i = *impl_;
    const char* rows = std::getenv("JET2_GXM_ROWS");
    i.rows_mode = rows_mode_named(rows);
    const char* count = std::getenv("JET2_M49_COUNT");
    i.count_rows = count != nullptr && std::strcmp(count, "1") == 0;
    if (i.rows_mode == RowsMode::kCheck) i.checked_frames = frames_named(std::getenv("JET2_SHOT_FRAMES"));
    log(i.rows_mode == RowsMode::kAll       ? "gxm: every row of a program's constants is written (JET2_GXM_ROWS=all)"
        : i.rows_mode == RowsMode::kCheck && i.checked_frames.empty()
            ? "gxm: constant row check (JET2_GXM_ROWS=check), but no shot frames: nothing is checked"
        : i.rows_mode == RowsMode::kCheck ? "gxm: constant row check: shot frames are drawn twice"
                                          : "gxm: constants: only the rows a draw reads are written");
    const RowCheck copied = check_row_copies();
    log("gxm: row copy check: " + std::to_string(copied.cases) + " cases, " + std::to_string(copied.failures) +
        " failures" + (copied.failures != 0 ? "; the rows are walked for this run" : ""));
}

// JET2_GXM_ENCODE: where the calls are recorded from here on (backend.h).
void GxmDevice::start_recording() {
    Impl& i = *impl_;
    const char* check = std::getenv("JET2_GXM_DECIDER");
    i.decisions.check = check != nullptr && std::strcmp(check, "check") == 0;
    i.decisions.count = i.count_rows;
    if (i.decisions.check) log("gxm: decider check: every draw is decided both ways (JET2_GXM_DECIDER=check)");
    i.decider = std::make_unique<Decider>(i.decisions);
    i.recorder->use_decider(*i.decider);
    const EncodeMode mode = encode_mode();
    if (mode != EncodeMode::kInline) {
        i.packet_wake = i.platform->make_wake_signal("jet2 encode");
        i.packet_room_wake = i.platform->make_wake_signal("jet2 encode room");
    }
    if (i.packet_wake && i.packet_room_wake) {
        i.packet_memory.resize(kPacketRingBytes / 4);
        i.packets = std::make_unique<Ring>(i.packet_memory.data(), kPacketRingBytes, *i.packet_wake,
                                           *i.packet_room_wake);
        i.writer = std::make_unique<PacketWriter>(*i.packets, i.staging, mode == EncodeMode::kCheck);
        i.player = std::make_unique<PacketPlayer>(*i.backend, i.staging, i.options.log);
        i.encode.packets = i.packets.get();
        i.encode.player = i.player.get();
        i.encode.float_control = float_control();
        i.encoding = i.platform->start_encode_thread(&encode_main, &i.encode);
        if (i.encoding) i.calls = i.writer.get();
    }
    log(i.encoding && mode == EncodeMode::kCheck
            ? "gxm: draws are recorded on the encode thread, each compared (JET2_GXM_ENCODE=check)"
        : i.encoding ? "gxm: draws are recorded on the encode thread (JET2_GXM_ENCODE=thread)"
        : mode == EncodeMode::kInline ? "gxm: draws are recorded as they come (JET2_GXM_ENCODE=inline)"
                                      : "gxm: no encode thread: draws are recorded as they come");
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
    if (jet2gxm::msaa_possible()) i.targets.allow_multisampled_depth();   // before any depth buffer is made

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
    i.backend = std::make_unique<Backend>(BackendSetup{*i.recorder, i.white_2d, i.white_cube,
                                                       &i.stand_in_sampler, i.rows_mode, i.checked_frames,
                                                       i.runs});
    i.calls = i.backend.get();
    if (!make_stand_in_textures()) return false;  // recorded now, played once the render thread starts
    start_recording();

    const RenderThreadSetup setup{*i.ring,  *i.progress, i.staging, i.worker, i.bank,
                                  i.platform->memory(), width, height, i.comparing ? &i.reference_bank : nullptr,
                                  i.lookups.get(), i.runs.vertex_job_us()};
    if (!i.platform->start(setup)) return false;
    i.started = true;
    start_scans();   // after the stand-in textures, which are scanned at once
    for (jet2gxm::GpuArena* arena : {&i.texture_arena, &i.geometry_arena, &i.target_arena})
        arena->set_before_growth([this, arena] {
            log(std::string("gxm: a graphics memory block is added to ") + arena->name() +
                "; the render thread is drained first");
            drain();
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
    if ((i.dead_textures.empty() && i.dead_geometry.empty()) || i.frames == 0) return false;
    i.calls->flush();
    i.calls->settle();   // then this thread alone waits for the GPU (gpu_progress.h)
    i.progress->wait_until(static_cast<uint32_t>(i.frames) - 1);
    retire();
    return true;
}

uint32_t GxmDevice::release_frame() const {
    return static_cast<uint32_t>(impl_->frames) + (impl_->ended ? 1u : 0u);
}

void GxmDevice::note_use(gpu::Texture* texture) {
    if (!texture) return;
    Impl& i = *impl_;
    const uint32_t frame = release_frame();
    if (texture->stored) i.textures.note_use(*texture->stored, frame);
    else if (texture->target) i.targets.note_use(*texture->target, frame);
}

void GxmDevice::note_use(gpu::Geometry* geometry) {
    if (geometry) impl_->geometry.note_use(*geometry->kept, release_frame());
}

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
        // neither: released, or written over, since (cancel_scan). Earlier draws read the object as it was: the
        // decisions take the result at its place among the records.
        if (job->texture) {
            job->texture->scan = nullptr;
            i.calls->scanned(publish(*job->texture, std::move(job->texture_scan)).release());
        } else if (job->geometry) {
            job->geometry->scan = nullptr;
            i.calls->scanned(publish(*job->geometry, std::move(job->geometry_scan)).release());
        }
    }
}

namespace {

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

// What this thread keeps of a scan goes in here; what the draws read is returned, to be applied in the order of the
// calls (backend.h ScanResult).
std::unique_ptr<ScanResult> GxmDevice::publish(gpu::Texture& texture, TextureScan&& scan) {
    Impl& i = *impl_;
    if (scan.grid) scan.grid->serial = ++i.grid_serials;
    if (i.census) {
        TextureFacts facts{scan.min_alpha,   0, scan.zero_first, scan.texels_first,
                           scan.zero_rest, scan.texels_rest};
        if (scan.grid) {
            facts.has_grid = 1;
            facts.grid = *scan.grid;
        }
        i.calls->texture_scanned(&texture, facts);
    }
    auto result = std::make_unique<TextureScanned>();
    result->texture = &texture;
    result->min_alpha = scan.min_alpha;
    result->grid = std::move(scan.grid);
    return result;
}

std::unique_ptr<ScanResult> GxmDevice::publish(gpu::Geometry& geometry, GeometryScan&& scan) {
    geometry.cells_bytes = static_cast<uint32_t>(scan.triangle_cells.size() * sizeof(TriangleCells));
    if (geometry.cells_bytes != 0) {
        impl_->cells_meshes++;
        impl_->cells_bytes += geometry.cells_bytes;
    }
    auto result = std::make_unique<GeometryScanned>();
    result->geometry = &geometry;
    result->run_pass = &impl_->runs;
    result->scan = std::move(scan);
    return result;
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
        void* data = nullptr;
        if (initial) data = stage_texture(i.staging, desc, initial, deferred ? &block : nullptr);
        const bool recorded = !initial || data;
        if (recorded) i.calls->texture(texture.get(), desc, data);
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
        publish(*handle, std::move(scan))->apply();   // no record names it yet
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
    i.calls->release(texture);
    cancel_scan(*texture);
    note_use(texture);  // the render thread reads the object until it has played the release
    if (texture->stored) i.textures.release(texture->stored);
    if (texture->target) i.targets.release(texture->target);
    const auto found = i.live_textures.find(texture);
    i.dead_textures.emplace_back(release_frame(), std::move(found->second));
    i.live_textures.erase(found);
}

gpu::Shader* GxmDevice::CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) {
    Impl& i = *impl_;
    const uint64_t began = create_clock_us();
    auto shader = std::make_unique<gpu::Shader>();
    shader->ref = resolve_shader(i.bank, *i.lookups, stage, source, attributes);
    const uint64_t found = create_clock_us();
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
        if (shader->ref.full >= 0) {
            const BankProgram full = i.bank.at(static_cast<uint32_t>(shader->ref.full));
            shader->full_samplers = full.samplers;
            shader->full_cubes = full.cubes;
        }
        shader->discard = discard_facts(source);
        shader->formula = alpha_formula(source);
    } else {
        const SourceLines lines(source);
        shader->vertex_alpha = vertex_alpha(lines);
        // the claim is read off the source: it holds for the programs compiled from it, not for a fallback
        if (i.runs.mode() != RunsMode::kOff && !shader->ref.fallback && !shader->reference.fallback)
            shader->position = position_form(lines);
        shader->coordinates = coordinate_attributes(lines);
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
    const uint64_t read = create_clock_us();
    i.calls->shader(shader.get(), stage, attributes);
    i.shaders.push_back(std::move(shader));
    ShaderTimes& times = shader_times();
    ++times.shaders;
    times.find_us += found - began;
    times.facts_us += read - found;
    times.rest_us += create_clock_us() - read;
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
    geometry->keep(i.geometry.reserve(stride, vertex_count, index_count, error, layout));
    // as a texture: by the scan thread from the staging block (vertices, then indices) while there is room
    const uint32_t bytes = stride * vertex_count + index_count * 4;
    const bool deferred = geometry->kept && i.scans && i.scans->has_room(bytes);
    GeometryScan scan;
    if (geometry->kept && !deferred)
        scan = scan_geometry(vertices, stride, vertex_count, indices, index_count, i.address_wanted, runs);
    void* block = nullptr;
    const uint64_t scanned = create_clock_us();
    void* const data = geometry->kept ? stage_geometry(i.staging, vertices, stride, vertex_count, indices,
                                                       index_count, deferred ? &block : nullptr)
                                      : nullptr;
    if (data) {
        i.calls->geometry(geometry.get(), data, stride, vertex_count, index_count);
    } else if (geometry->kept) {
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
        publish(*handle, std::move(scan))->apply();   // no record names it yet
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
    i.calls->release(geometry);
    cancel_scan(*geometry);
    if (geometry->cells_bytes != 0) {
        i.cells_meshes--;
        i.cells_bytes -= geometry->cells_bytes;
    }
    note_use(geometry);
    i.kept_meshes.add(*geometry->kept, false);
    i.geometry.release(geometry->kept);
    const auto found = i.live_geometry.find(geometry);
    i.dead_geometry.emplace_back(release_frame(), std::move(found->second));
    i.live_geometry.erase(found);
}

// ---- drawing ------------------------------------------------------------------------------------------------------

// The path every draw takes. What is made of it is the recording half's (backend.cpp).
void GxmDevice::Submit(const gpu::Draw& draw) {
    if (!draw.vertexShader || !draw.pixelShader) return;  // device.cpp sends no such draw
    // A draw does not note the frame its textures, targets and geometry are read in. Only the memory of released
    // objects looks at that (retire), and Release notes the frame it records the release in, which no earlier draw's is
    // past (frames only count up), so a draw's note would change nothing.
    impl_->calls->draw(draw);
}

void GxmDevice::ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) {
    note_use(target);
    impl_->calls->clear_colour(target, rgba, rects, count);
}

void GxmDevice::ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) {
    note_use(target);
    impl_->calls->clear_depth(target, depth, stencil, z, s);
}

void GxmDevice::Copy(gpu::Texture* to, gpu::Texture* from) {
    // a scan under way would bring the old texels' answer back; the decisions forget theirs at the copy's record
    if (to) cancel_scan(*to);
    note_use(to);
    note_use(from);
    impl_->calls->copy(to, from);
}

bool GxmDevice::Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) {
    if (!texture) return false;
    note_use(texture);
    return impl_->calls->read(texture, pixels, width, height);
}

void GxmDevice::EndFrame(gpu::Texture* back, UINT width, UINT height) {
    note_use(back);
    impl_->calls->end_frame(back, width, height, impl_->cells_meshes, impl_->cells_bytes);
    impl_->ended = true;
}

void GxmDevice::Present() {
    impl_->calls->present();
    impl_->frames++;
    impl_->ended = false;
    retire();
    publish_scans();
}

void GxmDevice::SetVSync(bool on) { impl_->calls->set_vsync(on); }

void GxmDevice::drain() { impl_->calls->drain(); }

// ---- counters -----------------------------------------------------------------------------------------------------

Stats GxmDevice::stats() const {
    const Impl& i = *impl_;
    i.calls->settle();   // the recording half is idle: its counters are read
    const RecorderStats recorder = i.recorder->stats();
    const RingStats& ring = i.ring->stats();
    Stats stats;
    stats.frames = i.frames;
    stats.draws = recorder.draws - i.decider->left_out_draws();
    stats.dropped_draws = recorder.dropped_draws + (i.writer ? i.writer->dropped_draws() : 0);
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
    if (shader_times().report(created, sizeof created)) log(created);
    if (i.kept_meshes.meshes != 0) log(i.kept_meshes.line());
    const Stats current = stats();
    std::string runs;
    if (i.runs.report(current.frames - i.logged.frames, runs)) log(runs);
    const Stats since = current - i.logged;
    if (i.encoding && since.draws != 0) {
        const uint64_t bytes = i.writer->draw_packet_bytes();
        std::string line = "gxm: encode packets: " + std::to_string((bytes - i.logged_packet_bytes) / since.draws) +
                           " bytes a draw";
        if (i.player->differing() != 0) line += ", check differs " + std::to_string(i.player->differing());
        i.logged_packet_bytes = bytes;
        log(line);
    }
    log(stats_line(since, now - i.logged_at_ns));
    if (i.count_rows) {
        const RecorderStats recorder = i.recorder->stats();   // the recording half is still settled (stats)
        log(rows_line(recorder, i.logged_rows, since.frames).c_str());
        i.logged_rows = recorder;
        log(counts_line(i.decider->counts(), i.logged_decisions, since.frames));
        i.logged_decisions = i.decider->counts();
    }
    if (i.decisions.check) log(check_line(i.decider->counts()));
    i.logged = current;
    i.logged_at_ns = now;
}

}  // namespace jet2::gxm

// Whether the bank holds the vertex program of this HLSL for these attributes. A shader the port adds is asked for
// before its first draw (game/particle_batch_vita.cpp): an older bank would draw it with a fallback. The bank is only
// read after it is opened, so any thread may ask.
extern "C" int jet2_gxm_vertex_banked(const char* source, uint32_t length, uint32_t attributes) {
    using namespace jet2::gxm;
    return s_asked_bank && s_asked_bank->find(fnv1a64(std::string_view(source, length)), ShaderStage::kVertex,
                                              ShaderVariant::kFull, static_cast<uint16_t>(attributes)) >= 0;
}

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
