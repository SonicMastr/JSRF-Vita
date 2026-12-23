#include "gpu_live.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace jet2::gxm {
namespace {

// The metrics group a vertex or fragment job's values are of: the types go 1,1,2,2,3,3,0,0 from kVertex1.
uint32_t group_of(LiveJobType type) {
    const uint32_t index = static_cast<uint32_t>(type);
    return index <= static_cast<uint32_t>(LiveJobType::kFragment3) ? (index + 1) / 2 : 0;
}

bool is_vertex(LiveJobType type) {
    return type == LiveJobType::kVertex0 || type == LiveJobType::kVertex1 || type == LiveJobType::kVertex2 ||
           type == LiveJobType::kVertex3;
}

double ms(uint64_t total_us, uint32_t frames) { return static_cast<double>(total_us) / frames / 1000.0; }

unsigned long long mean(uint64_t total, uint32_t frames) { return (total + frames / 2) / frames; }

double kb(uint64_t total_bytes, uint32_t frames) { return static_cast<double>(total_bytes) / frames / 1024.0; }

}  // namespace

LiveTotals::LiveTotals(uint32_t own_process, uint32_t group) : own_process_(own_process), group_(group) {
    frames_.reserve(256);
    frame_entries_.reserve(256);
}

void LiveTotals::add(const uint8_t* data, uint32_t entries, uint32_t bytes, uint32_t lost) {
    if (lost != 0) {
        lost_ += lost;
        added_ = true;
    }
    uint32_t at = 0;
    for (uint32_t entry = 0; entry < entries; entry++) {
        LiveEntryHeader header;
        if (bytes - at < sizeof header) return;
        memcpy(&header, data + at, sizeof header);
        if (header.bytes < sizeof header || header.bytes > bytes - at) return;
        if (header.type == kLiveEntryJob) {
            LiveJob job;
            if (header.bytes < sizeof job) return;
            memcpy(&job, data + at, sizeof job);
            add_job(job);
        } else if (header.type == kLiveEntryParameterBuffer) {
            LiveParameterBuffer buffer;
            if (header.bytes < sizeof buffer) return;
            memcpy(&buffer, data + at, sizeof buffer);
            peak_bytes_ = std::max(peak_bytes_, buffer.peak_bytes);
            partial_renders_ += buffer.partial_render != 0;
            vertex_paused_ += buffer.vertex_paused != 0;
        } else if (header.type == kLiveEntryFrame) {
            LiveFrame frame;
            if (header.bytes < sizeof frame) return;
            memcpy(&frame, data + at, sizeof frame);
            frame_entries_.push_back({frame.frame, frame.duration_us, frame.active_us});
        }
        // an entry of a kind not known here is stepped over
        added_ = true;
        at += header.bytes;
    }
}

void LiveTotals::add_job(const LiveJob& job) {
    const LiveJobType type = static_cast<LiveJobType>(job.type);
    const uint64_t us = job.end_us >= job.start_us ? job.end_us - job.start_us : 0;
    if (type == LiveJobType::kFirmware) {   // the firmware's own work, whatever process it names
        firmware_jobs_++;
        firmware_us_ += us;
        return;
    }
    if (job.type > static_cast<uint8_t>(LiveJobType::kFragment0) || group_of(type) != group_) {
        lost_++;   // of another group (one was being counted until a moment ago): its values would be misread
        return;
    }
    if (job.process != own_process_) {
        other_jobs_++;
        other_us_ += us;
        other_process_ = job.process;
        return;
    }
    note_frame(job.frame);
    Stage& stage = stages_[std::min<uint32_t>(job.scene, kPlaces - 1)][is_vertex(type) ? kVertex : kFragment];
    stage.jobs++;
    stage.partial += job.partial != 0;
    stage.core_us += us;
    // A scene's jobs of one frame end before those of the next begin, so another frame number closes the span.
    if (stage.span_open && stage.span_frame != job.frame) close_span(stage);
    if (!stage.span_open) {
        stage.span_open = true;
        stage.span_frame = job.frame;
        stage.span_first_us = job.start_us;
        stage.span_last_us = job.end_us;
    } else {
        stage.span_first_us = std::min(stage.span_first_us, job.start_us);
        stage.span_last_us = std::max(stage.span_last_us, job.end_us);
    }
    if (group_ == 1) {
        const uint32_t shares = is_vertex(type) ? 1 : 3;
        for (uint32_t i = 0; i < shares; i++) stage.share_us[i] += static_cast<double>(job.values.shares[i]) * us;
    } else if (group_ == 2) {
        const uint32_t counts = is_vertex(type) ? 4 : 3;
        for (uint32_t i = 0; i < counts; i++) stage.counts[i] += job.values.counts[i];
    } else if (group_ == 3) {
        stage.counts[0] += job.values.counts[0];
    }
}

void LiveTotals::note_frame(uint32_t frame) {
    const auto at = std::lower_bound(frames_.begin(), frames_.end(), frame);
    if (at == frames_.end() || *at != frame) frames_.insert(at, frame);
}

void LiveTotals::close_span(Stage& stage) {
    if (!stage.span_open) return;
    if (stage.span_last_us > stage.span_first_us) stage.span_us += stage.span_last_us - stage.span_first_us;
    stage.span_open = false;
}

std::string LiveTotals::stage_line(uint32_t place, StageKind kind, const Stage& stage, uint32_t frames) const {
    char text[320];
    int length = snprintf(text, sizeof text,
                          "gxm live scene %u %s: %.1f jobs a frame, %.2f ms on the cores, %.2f ms first to last, "
                          "%u partial",
                          place, kind == kVertex ? "vertex" : "fragment", static_cast<double>(stage.jobs) / frames,
                          ms(stage.core_us, frames), ms(stage.span_us, frames), stage.partial);
    char* more = text + length;
    const size_t room = sizeof text - static_cast<size_t>(length);
    const double busy = stage.core_us != 0 ? static_cast<double>(stage.core_us) : 1.0;
    if (group_ == 1 && kind == kVertex) {
        snprintf(more, room, "; USSE %.1f%% busy", stage.share_us[0] / busy);
    } else if (group_ == 1) {
        snprintf(more, room, "; USSE %.1f%% busy, texture reads %.1f%% dependent %.1f%% not", stage.share_us[0] / busy,
                 stage.share_us[1] / busy, stage.share_us[2] / busy);
    } else if (group_ == 2 && kind == kVertex) {
        snprintf(more, room, "; primitives %llu in %llu out, vertices %llu in %llu out", mean(stage.counts[0], frames),
                 mean(stage.counts[1], frames), mean(stage.counts[2], frames), mean(stage.counts[3], frames));
    } else if (group_ == 2) {
        snprintf(more, room, "; pixels %llu before HSR, %llu out, %llu samples", mean(stage.counts[0], frames),
                 mean(stage.counts[1], frames), mean(stage.counts[2], frames));
    } else if (group_ == 3 && kind == kVertex) {
        snprintf(more, room, "; parameter buffer writes %.1f KB", kb(stage.counts[0], frames));
    } else if (group_ == 3) {
        snprintf(more, room, "; ISP reads %.1f KB", kb(stage.counts[0], frames));
    }
    return text;
}

std::vector<std::string> LiveTotals::lines() {
    std::vector<std::string> out;
    if (!added_) return out;
    const uint32_t frames = std::max<uint32_t>(1, static_cast<uint32_t>(frames_.size()));
    // Whose a frame entry is: this process's when one of its jobs has the number. The entries of all processes lie end
    // to end in time (m30n-v1: 117 a second of 8.3 ms, ours and the overlay's in turn), so all their durations over
    // this process's frames is how long a frame of ours lasts.
    uint64_t all_us = 0, active_us = 0, other_active_us = 0;
    uint32_t other_frames = 0;
    for (const FrameSeen& entry : frame_entries_) {
        all_us += entry.duration_us;
        if (std::binary_search(frames_.begin(), frames_.end(), entry.number)) {
            active_us += entry.active_us;
        } else {
            other_frames++;
            other_active_us += entry.active_us;
        }
    }
    char text[320];
    snprintf(text, sizeof text,
             "gxm live (group %u): %u frames, a frame %.2f ms, GPU active %.2f ms; parameter buffer peak %u KB, partial "
             "renders %u, vertex jobs paused %u; entries lost %u",
             group_, static_cast<uint32_t>(frames_.size()), ms(all_us, frames), ms(active_us, frames), peak_bytes_ / 1024,
             partial_renders_, vertex_paused_, lost_);
    out.push_back(text);
    for (uint32_t place = 0; place < kPlaces; place++) {
        for (uint32_t kind = 0; kind < kStages; kind++) {
            Stage& stage = stages_[place][kind];
            if (stage.jobs == 0) continue;
            close_span(stage);
            out.push_back(stage_line(place, static_cast<StageKind>(kind), stage, frames));
        }
    }
    if (firmware_jobs_ != 0) {
        snprintf(text, sizeof text, "gxm live firmware: %.1f jobs a frame, %.2f ms",
                 static_cast<double>(firmware_jobs_) / frames, ms(firmware_us_, frames));
        out.push_back(text);
    }
    if (other_jobs_ != 0 || other_frames != 0) {
        snprintf(text, sizeof text,
                 "gxm live other processes (such as 0x%x): %.1f jobs a frame, %.2f ms on the cores; %u frames of their "
                 "own, GPU active %.2f ms",
                 other_process_, static_cast<double>(other_jobs_) / frames, ms(other_us_, frames), other_frames,
                 ms(other_active_us, std::max<uint32_t>(1, other_frames)));
        out.push_back(text);
    }
    *this = LiveTotals(own_process_, group_);
    return out;
}

}  // namespace jet2::gxm
