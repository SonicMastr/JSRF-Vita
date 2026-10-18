#include "frame_digest.h"

#include <cinttypes>
#include <vector>

#include "frame_record.h"
#include "gxm/m17/program_keys.h"   // hash_bytes
#include "platform.h"

namespace host {

bool frame_list_digest(const rhi::FrameList& frame, uint64_t& digest, std::string& err) {
    const std::vector<uint8_t> bytes = serialize_frame_alone(frame, err);
    if (bytes.empty()) return false;
    digest = rhi::gxm::m17::hash_bytes(bytes);
    return true;
}

std::string format_frame_digest_line(uint64_t frame_number, uint64_t digest) {
    char line[64];
    std::snprintf(line, sizeof line, "frame %" PRIu64 " %016" PRIx64 "\n", frame_number, digest);
    return line;
}

bool FrameDigestLog::open(const std::filesystem::path& path, std::string& err) {
    close();
    out_ = platform::open_file(path, "wb");
    if (!out_) {
        err = "cannot create the frame digest log " + path.string();
        return false;
    }
    return true;
}

void FrameDigestLog::add(const rhi::FrameList& frame) {
    if (!out_) return;
    uint64_t digest = 0;
    std::string err;
    if (frame_list_digest(frame, digest, err)) {
        std::fputs(format_frame_digest_line(frame.frame_number(), digest).c_str(), out_);
    } else {
        std::fprintf(out_, "frame %" PRIu64 " none (%s)\n", frame.frame_number(), err.c_str());
    }
    std::fflush(out_);   // ExitProcess does not flush C streams (ruling R15)
}

void FrameDigestLog::close() {
    if (out_) std::fclose(out_);
    out_ = nullptr;
}

}  // namespace host
