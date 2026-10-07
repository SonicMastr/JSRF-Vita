#pragma once
// The hash log (spec M4b §4.3): the header, then one line per presented frame,
//   frame <n> tick <game tick> game_globals=<16 hex> game_object=<16 hex> heap=<16 hex>
// written by HashLogWriter (flushed per line, ruling R15) and read back for --hash-compare by HashComparer.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lockstep/header.h"

namespace host::lockstep {

struct RegionHash {
    std::string region;
    uint64_t hash = 0;
};
struct FrameRecord {
    uint64_t frame = 0;
    uint32_t tick = 0;
    std::vector<RegionHash> hashes;   // in region order
};

std::string format_frame(const FrameRecord& record);   // one line, ending in "\n"

struct HashLog {
    LockstepHeader header;
    std::vector<FrameRecord> frames;
};
// The whole log. A last line without its "\n" is ignored (the run that wrote it was ended mid-line, ruling R15); any
// other bad line is an error "line <n>: <reason>".
std::optional<HashLog> parse_hash_log(std::string_view text, std::string& err);

class HashLogWriter {
public:
    static std::unique_ptr<HashLogWriter> create(const std::filesystem::path& file, const LockstepHeader& header,
                                                 std::string& err);
    ~HashLogWriter();
    HashLogWriter(const HashLogWriter&) = delete;
    HashLogWriter& operator=(const HashLogWriter&) = delete;
    void write(const FrameRecord& record);

private:
    explicit HashLogWriter(std::FILE* out) : out_(out) {}
    std::FILE* out_;
};

class HashComparer {
public:
    explicit HashComparer(std::vector<FrameRecord> reference);
    struct Verdict {
        std::optional<std::string> divergence;   // "lockstep: diverged at frame <n> (tick <t>) in <region>[, ...]"
        std::optional<std::string> note;         // once: "lockstep: reference ends at frame <n>; ..." (amendment A8)
    };
    Verdict check(const FrameRecord& frame);
    size_t frames() const { return reference_.size(); }

private:
    std::map<uint64_t, FrameRecord> reference_;
    uint64_t last_frame_ = 0;
    bool told_end_ = false;
};

}  // namespace host::lockstep
