#include "patch/recompiled_ab_log.h"

#include <utility>

namespace host::patch {

void AbWriteLog::begin(uint64_t calls_out) {
    levels_.push_back(Level{calls_out, false, {}, {}});
}

bool AbWriteLog::logging(uint64_t calls_now) const {
    const Level& level = levels_.back();
    return calls_now == level.calls_out && !level.given_up;
}

void AbWriteLog::append(uint32_t address, uint32_t size, const uint8_t* old, bool first_chunk) {
    Level& level = levels_.back();
    if (level.given_up) return;
    if (first_chunk) level.writes.push_back(Write{address, 0, level.old_bytes.size()});
    level.writes.back().size += size;
    level.old_bytes.insert(level.old_bytes.end(), old, old + size);
    if (level.writes.size() >= max_writes_ || level.old_bytes.size() >= max_bytes_) give_up(level);
}

AbWriteLog::Level AbWriteLog::end() {
    Level level = std::move(levels_.back());
    levels_.pop_back();
    return level;
}

void AbWriteLog::keep_inner_effects() {
    if (!levels_.empty()) give_up(levels_.back());
}

size_t AbWriteLog::bytes_held() const {
    size_t bytes = 0;
    for (const Level& level : levels_) bytes += level.old_bytes.size() + level.writes.size() * sizeof(Write);
    return bytes;
}

void AbWriteLog::give_up(Level& level) {
    level.given_up = true;
    // Swapped with empty vectors, which frees their memory (clear() keeps it).
    std::vector<Write>().swap(level.writes);
    std::vector<uint8_t>().swap(level.old_bytes);
}

}  // namespace host::patch
