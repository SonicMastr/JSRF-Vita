#include "decode.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <new>

namespace jet2::gxm {

namespace {

// The record at `header`, which the recorder made there.
template <class Record>
const Record& as(const RecordHeader* header) {
    return *std::launder(reinterpret_cast<const Record*>(header));
}

}  // namespace

std::vector<uint32_t> frames_named(const char* list) {
    std::vector<uint32_t> frames;
    for (const char* at = list; at != nullptr && *at != 0;) {
        char* end = nullptr;
        frames.push_back(static_cast<uint32_t>(std::strtoul(at, &end, 10)));
        at = end != at && *end == ',' ? end + 1 : nullptr;
    }
    return frames;
}

void Player::draw(const DrawRecord& r) {
    const auto* at = reinterpret_cast<const uint8_t*>(&r + 1);
    const auto part = [&at](void* to, uint32_t size) {
        std::memcpy(to, at, size);
        at += size;
    };
    // what the record holds changes what the player keeps (records.h); the rest is as the draw before left it
    if (r.parts & kDrawTargets) {
        DrawTargets targets;
        part(&targets, sizeof targets);
        state_.colour = targets.colour.get();
        state_.depth = targets.depth.get();
    }
    if (r.parts & kDrawView) part(&state_.view, sizeof state_.view);
    if (r.parts & kDrawState) part(&state_.state, sizeof state_.state);
    if (r.parts & kDrawBlend) part(state_.blend_factor, sizeof state_.blend_factor);
    SinkDraw d;
    for (uint32_t i = 0; i < 4; i++) {
        if (r.texture_mask & (1u << i)) {
            RecordPtr<gpu::Texture> texture;
            part(&texture, sizeof texture);
            d.textures[i] = texture.get();
            d.samplers[i] = &state_.samplers[i];
        } else {
            d.textures[i] = nullptr;
            d.samplers[i] = nullptr;
        }
    }
    for (uint32_t i = 0; i < 4; i++)
        if (r.sampler_mask & (1u << i)) part(&state_.samplers[i], sizeof state_.samplers[i]);
    d.vertex_constants_whole = nullptr;
    if (r.parts & kDrawWholeConstants) {
        RecordPtr<const uint8_t> whole;
        part(&whole, sizeof whole);
        d.vertex_constants_whole = whole.get();
    }
    d.colour = state_.colour;
    d.depth = state_.depth;
    d.vertex_shader = r.vertex_shader.get();
    d.pixel_shader = r.pixel_shader.get();
    d.geometry = r.geometry.get();
    d.vertices = r.vertices.get();
    d.stride = r.stride;
    d.vertex_count = r.vertex_count;
    d.indices = r.indices.get();
    d.index_count = r.index_count;
    d.index32 = r.index32 != 0;
    d.vertex_constants = r.vertex_constants.get();
    d.vertex_constant_bytes = r.vertex_constant_bytes;
    d.pixel_constants = r.pixel_constants.get();
    d.pixel_constant_bytes = r.pixel_constant_bytes;
    d.viewport = state_.view.viewport;
    d.scissor = &state_.view.scissor;
    d.state = &state_.state;
    d.blend_factor = state_.blend_factor;
    d.stencil_ref = r.stencil_ref;
    d.without_blur = r.without_blur != 0;
    d.without_scale = r.without_scale != 0;
    d.blend_off = r.blend_off != 0;
    d.blend_off_by_region = r.blend_off_by_region != 0;
    d.alpha = r.alpha;
    sink_.draw(d);
}

bool Player::shooting() const {
    return std::find(shots_.begin(), shots_.end(), frame_) != shots_.end();
}

std::unique_ptr<uint64_t[]> Player::copy_of(const RecordHeader* header) {
    auto copy = std::make_unique<uint64_t[]>((header->size + 7) / 8);
    std::memcpy(copy.get(), header, header->size);
    return copy;
}

void Player::play(const RecordHeader* header) {
    switch (static_cast<RecordType>(header->type)) {
        case RecordType::Draw:
            draw(as<DrawRecord>(header));
            break;
        case RecordType::ClearColour: {
            const auto& r = as<ClearColourRecord>(header);
            const RECT* rects = r.all ? nullptr : std::launder(reinterpret_cast<const RECT*>(&r + 1));
            sink_.clear_colour(r.target.get(), r.rgba, rects, r.count);
            break;
        }
        case RecordType::ClearDepth: {
            const auto& r = as<ClearDepthRecord>(header);
            sink_.clear_depth(r.target.get(), r.depth != 0, r.stencil != 0, r.z, r.stencil_value);
            break;
        }
        case RecordType::Copy: {
            const auto& r = as<CopyRecord>(header);
            sink_.copy(r.to.get(), r.from.get());
            break;
        }
        case RecordType::Read: {
            const auto& r = as<ReadRecord>(header);
            ReadResult* result = r.result.get();
            result->ok = sink_.read(r.texture.get(), *result->pixels, result->width, result->height);
            break;
        }
        case RecordType::CreateTexture: {
            const auto& r = as<CreateTextureRecord>(header);
            sink_.create_texture(r.texture.get(), r.desc, r.data.get());
            break;
        }
        case RecordType::TextureScanned: {
            const auto& r = as<TextureScannedRecord>(header);
            sink_.texture_scanned(r.texture.get(), r.facts);
            break;
        }
        case RecordType::ReleaseTexture:
            sink_.release_texture(as<ReleaseTextureRecord>(header).texture.get());
            break;
        case RecordType::CreateShader: {
            const auto& r = as<CreateShaderRecord>(header);
            sink_.create_shader(r.shader.get(), static_cast<gpu::Stage>(r.stage), r.attributes);
            break;
        }
        case RecordType::ReleaseShader:
            sink_.release_shader(as<ReleaseShaderRecord>(header).shader.get());
            break;
        case RecordType::CreateGeometry: {
            const auto& r = as<CreateGeometryRecord>(header);
            uint8_t* block = r.block.get();
            const uint32_t vertex_bytes = r.stride * r.vertex_count;
            sink_.create_geometry(r.geometry.get(), reinterpret_cast<const float*>(block), r.stride, r.vertex_count,
                                  reinterpret_cast<const uint32_t*>(block + vertex_bytes), r.index_count, block);
            break;
        }
        case RecordType::ReleaseGeometry:
            sink_.release_geometry(as<ReleaseGeometryRecord>(header).geometry.get());
            break;
        case RecordType::EndFrame: {
            const auto& r = as<EndFrameRecord>(header);
            sink_.left_out(r.left_out_draws, r.left_out_indices);
            sink_.cells_held(r.cells_meshes, r.cells_bytes);
            sink_.end_frame(r.back.get(), r.width, r.height, frame_);
            break;
        }
        case RecordType::Present:
            sink_.present(frame_);
            frame_++;
            break;
        case RecordType::SetVSync:
            sink_.set_vsync(as<SetVSyncRecord>(header).on != 0);
            break;
        case RecordType::Shutdown:
            sink_.shutdown();
            stopped_ = true;
            break;
        case RecordType::Padding:  // the ring skips it
        default:
            assert(false);
            break;
    }
}

// The frame has been drawn and blitted to the display buffer: write it, and draw it again the other way (ShotCompare).
void Player::shoot(const RecordHeader* end_frame) {
    const bool compare = compare_ != ShotCompare::kNone;
    const bool programs = compare_ == ShotCompare::kReferencePrograms;
    const bool alpha = compare_ == ShotCompare::kAlphaRules;
    sink_.write_shot(frame_, !compare ? "shot" : programs ? "new" : alpha ? "rules" : "rows");
    if (compare) {
        if (programs) sink_.use_reference_programs(true);
        if (alpha) sink_.keep_alpha_test(true);
        sink_.use_whole_constants(true);
        state_ = shot_start_;   // the first of these records left out what the draw before the frame had
        for (const auto& record : replay_) play(reinterpret_cast<const RecordHeader*>(record.get()));
        play(end_frame);
        sink_.write_shot(frame_, programs ? "reference" : alpha ? "keep" : "whole");
        if (programs) sink_.use_reference_programs(false);
        if (alpha) sink_.keep_alpha_test(false);
        sink_.use_whole_constants(false);
    }
    for (const auto& record : releases_) play(reinterpret_cast<const RecordHeader*>(record.get()));
    replay_.clear();
    releases_.clear();
}

bool Player::step() {
    const RecordHeader* header = ring_.front();
    if (!header) return false;
    const RecordType type = static_cast<RecordType>(header->type);
    bool held = false;
    if (!shots_.empty() && shooting()) {
        if (compare_ != ShotCompare::kNone && (type == RecordType::Draw || type == RecordType::ClearColour ||
                                               type == RecordType::ClearDepth || type == RecordType::Copy)) {
            if (replay_.empty()) shot_start_ = state_;
            replay_.push_back(copy_of(header));
        } else if (type == RecordType::ReleaseTexture || type == RecordType::ReleaseShader ||
                   type == RecordType::ReleaseGeometry) {
            releases_.push_back(copy_of(header));
            held = true;
        }
    }
    if (!held) play(header);
    if (type == RecordType::EndFrame && !shots_.empty() && shooting()) shoot(header);
    ring_.pop();  // after the sink: the record's bytes were still in use
    return true;
}

void Player::run() {
    while (!stopped_) {
        if (!step()) ring_.sleep();
    }
}

}  // namespace jet2::gxm
