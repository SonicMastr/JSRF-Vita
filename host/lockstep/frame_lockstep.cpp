#include "lockstep/frame_lockstep.h"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "lockstep/frame_dump.h"

namespace host::lockstep {

std::unique_ptr<FrameLockstep> FrameLockstep::create(const LockstepOptions& options, const LockstepHeader& header,
                                                     LockstepEnv env, std::string& err) {
    std::unique_ptr<FrameLockstep> lockstep(new FrameLockstep(options, std::move(env)));
    if (!options.hash_compare.empty()) {
        // Amendment A8: the whole reference is read now, so a bad one is refused before the guest starts.
        std::ifstream in(options.hash_compare, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        const std::string where = "--hash-compare " + options.hash_compare.string() + ": ";
        if (!in) {
            err = where + "cannot read it";
            return nullptr;
        }
        std::optional<HashLog> reference = parse_hash_log(text.str(), err);
        if (!reference) {
            err = where + err;
            return nullptr;
        }
        if (const std::optional<std::string> difference = header_difference(reference->header, header)) {
            err = where + *difference;
            return nullptr;
        }
        lockstep->comparer_ = std::make_unique<HashComparer>(std::move(reference->frames));
        lockstep->env_.log("lockstep: comparing with " + options.hash_compare.string() + " (" +
                           std::to_string(lockstep->comparer_->frames()) + " frames)");
    }
    if (!options.hash_log.empty()) {
        lockstep->writer_ = HashLogWriter::create(options.hash_log, header, err);
        if (!lockstep->writer_) return nullptr;
        lockstep->env_.log("lockstep: hash log " + options.hash_log.string());
    }
    return lockstep;
}

// Spec M4b-D12: pointers into a stack are only normalised when its top lies in the window (and the band below it is
// inside the window too). The OS has put every stack there in every run seen, but it does not promise to; a stack
// elsewhere would leave its pointers raw and make this run differ from one whose stacks are in the window. Said once
// per thread, with the range, so the cause is in the log.
void FrameLockstep::warn_about_stacks_outside_window(const std::vector<xkrnl::StackRange>& stacks) {
    for (const xkrnl::StackRange& stack : stacks) {
        if (!checked_stack_threads_.insert(stack.id).second) continue;
        if (stack.high >= kStackWindowLow + kStackBand && stack.high <= kStackWindowHigh) continue;
        char line[200];
        std::snprintf(line, sizeof line,
                      "lockstep: the stack of thread %u (0x%08X-0x%08X) is outside the window 0x%08X-0x%08X; pointers into "
                      "it are not normalised, so this run may not compare with one whose stacks are inside",
                      stack.id, stack.low, stack.high, kStackWindowLow, kStackWindowHigh);
        env_.log(line);
    }
}

void FrameLockstep::on_frame(uint64_t frame) {
    // Ruling R8: pokes, hashes, the log line, the dump, then the comparison.
    for (const Poke& p : options_.pokes) {
        if (p.frame != frame) continue;
        *env_.writable_dword(p.address) = p.value;
        char line[96];
        std::snprintf(line, sizeof line, "lockstep: poked 0x%08X = 0x%08X at frame %llu", p.address, p.value,
                      static_cast<unsigned long long>(frame));
        env_.log(line);
    }
    const std::vector<xkrnl::StackRange> stacks = env_.stack_ranges ? env_.stack_ranges() : std::vector<xkrnl::StackRange>{};
    warn_about_stacks_outside_window(stacks);
    const std::vector<Region> regions = frame_regions(env_.bytes, env_.heap_runs());
    FrameRecord record;
    record.frame = frame;
    record.tick = game_tick(env_.bytes);
    for (const Region& r : regions) record.hashes.push_back({r.name, hash_region(r, env_.bytes)});
    if (writer_) writer_->write(record);
    if (options_.dump_frame == frame) {
        std::string err;
        if (write_frame_dump(options_.dump_dir, frame, record.tick, regions, env_.bytes, stacks, err)) {
            env_.log("lockstep: frame " + std::to_string(frame) + " dumped to " + options_.dump_dir.string());
        } else {
            env_.log("lockstep: dump of frame " + std::to_string(frame) + " failed: " + err);
        }
    }
    if (comparer_) {
        const HashComparer::Verdict v = comparer_->check(record);
        if (v.note) env_.log(*v.note);
        if (v.divergence) env_.stop(3, *v.divergence);
    }
}

}  // namespace host::lockstep
