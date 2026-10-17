#pragma once
// M17 native GXM renderer: what a draw does when the offline bank lacks one of its programs (spec M17-D11; plan
// Task 15). Portable code: no program is ever compiled on the device, so a miss has exactly four outcomes.
//
//   Exact           both programs are in the bank.
//   StrictFallback  the bounded NV2A vertex program is missing and the strict program for the same bindings is in the
//                   bank (the collector always writes the strict key next to a bounded one, M16-D3a). The draw uses it.
//   Magenta         the vertex program is usable but the fragment program is missing: the draw runs the bank's magenta
//                   miss fragment program on its own vertex program (umbrella spec section 9).
//   Fail            no usable vertex program (a strict NV2A or fixed-function program missing, or a bounded one with
//                   no strict fallback in the bank), or any miss at all under --gxm-strict-bank or in a deterministic
//                   run. The renderer's execute() fails naming the key, as GLES2 does for an unavailable vertex program
//                   (gles2_backend.cpp:363-366); the GPU-only ruling allows neither a CPU route nor an omitted draw.
//
// Every missed key is appended to the MissLog once per run, whatever the outcome, so the next bank build can compile it
// (--gxm-miss-file). The caller writes MissLog::pending() to that file.
#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include "bank_format.h"
#include "program_keys.h"
#include "statistics.h"

namespace rhi::gxm::m17 {

enum class Resolution { Exact, StrictFallback, Magenta, Fail };

// The outcome and the one detail the enum cannot carry: a draw that is Magenta may be running on the strict fallback's
// vertex program (the bounded program missed too). The renderer picks its vertex program with this.
struct Resolved {
    Resolution resolution = Resolution::Exact;
    bool strict_vertex = false;     // use DrawKeys::strict_fallback's program instead of DrawKeys::vertex's
};

// The miss file's content in memory: key texts in the order first missed, each once.
class MissLog {
public:
    // Adds `key_text` unless the log already holds it. Returns whether it was new.
    bool append(const std::string& key_text);
    // The texts added since the last clear_pending(), in order.
    const std::vector<std::string>& pending() const { return pending_; }
    // Every text ever added stays known (dedupe lasts the run); this forgets only what was already written out.
    void clear_pending() { pending_.clear(); }
    size_t known_count() const { return known_.size(); }

private:
    std::set<std::string> known_;
    std::vector<std::string> pending_;
};

// The key's text as the miss file holds it: "vertex <hex>" or "fragment <hex>", the hex being the lower-case bytes of
// the key's canonical encoding (encode_key). Equal keys give equal text, so the text is also the dedupe identity, and
// the bank builder reads the encoding back from it. The spec does not fix this text; this is the choice.
std::string key_text(const VertexProgramKey& key);
std::string key_text(const FragmentProgramKey& key);

// Resolves one draw against the bank. `strict_or_deterministic` is --gxm-strict-bank or a deterministic run: any miss
// is then Fail (the missed keys are still logged).
Resolved resolve_draw(const DrawKeys& keys, const BankView& bank, bool strict_or_deterministic, MissLog& log);
inline Resolution resolve(const DrawKeys& keys, const BankView& bank, bool strict_or_deterministic, MissLog& log) {
    return resolve_draw(keys, bank, strict_or_deterministic, log).resolution;
}

// Counts an outcome in the statistics: every non-Exact draw is a miss.
void count_resolution(BackendStats& stats, Resolution resolution);

}  // namespace rhi::gxm::m17
