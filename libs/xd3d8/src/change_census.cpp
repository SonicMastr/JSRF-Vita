// Spec M24-D0: the change census (change_census.h).
#include "change_census.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace xd3d8::detail {
namespace {

// The snapshot's render states start after the four stage blocks; state n is at (kRenderStateBase - kSnapshotBegin)
// + 4n. States 0-56 are the combiner configuration (change_census.h).
constexpr size_t kRenderStatesOffset = size_t(kRenderStateBase - kSnapshotBegin);
constexpr size_t kOtherStatesOffset = kRenderStatesOffset + 57 * 4;

const char* const kGroupNames[] = {
    "stage0", "stage1", "stage2", "stage3", "combiner states", "other states", "vertex shader",
    "stream", "texture0", "texture1", "texture2", "texture3", "target", "pixel shader",
};
static_assert(sizeof kGroupNames / sizeof kGroupNames[0] == kChangeGroups, "one name a group");

// The name of a packet type in the census line, in PacketType order (xd3d8_back/packets.h).
const char* const kPacketNames[] = {
    "padding", "snapshot", "draw", "immediate", "texture create", "texture upload", "texture destroy",
    "open frame", "begin pass", "end pass", "clear", "present", "transform", "material", "light",
    "light enable", "viewport", "vertex constants", "device params", "viewport constants", "retire", "freeze",
    "state batch",
};
static_assert(sizeof kPacketNames / sizeof kPacketNames[0] == size_t(PacketType::kCount), "one name a packet type");

bool bytes_differ(const uint8_t* a, const uint8_t* b, size_t begin, size_t end) {
    return std::memcmp(a + begin, b + begin, end - begin) != 0;
}

}  // namespace

const char* change_group_name(uint32_t group) {
    return group < kChangeGroups ? kGroupNames[group] : "?";
}

uint32_t changed_groups(const DrawInputs& a, const DrawInputs& b) {
    uint32_t mask = 0;
    for (uint32_t stage = 0; stage < kStages; ++stage) {
        const size_t begin = size_t(stage) * kTextureStageStride;
        if (bytes_differ(a.snapshot, b.snapshot, begin, begin + kTextureStageStride)) mask |= 1u << (kGroupStage0 + stage);
    }
    if (bytes_differ(a.snapshot, b.snapshot, kRenderStatesOffset, kOtherStatesOffset)) mask |= 1u << kGroupCombinerStates;
    if (bytes_differ(a.snapshot, b.snapshot, kOtherStatesOffset, kSnapshotBytes)) mask |= 1u << kGroupOtherStates;
    if (a.vertex_shader != b.vertex_shader) mask |= 1u << kGroupVertexShader;
    if (a.stream_buffer != b.stream_buffer || a.stream_stride != b.stream_stride) mask |= 1u << kGroupStream;
    for (uint32_t n = 0; n < 4; ++n) {
        if (a.textures[n] != b.textures[n]) mask |= 1u << (kGroupTexture0 + n);
    }
    if (a.target != b.target) mask |= 1u << kGroupTarget;
    if (a.pixel_shader != b.pixel_shader) mask |= 1u << kGroupPixelShader;
    return mask;
}

void ChangeCensus::set_window(uint64_t first, uint64_t last) {
    active_ = true;
    if (this == &change_census()) g_change_census_on = true;   // the front's census, not a test's
    first_ = first;
    last_ = last;
}

void ChangeCensus::on_draw(const DrawInputs& inputs) {
    if (!active_) return;
    if (in_window() && have_previous_) {
        const uint32_t mask = changed_groups(previous_, inputs);
        ++draws_;
        uint32_t count = 0;
        for (uint32_t group = 0; group < kChangeGroups; ++group) {
            if (mask & (1u << group)) {
                ++group_changes_[group];
                ++count;
            }
        }
        if (count == 0) ++repeat_draws_;
        ++changed_at_once_[count < 3 ? count : 3];
    }
    previous_ = inputs;
    have_previous_ = true;
}

void ChangeCensus::on_packet(PacketType type, size_t bytes) {
    if (!active_ || !in_window() || size_t(type) >= packets_.size()) return;
    ++packets_[size_t(type)];
    packet_bytes_[size_t(type)] += bytes;
}

std::vector<std::string> ChangeCensus::on_present(uint64_t presented) {
    std::vector<std::string> lines;
    frame_ = presented + 1;
    if (!active_ || reported_ || presented < last_) return lines;
    reported_ = true;
    const double frames = double(last_ - first_ + 1);
    const auto pct = [this](uint64_t n) { return draws_ ? 100.0 * double(n) / double(draws_) : 0.0; };
    char line[512];
    std::snprintf(line, sizeof line,
                  "d3d change census %" PRIu64 "-%" PRIu64 ": %" PRIu64 " draws, %" PRIu64
                  " repeat (%.1f%%), %.1f draws a frame; groups changed at once: 1 %.1f%%, 2 %.1f%%, 3+ %.1f%% "
                  "(spec M24-D0)",
                  first_, last_, draws_, repeat_draws_, pct(repeat_draws_), double(draws_) / frames,
                  pct(changed_at_once_[1]), pct(changed_at_once_[2]), pct(changed_at_once_[3]));
    lines.emplace_back(line);
    std::string groups = "d3d change census: draws changing each group:";
    for (uint32_t group = 0; group < kChangeGroups; ++group) {
        std::snprintf(line, sizeof line, "%s %s %.1f%%", group ? "," : "", kGroupNames[group],
                      pct(group_changes_[group]));
        groups += line;
    }
    lines.push_back(groups);
    std::string packets = "d3d change census: packets a frame:";
    bool first = true;
    for (size_t type = 0; type < packets_.size(); ++type) {
        if (packets_[type] == 0) continue;
        std::snprintf(line, sizeof line, "%s %s %.1f (%.1f KiB)", first ? "" : ",", kPacketNames[type],
                      double(packets_[type]) / frames, double(packet_bytes_[type]) / frames / 1024.0);
        packets += line;
        first = false;
    }
    lines.push_back(packets);
    return lines;
}

bool g_change_census_on = false;

ChangeCensus& change_census() {
    static ChangeCensus census;
    return census;
}

}  // namespace xd3d8::detail
