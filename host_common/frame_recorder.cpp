#include "frame_recorder.h"

#include <algorithm>
#include <cstring>

namespace host {

namespace fs = std::filesystem;

namespace {

// The colour targets one frame reads before it writes, in the order it first needs them (frame_recorder.h).
class TargetReads {
public:
    // `written_before`: whether a pass of an earlier frame has begun on the surface.
    TargetReads(const std::map<rhi::TextureId, bool>& colour_targets, bool back_buffer_written)
        : colour_targets_(colour_targets), back_buffer_written_(back_buffer_written) {}

    void begin_pass(const rhi::Target& target, const rhi::ClearOp& clear) {
        if (!clear.color) need(target.color);   // the pass keeps what the target holds
        written_.insert(target.color);
        current_ = target.color;
    }
    void clear(const rhi::ClearOp& op) {
        if (op.color) written_.insert(current_);   // a clear inside a pass covers the whole target
    }
    void sample(rhi::TextureId texture) {
        if (texture != 0 && colour_targets_.count(texture)) need(texture);
    }
    const std::vector<rhi::TextureId>& needed() const { return needed_; }

private:
    void need(rhi::TextureId surface) {
        if (written_.count(surface)) return;   // this frame's own contents, not the start state's
        const bool written_before = surface == kBackBufferTarget ? back_buffer_written_
                                                                  : colour_targets_.count(surface) && colour_targets_.at(surface);
        if (!written_before) return;           // both renderers clear a surface on its first use
        if (std::find(needed_.begin(), needed_.end(), surface) == needed_.end()) needed_.push_back(surface);
    }

    const std::map<rhi::TextureId, bool>& colour_targets_;   // alive at frame start -> written by an earlier frame
    bool back_buffer_written_;
    std::set<rhi::TextureId> written_;
    std::vector<rhi::TextureId> needed_;
    rhi::TextureId current_ = kBackBufferTarget;
};

}  // namespace

std::string check_record_range(const RecordRange& range) {
    if (range.first < 1) return "frame numbers start at 1";
    if (range.last < range.first) return "the last frame is before the first";
    if (range.last - range.first >= kMaxRecordedFrames)
        return "at most " + std::to_string(kMaxRecordedFrames) + " frames can be recorded at once";
    return {};
}

std::optional<RecordRange> record_range_of(const Options& options) {
    if (!options.record_frames) return std::nullopt;
    return RecordRange{options.record_frames->first, options.record_frames->second};
}

std::vector<uint64_t> frames_to_keep(const std::vector<uint64_t>& probes, const std::optional<RecordRange>& range) {
    std::vector<uint64_t> frames = probes;
    if (range && check_record_range(*range).empty())
        for (uint64_t frame = range->first; frame <= range->last; ++frame) frames.push_back(frame);
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    return frames;
}

void keep_frames_for_run(rhi::FrameQueue& queue, const Options& options, bool producer_waits) {
    const std::optional<RecordRange> range = record_range_of(options);
    queue.keep(frames_to_keep(options.probe_frames, range));
    if (options.keep_every_frame)
        queue.keep_every_frame();
    else if (range && check_record_range(*range).empty() && !producer_waits)
        queue.preserve_all();
}

FrameRecord FrameRecorder::capture(const rhi::FrameList& frame, const ReadColour& read) const {
    FrameRecord record;
    record.recorder = rhi::gxm::m17::current_build_identity();
    record.frame = frame;

    std::map<rhi::TextureId, bool> colour_targets;
    for (const auto& [id, shadow] : textures_) {
        record.alive.push_back({id, shadow.desc});
        if (shadow.desc.usage == rhi::TextureUsage::ColorTarget) colour_targets[id] = shadow.written;
    }

    // Walk the commands once: which sampled textures the draws read, and which targets the frame reads before writing.
    TargetReads reads(colour_targets, back_buffer_written_);
    std::set<rhi::TextureId> sampled;
    size_t passes = 0, clears = 0, draws = 0;
    for (const rhi::Command command : frame.commands()) {
        switch (command) {
            case rhi::Command::BeginPass:
                reads.begin_pass(frame.pass_target(passes), frame.pass_clear(passes));
                ++passes;
                break;
            case rhi::Command::Clear:
                reads.clear(frame.clears()[clears++]);
                break;
            case rhi::Command::Draw: {
                const rhi::DrawCall& draw = frame.draws()[draws++];
                for (const rhi::TextureBinding& binding : draw.textures) {
                    reads.sample(binding.texture);
                    const auto found = textures_.find(binding.texture);
                    if (found != textures_.end() && found->second.desc.usage == rhi::TextureUsage::Sampled)
                        sampled.insert(binding.texture);
                }
                break;
            }
            default:
                break;
        }
    }

    for (const rhi::TextureId id : sampled) {
        SampledTexture texture;
        texture.id = id;
        for (const auto& [mip, bytes] : textures_.at(id).levels) texture.levels.push_back({mip, bytes});
        record.sampled.push_back(std::move(texture));
    }

    for (const rhi::TextureId id : reads.needed()) {
        TargetColour colour;
        colour.id = id;
        colour.width = id == kBackBufferTarget ? kBackBufferWidth : textures_.at(id).desc.width;
        colour.height = id == kBackBufferTarget ? kBackBufferHeight : textures_.at(id).desc.height;
        rhi::ColorImage image;
        std::string why;
        if (!read(id, image, why)) {
            colour.unavailable = why.empty() ? "the renderer gave no reason" : why;
        } else if (image.width != colour.width || image.height != colour.height ||
                   image.rgba.size() != size_t(image.width) * image.height * 4) {
            colour.unavailable = "the renderer read back a " + std::to_string(image.width) + "x" +
                                 std::to_string(image.height) + " image where the surface is " +
                                 std::to_string(colour.width) + "x" + std::to_string(colour.height);
        } else {
            colour.rgba = std::move(image.rgba);
        }
        record.targets.push_back(std::move(colour));
    }
    return record;
}

void FrameRecorder::advance(const rhi::FrameList& frame) {
    size_t creates = 0, updates = 0, destroys = 0, passes = 0;
    for (const rhi::Command command : frame.commands()) {
        switch (command) {
            case rhi::Command::CreateTexture: {
                const rhi::TextureCreate& create = frame.texture_creates()[creates++];
                Shadow shadow;
                shadow.desc = create.desc;
                textures_[create.id] = std::move(shadow);
                break;
            }
            case rhi::Command::UpdateTexture: {
                const rhi::TextureUpdate& update = frame.texture_updates()[updates++];
                const auto found = textures_.find(update.id);
                if (found == textures_.end() || found->second.desc.usage != rhi::TextureUsage::Sampled) break;
                const uint8_t* bytes = frame.texture_bytes(update);
                found->second.levels[update.mip].assign(bytes, bytes + update.data.size);
                break;
            }
            case rhi::Command::DestroyTexture:
                textures_.erase(frame.texture_destroys()[destroys++]);
                break;
            case rhi::Command::BeginPass: {
                // Any pass that begins on a surface leaves it defined: it clears what was never written (pass_clear.h).
                const rhi::Target target = frame.pass_target(passes++);
                if (target.color == kBackBufferTarget) {
                    back_buffer_written_ = true;
                } else {
                    const auto found = textures_.find(target.color);
                    if (found != textures_.end()) found->second.written = true;
                }
                break;
            }
            default:
                break;
        }
    }
}

namespace {

class RecordingBackend : public rhi::Backend {
public:
    RecordingBackend(std::unique_ptr<rhi::Backend> inner, fs::path folder, RecordRange range, RecordLog log)
        : inner_(std::move(inner)), folder_(std::move(folder)), range_(range), log_(std::move(log)) {}

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        // An invalid frame is the inner backend's to refuse, with its own message; nothing is recorded of it.
        const bool valid = rhi::validate(frame).empty();
        if (valid && range_.contains(frame.frame_number()) && !record(frame, err)) return false;
        if (!inner_->execute(frame, err)) return false;
        if (valid) recorder_.advance(frame);
        return true;
    }

    const char* name() const override { return inner_->name(); }
    bool supports_nv2a_vertices() const override { return inner_->supports_nv2a_vertices(); }
    // The inner renderer's arena fences (spec M17-D5a): recording a frame never keeps it.
    uint32_t arena_fence() override { return inner_->arena_fence(); }
    bool arena_fence_passed(uint32_t fence) override { return inner_->arena_fence_passed(fence); }
    void wait_arena_fence(uint32_t fence) override { inner_->wait_arena_fence(fence); }
    bool read_color_image(rhi::TextureId target, rhi::ColorImage& image, std::string& err) override {
        return inner_->read_color_image(target, image, err);
    }
    void report_statistics() override {
        inner_->report_statistics();
        if (reported_ || !log_) return;
        reported_ = true;
        log_("frame record: " + std::to_string(written_) + " frames written to " + folder_.string() + ", " +
             std::to_string(unreplayable_) + " that cannot be replayed (colour history unavailable)");
    }

private:
    bool record(const rhi::FrameList& frame, std::string& err) {
        const FrameRecord captured = recorder_.capture(frame, [this](rhi::TextureId target, rhi::ColorImage& image,
                                                                     std::string& why) {
            return inner_->read_color_image(target, image, why);
        });
        if (!write_frame_record_file(folder_, captured, err)) {
            err = "frame record: " + err;
            return false;
        }
        size_t unavailable = 0;
        for (const TargetColour& target : captured.targets) unavailable += !target.unavailable.empty();
        ++written_;
        if (unavailable) ++unreplayable_;
        if (log_) {
            std::string line = "frame record: frame " + std::to_string(frame.frame_number()) + " written (" +
                               std::to_string(captured.alive.size()) + " textures alive, " +
                               std::to_string(captured.sampled.size()) + " sampled, " +
                               std::to_string(captured.targets.size()) + " target colours";
            if (unavailable) line += ", " + std::to_string(unavailable) + " unavailable: cannot be replayed";
            log_(line + ")");
        }
        return true;
    }

    std::unique_ptr<rhi::Backend> inner_;
    fs::path folder_;
    RecordRange range_;
    RecordLog log_;
    FrameRecorder recorder_;
    uint64_t written_ = 0, unreplayable_ = 0;
    bool reported_ = false;
};

}  // namespace

std::unique_ptr<rhi::Backend> create_recording_backend(std::unique_ptr<rhi::Backend> inner, const fs::path& folder,
                                                       const RecordRange& range, RecordLog log, std::string& err) {
    if (!inner) {
        err = "--record-frames: there is no renderer to record";
        return nullptr;
    }
    err = check_record_range(range);
    if (!err.empty()) {
        err = "--record-frames: " + err;
        return nullptr;
    }
    if (!check_record_folder(folder, err)) {
        err = "--record-dir: " + err;
        return nullptr;
    }
    return std::make_unique<RecordingBackend>(std::move(inner), folder, range, std::move(log));
}

}  // namespace host
