#include "patch/recompiled_ab.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "game/hybrid/recomp_rows.h"
#include "game/recomp/cpu.h"
#include "game/recomp/ops.h"
#include "patch/exec_arena.h"

namespace host::patch {
namespace {

using game::recomp::Cpu;

constexpr uint32_t kJmpBytes = 5;

struct RowStats {
    uint64_t calls = 0;
    uint64_t compared = 0;
    uint64_t skipped = 0;   // due, but the translation called out
};

// One write the translation made, with the bytes it replaced.
struct Write {
    uint32_t address;
    uint32_t size;
    size_t old_at;   // offset of the old bytes in Level::old_bytes
};

// A comparison whose translation is running. Comparisons nest: a row called while another's translation runs may be
// compared too (a function that never returns, the game's main loop, would otherwise hold off every other). Each
// logs the writes made while it is the innermost. An inner comparison runs its original as x86 code, which makes the
// outer one call out, so the outer is never compared with writes it did not log.
struct Level {
    uint64_t calls_out = 0;   // game::hybrid::x86_calls() when it started: a level that has called out stops logging
    std::vector<Write> writes;
    std::vector<uint8_t> old_bytes;
};

// A level that logs more writes than this is given up: a translation that has run that long without calling out is
// not one a comparison can afford to undo.
constexpr size_t kMaxLoggedWrites = size_t(1) << 22;

struct Harness {
    RecompiledAbConfig config;
    std::map<uint32_t, RowStats> rows;
    std::vector<Level> levels;
    // An original is running: the rows it calls run their translations uncompared. A comparison started there would
    // leave its own frame's exception record in the guest's SEH frames below the original's, where the translation's
    // run left the outer comparison's (see log_write).
    bool in_original = false;
    std::vector<uint8_t> globals_after;   // the game globals as the translation left them
};
Harness* g_harness = nullptr;


// Appends `size` old bytes of a write at `address` (a chunk of it when it is long) to the innermost level.
__declspec(noinline) void append_write(uint32_t address, uint32_t size, const uint8_t* old, bool first_chunk) {
    Level& level = g_harness->levels.back();
    if (first_chunk) level.writes.push_back(Write{address, 0, level.old_bytes.size()});
    level.writes.back().size += size;
    level.old_bytes.insert(level.old_bytes.end(), old, old + size);
}

// Whether the innermost level still logs: it has not called out, nor reached the cap.
__declspec(noinline) bool innermost_logs() {
    const Level& level = g_harness->levels.back();
    return game::hybrid::x86_calls() == level.calls_out && level.writes.size() < kMaxLoggedWrites;
}

// A nested comparison that keeps its translation's effects (it is not compared) hands its write log to the level
// that encloses it, which can then still undo everything its own translation did.
__declspec(noinline) void merge_into_parent(const Level& child) {
    if (g_harness->levels.empty()) return;
    Level& parent = g_harness->levels.back();
    const size_t base = parent.old_bytes.size();
    parent.old_bytes.insert(parent.old_bytes.end(), child.old_bytes.begin(), child.old_bytes.end());
    for (const Write& w : child.writes) parent.writes.push_back(Write{w.address, w.size, base + w.old_at});
}

// game::recomp's write hook while a translation runs under comparison: the old bytes of every write, before it.
//
// This function and run_row hold no object of a class: on 32-bit Windows MSVC gives a function that does (a vector's
// or, in a debug build, any container iterator) an exception record in the thread's exception list while it runs.
// That list is the Windows TEB's ExceptionList, which is the game's fs:[0]; a translation running under such a frame
// would read the frame's record as the head, where the original reads its caller's (recomp/runtime.h atomic_begin has
// the same reason). The containers are reached only through the noinline helpers, whose records are gone when they
// return.
void log_write(uint32_t address, uint32_t size) {
    if (!innermost_logs()) return;
    uint8_t chunk[64];
    for (uint32_t done = 0; done < size; done += sizeof chunk) {
        const uint32_t n = size - done < sizeof chunk ? size - done : uint32_t(sizeof chunk);
        std::memcpy(chunk, game::recomp::host(address + done), n);
        append_write(address, n, chunk, done == 0);
    }
}

// The write hook as the innermost level needs it: on while a comparison's translation runs.
void set_write_hook() {
    game::recomp::g_write_hook = g_harness->levels.empty() ? nullptr : &log_write;
}

// The ranges the translation wrote, merged and sorted.
std::vector<std::pair<uint32_t, uint32_t>> written_ranges(const std::vector<Write>& writes) {
    std::vector<std::pair<uint32_t, uint32_t>> ranges;   // [begin, end)
    for (const Write& w : writes) ranges.emplace_back(w.address, w.address + w.size);
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<uint32_t, uint32_t>> merged;
    for (const auto& r : ranges) {
        if (!merged.empty() && r.first <= merged.back().second)
            merged.back().second = std::max(merged.back().second, r.second);
        else
            merged.push_back(r);
    }
    return merged;
}

std::string hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(v));
    return text;
}

std::string row_name(uint32_t address) {
    char text[16];
    std::snprintf(text, sizeof text, "f_%08X", unsigned(address));
    return text;
}

// The original runs through game::hybrid::call_x86, whose CALL leaves a host return address where the translation's
// caller left the guest's. A function that copies its return address as data (the CRT's __SEH_prolog at 0x0017D1F8,
// _alloca_probe) then holds one where the other holds the other: the same value seen through the two calls.
struct ReturnAddresses {
    uint32_t original = 0;      // the host address the original saw
    uint32_t translation = 0;   // the guest address the translation saw
    bool same(uint32_t in_original, uint32_t in_translation) const {
        return in_original == original && in_translation == translation;
    }
};

// The first register that differs between the original (`a`) and the translation (`b`), or "".
std::string register_difference(const Cpu& a, const Cpu& b, const ReturnAddresses& returns) {
    const char* names[] = {"EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI"};
    const uint32_t* ra = &a.eax;
    const uint32_t* rb = &b.eax;
    for (int i = 0; i < 8; ++i) {
        if (ra[i] != rb[i] && !returns.same(ra[i], rb[i]))
            return std::string(names[i]) + " original " + hex(ra[i]) + ", translation " + hex(rb[i]);
    }
    for (int x = 0; x < 8; ++x) {
        for (int lane = 0; lane < 4; ++lane) {
            if (a.xmm[x].lane[lane] != b.xmm[x].lane[lane])
                return "XMM" + std::to_string(x) + " lane " + std::to_string(lane) + " original " +
                       hex(a.xmm[x].lane[lane]) + ", translation " + hex(b.xmm[x].lane[lane]);
        }
    }
    if (a.st_top != b.st_top)
        return "the x87 stack's depth original " + std::to_string(a.st_top) + ", translation " + std::to_string(b.st_top);
    for (uint32_t i = 0; i < a.st_top && i < 8; ++i) {
        if (std::memcmp(&a.st[i], &b.st[i], 8) != 0) {
            char text[96];
            std::snprintf(text, sizeof text, "x87 stack value %u original %.17g, translation %.17g", unsigned(i), a.st[i],
                          b.st[i]);
            return text;
        }
    }
    // The sticky flags the translation tracks (game/recomp/ops.h): DE and UE. The original's FPU also raises PE and
    // the untracked ones, which the translation reports or leaves out by design.
    const uint16_t tracked = game::recomp::kX87Denormal | game::recomp::kX87Underflow;
    if ((a.x87_status & tracked) != (b.x87_status & tracked))
        return "the x87 sticky flags DE and UE original " + hex(a.x87_status & tracked) + ", translation " +
               hex(b.x87_status & tracked);
    if (a.direction != b.direction)
        return "the direction flag original " + hex(a.direction) + ", translation " + hex(b.direction);
    if (a.x87_control != b.x87_control)
        return "the x87 control word original " + hex(a.x87_control) + ", translation " + hex(b.x87_control);
    if (a.mxcsr != b.mxcsr) return "MXCSR original " + hex(a.mxcsr) + ", translation " + hex(b.mxcsr);
    if (a.returns_float != b.returns_float)
        return std::string("a float result in ST0: original ") + (a.returns_float ? "yes" : "no") + ", translation " +
               (b.returns_float ? "yes" : "no");
    if (a.returns_float) {
        uint64_t sa, sb;
        std::memcpy(&sa, &a.st0, 8);
        std::memcpy(&sb, &b.st0, 8);
        if (sa != sb) {
            char text[96];
            std::snprintf(text, sizeof text, "ST0 original %.17g, translation %.17g", a.st0, b.st0);
            return text;
        }
    }
    return "";
}

// Not inlined: run_row runs on every row's call and must have no exception state of its own, or the rows it runs
// would find its record at the head of their exception list (see log_write).
__declspec(noinline) void compare(uint32_t address, uint64_t call, Cpu& c, game::recomp::Function translation) {
    Harness& h = *g_harness;
    RowStats& stats = h.rows[address];
    const auto& activity = h.config.kernel_activity;

    // 1. The translation, its writes logged.
    const Cpu before = c;
    const uint32_t guest_return = game::recomp::load32(before.esp);   // before either run can write its slot
    const uint64_t calls_out = game::hybrid::x86_calls();
    const uint64_t timestamps = game::recomp::timestamp_reads();
    const uint64_t activity_before = activity ? activity() : 0;
    h.levels.push_back(Level{calls_out, {}, {}});
    set_write_hook();
    translation(c);
    const Level level = std::move(h.levels.back());
    h.levels.pop_back();
    set_write_hook();
    // 2. Effects outside guest memory cannot be undone: keep them. A call that read the time stamp counter cannot be
    // compared either: the original reads the processor's.
    if (game::hybrid::x86_calls() != calls_out || level.writes.size() >= kMaxLoggedWrites ||
        game::recomp::timestamp_reads() != timestamps || (activity && activity() != activity_before)) {
        ++stats.skipped;
        merge_into_parent(level);
        return;
    }
    // 3. What the translation left, then its writes undone, then the original from the same registers.
    const Cpu translated = c;
    const std::vector<std::pair<uint32_t, uint32_t>> ranges = written_ranges(level.writes);
    // Copied with memcpy in this frame, not by a vector function: one of the bytes may be the head of the thread's
    // exception list (the game's fs:[0]), which reads as the record of whichever function with exception state is
    // running (see log_write); in this frame it is this function's, as the translation and the original see it.
    size_t total = 0;
    for (const auto& r : ranges) total += r.second - r.first;
    std::vector<uint8_t> written(total);
    size_t offset = 0;
    for (const auto& r : ranges) {
        std::memcpy(written.data() + offset, game::recomp::host(r.first), r.second - r.first);
        offset += r.second - r.first;
    }
    // The globals too, on this function's first comparison and every globals_every-th (recompiled_ab.h).
    const bool check_globals = stats.compared % h.config.globals_every == 0;
    h.globals_after.clear();
    if (check_globals) {
        for (const AbRegion& region : h.config.regions)
            h.globals_after.insert(h.globals_after.end(), region.host, region.host + region.size);
    }
    for (size_t i = level.writes.size(); i > 0; --i) {
        const Write& w = level.writes[i - 1];
        std::memcpy(game::recomp::host(w.address), level.old_bytes.data() + w.old_at, w.size);
    }
    c = before;
    uint8_t* site = nullptr;
    uint8_t jmp[kJmpBytes] = {};
    const auto original = h.config.originals.find(address);
    if (original != h.config.originals.end()) {
        site = h.config.code.ptr(address, kJmpBytes);
        std::memcpy(jmp, site, kJmpBytes);
        std::memcpy(site, original->second.data(), kJmpBytes);
        flush_icache(site, kJmpBytes);
    }
    // The original is entered as a jump with ESP at the return address (game::hybrid::call_x86 calls it one dword
    // higher, so its CALL's return address takes the slot, and puts the slot back afterwards).
    game::recomp::g_write_hook = nullptr;
    h.in_original = true;
    game::hybrid::call_x86(address, c.esp + 4, guest_return);
    h.in_original = false;
    set_write_hook();
    if (site) {
        std::memcpy(site, jmp, kJmpBytes);
        flush_icache(site, kJmpBytes);
    }
    ++stats.compared;
    // The call's ESP (at its return address) places a differing stack byte in the function's frame.
    const std::string where = "A/B: " + row_name(address) + " differs from the original at call " +
                              std::to_string(call) + " (ESP " + hex(before.esp) + "): ";
    if (activity && activity() != activity_before) {
        h.config.stop("A/B: " + row_name(address) + "'s original let other code run at call " + std::to_string(call) +
                      ", where its translation did not (spec M13-D11)");
        return;
    }
    // 4. Compare.
    const ReturnAddresses returns{game::hybrid::x86_return_address(), guest_return};
    const std::string registers = register_difference(c, translated, returns);
    if (!registers.empty()) {
        h.config.stop(where + registers);
        return;
    }
    // A register holding the copy of the return address takes the guest's, as in a run without A/B.
    uint32_t* left = &c.eax;
    const uint32_t* translated_left = &translated.eax;
    for (int i = 0; i < 8; ++i) {
        if (left[i] != translated_left[i]) left[i] = translated_left[i];
    }
    size_t at = 0;
    for (const auto& r : ranges) {
        const uint8_t* now = game::recomp::host(r.first);
        const uint32_t length = r.second - r.first;
        for (uint32_t k = 0; k < length; ++k) {
            if (now[k] != written[at + k]) {
                // A copy of the return address (ReturnAddresses): skip the dword that holds it on both sides.
                bool copy = false;
                for (uint32_t start = k > 3 ? k - 3 : 0; start <= k && start + 4 <= length && !copy; ++start) {
                    uint32_t in_original, in_translation;
                    std::memcpy(&in_original, now + start, 4);
                    std::memcpy(&in_translation, written.data() + at + start, 4);
                    if (returns.same(in_original, in_translation)) {
                        // The run goes on from the original's state: give the copy the guest's return address, as a
                        // run without A/B leaves it, since the game reads stack it never wrote.
                        std::memcpy(game::recomp::host(r.first + start), &in_translation, 4);
                        copy = true;
                        k = start + 3;
                    }
                }
                if (copy) continue;
                char text[128];
                std::snprintf(text, sizeof text, "memory at 0x%08X: original 0x%02X, translation 0x%02X",
                              unsigned(r.first + k), now[k], written[at + k]);
                h.config.stop(where + text);
                return;
            }
        }
        at += r.second - r.first;
    }
    at = 0;
    for (const AbRegion& region : h.config.regions) {
        if (!check_globals) break;
        if (std::memcmp(region.host, h.globals_after.data() + at, region.size) != 0) {
            for (uint32_t k = 0; k < region.size; ++k) {
                if (region.host[k] != h.globals_after[at + k]) {
                    char text[128];
                    std::snprintf(text, sizeof text, "memory at 0x%08X: original 0x%02X, translation 0x%02X",
                                  unsigned(region.va + k), region.host[k], h.globals_after[at + k]);
                    h.config.stop(where + text);
                    return;
                }
            }
        }
        at += region.size;
    }
}

// Counts a call of the row at `address` and says whether it is compared: a row listed for A/B, not called from an
// original that is running, on its first call or every nth after it. `call` receives its number.
__declspec(noinline) bool comparison_due(uint32_t address, uint64_t* call) {
    Harness& h = *g_harness;
    const auto found = h.rows.find(address);
    if (found == h.rows.end() || h.in_original) return false;
    *call = found->second.calls++;
    return *call % h.config.every == 0;
}

// The row runner (game::hybrid::set_row_runner). Like log_write it holds no object of a class. Only a call is compared:
// the original runs as a call, with its return address at ESP, which a jump into a row need not have.
void run_row(Cpu& c, uint32_t address, game::recomp::Function translation, bool called) {
    uint64_t call = 0;
    if (called && comparison_due(address, &call))
        compare(address, call, c, translation);
    else
        translation(c);
}

}  // namespace

void start_recompiled_ab(RecompiledAbConfig config) {
    stop_recompiled_ab();
    g_harness = new Harness;
    if (config.every == 0) config.every = 1;
    if (config.globals_every == 0) config.globals_every = 1;
    for (uint32_t address : config.rows) g_harness->rows[address] = RowStats{};
    g_harness->config = std::move(config);
    game::hybrid::set_row_runner(&run_row);
}

void stop_recompiled_ab() {
    game::hybrid::set_row_runner(nullptr);
    delete g_harness;
    g_harness = nullptr;
}

std::string recompiled_ab_summary() {
    if (!g_harness) return "";
    uint64_t compared = 0, skipped = 0, functions = 0;
    for (const auto& [address, stats] : g_harness->rows) {
        compared += stats.compared;
        skipped += stats.skipped;
        functions += stats.compared > 0;
    }
    return "A/B recompiled: " + std::to_string(compared) + " comparisons of " + std::to_string(functions) +
           " functions, " + std::to_string(skipped) + " calls not compared (they called out)";
}

}  // namespace host::patch
