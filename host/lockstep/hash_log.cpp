#include "lockstep/hash_log.h"

#include <algorithm>
#include <cinttypes>
#include <sstream>

namespace host::lockstep {
namespace {

bool parse_frame_line(const std::string& line, FrameRecord& r, std::string& reason) {
    std::istringstream in(line);
    std::string k_frame, k_tick;
    unsigned long long frame = 0;
    unsigned long tick = 0;
    if (!(in >> k_frame >> frame >> k_tick >> tick) || k_frame != "frame" || k_tick != "tick") {
        reason = "expected 'frame <n> tick <t> <region>=<hash> ...'";
        return false;
    }
    r.frame = frame;
    r.tick = uint32_t(tick);
    std::string field;
    while (in >> field) {
        const size_t eq = field.find('=');
        const std::string hex = eq == std::string::npos ? "" : field.substr(eq + 1);
        if (eq == 0 || hex.size() != 16 || hex.find_first_not_of("0123456789abcdef") != std::string::npos) {
            reason = "bad region hash '" + field + "'";
            return false;
        }
        r.hashes.push_back({field.substr(0, eq), std::stoull(hex, nullptr, 16)});
    }
    if (r.hashes.empty()) {
        reason = "no region hashes";
        return false;
    }
    return true;
}

}  // namespace

std::string format_frame(const FrameRecord& record) {
    std::string line = "frame " + std::to_string(record.frame) + " tick " + std::to_string(record.tick);
    char hex[24];
    for (const RegionHash& h : record.hashes) {
        std::snprintf(hex, sizeof hex, "%016" PRIx64, h.hash);
        line += " " + h.region + "=" + hex;
    }
    return line + "\n";
}

std::optional<HashLog> parse_hash_log(std::string_view text, std::string& err) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t nl = text.find('\n'); nl != std::string_view::npos; nl = text.find('\n', start)) {
        lines.emplace_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    // Whatever follows the last "\n" is an incomplete line (ruling R15): ignored.
    if (lines.size() < 2) {
        err = "line 1: expected the two '# jsrf-lockstep' header lines";
        return std::nullopt;
    }
    HashLog log;
    const std::optional<LockstepHeader> header = parse_header(lines[0], lines[1], err);
    if (!header) return std::nullopt;
    log.header = *header;
    for (size_t i = 2; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        FrameRecord r;
        std::string reason;
        if (!parse_frame_line(lines[i], r, reason)) {
            err = "line " + std::to_string(i + 1) + ": " + reason;
            return std::nullopt;
        }
        log.frames.push_back(std::move(r));
    }
    return log;
}

std::unique_ptr<HashLogWriter> HashLogWriter::create(const std::filesystem::path& file, const LockstepHeader& header,
                                                     std::string& err) {
    std::FILE* out = nullptr;
    // _wfopen_s: the host is Windows-only, and the path may hold characters outside the ANSI code page.
    if (_wfopen_s(&out, file.c_str(), L"wb") != 0 || !out) {
        err = "cannot create the hash log " + file.string();
        return nullptr;
    }
    std::fputs(format_header(header).c_str(), out);
    std::fflush(out);
    return std::unique_ptr<HashLogWriter>(new HashLogWriter(out));
}

HashLogWriter::~HashLogWriter() {
    std::fclose(out_);
}

void HashLogWriter::write(const FrameRecord& record) {
    // Flushed per line (ruling R15): jsrf.exe ends with ExitProcess, which does not flush C streams.
    std::fputs(format_frame(record).c_str(), out_);
    std::fflush(out_);
}

HashComparer::HashComparer(std::vector<FrameRecord> reference) {
    for (FrameRecord& r : reference) {
        last_frame_ = std::max(last_frame_, r.frame);
        reference_[r.frame] = std::move(r);
    }
}

HashComparer::Verdict HashComparer::check(const FrameRecord& frame) {
    Verdict v;
    if (frame.frame > last_frame_) {
        if (!told_end_) {
            told_end_ = true;
            v.note = "lockstep: reference ends at frame " + std::to_string(last_frame_) +
                     "; later frames are not compared";
        }
        return v;
    }
    const auto it = reference_.find(frame.frame);
    std::string regions;
    for (const RegionHash& h : frame.hashes) {
        bool same = false;
        if (it != reference_.end()) {
            for (const RegionHash& r : it->second.hashes) same = same || (r.region == h.region && r.hash == h.hash);
        }
        if (!same) regions += (regions.empty() ? "" : ", ") + h.region;
    }
    if (!regions.empty()) {
        v.divergence = "lockstep: diverged at frame " + std::to_string(frame.frame) + " (tick " +
                       std::to_string(frame.tick) + ") in " + regions;
    }
    return v;
}

}  // namespace host::lockstep
