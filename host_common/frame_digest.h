#pragma once
// The frame digest log (spec M18-D10, plan Task T2a.0): --frame-digest-log <file>, deterministic runs only, both hosts.
//
// One line per finished frame, `frame <n> <16 hex digits>`, the digest of the bytes --record-frames writes for the frame
// itself (frame_record.h: serialize_frame_alone, a record with no start state and a zero identity). It is taken by
// xd3d8 on the thread that records, right before the frame is handed to the FrameQueue (xd3d8::set_frame_finished), so
// a frame the queue drops still has its line. It is the identity check of the Direct3D recorder (spec M18-D4.9): two
// builds, or two recorder modes, whose digest logs agree recorded the same frame lists, command for command and byte
// for byte, which a hash log of guest memory alone cannot show.
//
// Taking a digest also decides the lowering of each deferred NV2A draw, as recording the frame does
// (frame_record.cpp decide_lowering): the decision the renderer would take next, from the same bytes, so the renderer
// finds it made and nothing it draws changes.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

#include <rhi/rhi.h>

namespace host {

// The digest of `frame`: rhi::gxm::m17::hash_bytes of serialize_frame_alone(frame). False with `err` set when the frame
// cannot be serialized (an NV2A draw whose program has no microcode, which xd3d8 never records).
bool frame_list_digest(const rhi::FrameList& frame, uint64_t& digest, std::string& err);

// "frame <n> <16 lowercase hex digits>\n".
std::string format_frame_digest_line(uint64_t frame_number, uint64_t digest);

// The log file. One thread at a time calls add(): the one that finishes frames (the game thread, or the recorder's).
// Each line is flushed as it is written, because both hosts end with ExitProcess, which does not flush C streams; a
// run ended mid-line leaves a last line without its "\n", which a comparison ignores (as the hash log's, ruling R15).
class FrameDigestLog {
public:
    FrameDigestLog() = default;
    ~FrameDigestLog() { close(); }
    FrameDigestLog(const FrameDigestLog&) = delete;
    FrameDigestLog& operator=(const FrameDigestLog&) = delete;

    // Creates (or empties) `path`. False with `err` set when it cannot be created.
    bool open(const std::filesystem::path& path, std::string& err);
    // Writes the frame's line; a frame that cannot be digested gets `frame <n> none (<reason>)`.
    void add(const rhi::FrameList& frame);
    void close();

private:
    std::FILE* out_ = nullptr;
};

}  // namespace host
