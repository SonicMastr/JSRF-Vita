#include "page_census.h"

#include <game/recomp/cpu.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <unordered_set>
#include <cstring>

#if defined(_WIN32)
#include <windows.h>
// dbghelp resolves the hooks' return addresses (a translated function's code) to the translation's symbol names.
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <intrin.h>
#define JSRF_CENSUS_RETURN_ADDRESS() (reinterpret_cast<uint64_t>(_ReturnAddress()))
#elif defined(__GNUC__)
#define JSRF_CENSUS_RETURN_ADDRESS() (reinterpret_cast<uint64_t>(__builtin_return_address(0)))
#else
#define JSRF_CENSUS_RETURN_ADDRESS() (uint64_t(0))
#endif

namespace native::census {

PageCensus::PageCensus(uint32_t guest_limit)
    : pages_((guest_limit + (1u << kPageShift) - 1) >> kPageShift),
      lines_(pages_ * kLinesPerPage),
      page_lines_(new std::atomic<Line*>[pages_]),
      game_bits_(lines_, 0),
      draw_bits_(lines_, 0),
      game_first_read_(lines_, 0),
      draw_first_read_(lines_, 0),
      page_stamp_(pages_, 0),
      page_worst_(pages_, 0),
      page_flags_(pages_, 0) {
    for (uint32_t i = 0; i < pages_; ++i) page_lines_[i].store(nullptr, std::memory_order_relaxed);
}

PageCensus::~PageCensus() {
    for (uint32_t i = 0; i < pages_; ++i) delete[] page_lines_[i].load(std::memory_order_relaxed);
}

Line* PageCensus::line_for(uint32_t line_index) {
    const uint32_t page = line_index >> (kPageShift - kLineShift);
    Line* lines = page_lines_[page].load(std::memory_order_acquire);
    if (!lines) {
        // Both threads can be the first to touch a page: the loser frees its copy.
        Line* fresh = new Line[kLinesPerPage]();
        Line* expected = nullptr;
        if (page_lines_[page].compare_exchange_strong(expected, fresh, std::memory_order_acq_rel)) {
            lines = fresh;
        } else {
            delete[] fresh;
            lines = expected;
        }
    }
    return &lines[line_index & (kLinesPerPage - 1)];
}

const Line* PageCensus::existing_line(uint32_t line_index) const {
    if (line_index >= lines_) return nullptr;
    const Line* lines = page_lines_[line_index >> (kPageShift - kLineShift)].load(std::memory_order_acquire);
    return lines ? &lines[line_index & (kLinesPerPage - 1)] : nullptr;
}

const Line* PageCensus::line_at(uint32_t address) const {
    return existing_line(address >> kLineShift);
}

LineClass PageCensus::classify(unsigned game_bits, unsigned draw_bits) {
    const bool game_wrote = game_bits & kWrite, game_read = game_bits & kRead;
    const bool draw_wrote = draw_bits & kWrite, draw_read = draw_bits & kRead;
    if (game_wrote && draw_wrote) return ((game_bits | draw_bits) & 4) ? LineClass::Mixed : LineClass::Blind;
    if (game_wrote && draw_read) return LineClass::Snapshot;
    if (draw_wrote && game_read) return LineClass::Reverse;
    return LineClass::None;
}

// The worst class of the line's sixteen dwords, each classed on its own; `dwords` (if given) counts them by class.
unsigned PageCensus::region_of(uint32_t address) {
    if (address >= 0x040DF000 && address < 0x040E1000) return 1;   // the game thread's guest stack (this host's block)
    if (address >= 0x04200000 && address < 0x04201000) return 2;   // the matrix stack's matrices (kGameStackDepth of 64)
    if (address >= 0x00264BF8 && address < 0x00264C14) return 2;   // its globals (game::matrix::kStackGlobalsBegin)
    return 0;
}

LineClass PageCensus::classify_line(uint32_t line_index, uint32_t game_bits, uint32_t draw_bits, uint64_t* dwords,
                                    uint64_t (*regions)[5], Line* line) const {
    LineClass worst = LineClass::None;
    for (unsigned d = 0; d < 16; ++d) {
        const unsigned game = ((game_bits >> d) & 1u) | (((game_bits >> (16 + d)) & 1u) << 1) |
                              (((game_first_read_[line_index] >> d) & 1u) << 2);
        const unsigned draw = ((draw_bits >> d) & 1u) | (((draw_bits >> (16 + d)) & 1u) << 1) |
                              (((draw_first_read_[line_index] >> d) & 1u) << 2);
        const LineClass cls = classify(game, draw);
        if (cls == LineClass::None) continue;
        if (dwords) ++dwords[unsigned(cls)];
        if (regions) ++regions[region_of((line_index << kLineShift) + 4 * d)][unsigned(cls)];
        if (line) line->words[unsigned(cls) - 1] |= uint16_t(1u << d);
        worst = std::max(worst, cls);
    }
    return worst;
}

LineClass PageCensus::window_class_of(uint32_t address) const {
    const uint32_t line = address >> kLineShift;
    return line < lines_ ? classify_line(line, game_bits_[line], draw_bits_[line], nullptr, nullptr, nullptr) : LineClass::None;
}

void PageCensus::begin_window() {
    end_window();
    ++window_number_;
    open_.store(true, std::memory_order_release);
}

void PageCensus::access(Role role, bool store, uint32_t address, uint32_t size, uint64_t writer) {
    if (size == 0 || role == Role::Other) return;
    if (uint64_t(address) + size > (uint64_t(lines_) << kLineShift)) {
        out_of_range_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const unsigned r = role == Role::Game ? 0 : 1;
    // Counters in Totals are written by one thread each (index r), and read after the window is closed.
    if (store) {
        ++totals_.stores[r];
        totals_.store_bytes[r] += size;
    } else {
        ++totals_.loads[r];
        totals_.load_bytes[r] += size;
    }
    std::vector<uint32_t>& bits = r == 0 ? game_bits_ : draw_bits_;
    const unsigned field = r * 2 + (store ? 0 : 1);
    const uint32_t first = address >> kLineShift;
    const uint32_t last = (address + size - 1) >> kLineShift;
    for (uint32_t line = first; line <= last; ++line) {
        const uint32_t line_start = line << kLineShift;
        const uint32_t from = std::max(address, line_start);
        const uint32_t to =
            uint32_t(std::min<uint64_t>(uint64_t(address) + size, uint64_t(line_start) + (1u << kLineShift)));
        Line* counters = line_for(line);
        counters->win[field] += to - from;
        counters->cum[field] += to - from;
        // The dwords of this line the access covers (a byte or a halfword marks its dword).
        const uint32_t first_dword = (from - line_start) >> 2, last_dword = (to - 1 - line_start) >> 2;
        const uint32_t mask = ((1u << (last_dword - first_dword + 1)) - 1u) << first_dword;
        const uint32_t add = store ? mask : mask << 16;
        if (bits[line] == 0) touched_[r].push_back(line);
        if (!store) {
            // A read of a dword this thread has not yet touched this window consumes data written before the window
            // or by the other thread.
            const uint32_t seen = (bits[line] | (bits[line] >> 16)) & 0xFFFFu;
            (r == 0 ? game_first_read_ : draw_first_read_)[line] |= uint16_t(mask & ~seen);
        }
        bits[line] |= add;
    }
    if (store && writer) ++writers_[r][WriterKey{writer, first >> (kPageShift - kLineShift)}];
}

void PageCensus::end_window() {
    if (!open_.load(std::memory_order_acquire)) return;
    open_.store(false, std::memory_order_release);
    ++totals_.windows;
    totals_.other_events = other_events_.load(std::memory_order_relaxed);
    totals_.out_of_range = out_of_range_.load(std::memory_order_relaxed);
    window_pages_.clear();
    auto handle = [&](uint32_t line) {
        const uint32_t game = game_bits_[line], draw = draw_bits_[line];
        const uint32_t page = line >> (kPageShift - kLineShift);
        if (page_stamp_[page] != window_number_) {
            page_stamp_[page] = window_number_;
            page_worst_[page] = 0;
            page_flags_[page] = 0;
            window_pages_.push_back(page);
        }
        if (game & 0xFFFFu) {
            ++totals_.lines_written[0];
            page_flags_[page] |= 1;
        }
        if (draw & 0xFFFFu) {
            ++totals_.lines_written[1];
            page_flags_[page] |= 2;
        }
        const LineClass cls = classify_line(line, game, draw, totals_.dwords_by_class, totals_.dwords_by_region, line_for(line));
        if (cls == LineClass::None) {
            // Both touched the line and one wrote it, but no dword is on both sides: false sharing at line grain.
            if (game && draw && ((game | draw) & 0xFFFFu)) ++totals_.lines_false_shared;
            return;
        }
        Line* counters = line_for(line);
        ++counters->windows[unsigned(cls) - 1];
        ++totals_.lines_by_class[unsigned(cls)];
        page_worst_[page] = std::max<uint8_t>(page_worst_[page], uint8_t(cls));
        if (cls == LineClass::Snapshot) page_flags_[page] |= 4;
    };
    for (uint32_t line : touched_[0]) handle(line);
    for (uint32_t line : touched_[1])
        if (game_bits_[line] == 0) handle(line);   // lines in both lists were handled above
    for (uint32_t page : window_pages_) {
        const uint8_t flags = page_flags_[page];
        if (flags & 1) ++totals_.pages_written[0];
        if (flags & 2) ++totals_.pages_written[1];
        if ((flags & 3) == 3) ++totals_.pages_both_written;
        if (flags & 4) ++totals_.snapshot_pages;
        if (page_worst_[page]) ++totals_.pages_by_worst[page_worst_[page]];
    }
    for (unsigned r = 0; r < 2; ++r) {
        for (uint32_t line : touched_[r]) {
            game_bits_[line] = 0;
            draw_bits_[line] = 0;
            game_first_read_[line] = 0;
            draw_first_read_[line] = 0;
            if (Line* counters = line_for(line)) std::memset(counters->win, 0, sizeof counters->win);
        }
        touched_[r].clear();
    }
}

namespace {
const char* class_name(LineClass c) {
    switch (c) {
        case LineClass::Snapshot: return "snapshot";
        case LineClass::Blind: return "scratch";
        case LineClass::Reverse: return "reverse";
        case LineClass::Mixed: return "mixed";
        case LineClass::None: break;
    }
    return "none";
}

struct PageSummary {
    uint32_t page = 0;
    uint64_t bytes[4] = {};         // cumulative game write, game read, draw write, draw read, all lines
    uint64_t shared_bytes = 0;      // cumulative bytes on the lines that were ever in a class
    uint32_t windows[4] = {};       // sum of the lines' windows by class
    LineClass worst = LineClass::None;
};
}  // namespace

void PageCensus::dump(std::FILE* out, size_t max_pages, const Resolver& resolve_writer, const Memory& memory) const {
    const Totals& t = totals_;
    std::fprintf(out, "TOTALS windows=%llu out_of_range=%llu other_events=%llu\n", (unsigned long long)t.windows,
                 (unsigned long long)t.out_of_range, (unsigned long long)t.other_events);
    for (unsigned r = 0; r < 2; ++r)
        std::fprintf(out, "EVENTS role=%s stores=%llu store_bytes=%llu loads=%llu load_bytes=%llu\n",
                     r == 0 ? "game" : "draw", (unsigned long long)t.stores[r], (unsigned long long)t.store_bytes[r],
                     (unsigned long long)t.loads[r], (unsigned long long)t.load_bytes[r]);
    std::fprintf(out,
                 "WINDOWSUM pages_written_game=%llu pages_written_draw=%llu pages_both=%llu lines_written_game=%llu "
                 "lines_written_draw=%llu snapshot_pages=%llu\n",
                 (unsigned long long)t.pages_written[0], (unsigned long long)t.pages_written[1],
                 (unsigned long long)t.pages_both_written, (unsigned long long)t.lines_written[0],
                 (unsigned long long)t.lines_written[1], (unsigned long long)t.snapshot_pages);
    for (unsigned c = 1; c <= 4; ++c)
        std::fprintf(out, "CLASS %s worst_pages=%llu lines=%llu dwords=%llu\n", class_name(LineClass(c)),
                     (unsigned long long)t.pages_by_worst[c], (unsigned long long)t.lines_by_class[c],
                     (unsigned long long)t.dwords_by_class[c]);
    for (unsigned r = 0; r < 3; ++r)
        std::fprintf(out, "REGION %s snapshot=%llu blind=%llu reverse=%llu mixed=%llu\n",
                     r == 0 ? "other" : r == 1 ? "stack" : "matrix", (unsigned long long)t.dwords_by_region[r][1],
                     (unsigned long long)t.dwords_by_region[r][2], (unsigned long long)t.dwords_by_region[r][3],
                     (unsigned long long)t.dwords_by_region[r][4]);
    std::fprintf(out, "FALSE_SHARED lines=%llu\n", (unsigned long long)t.lines_false_shared);

    std::vector<PageSummary> pages;
    for (uint32_t page = 0; page < pages_; ++page) {
        const Line* lines = page_lines_[page].load(std::memory_order_acquire);
        if (!lines) continue;
        PageSummary s;
        s.page = page;
        for (uint32_t i = 0; i < kLinesPerPage; ++i) {
            for (unsigned f = 0; f < 4; ++f) s.bytes[f] += lines[i].cum[f];
            const unsigned shared = unsigned(lines[i].windows[0]) + lines[i].windows[1] + lines[i].windows[2] +
                                    lines[i].windows[3];
            if (!shared) continue;
            for (unsigned c = 0; c < 4; ++c) {
                s.windows[c] += lines[i].windows[c];
                if (lines[i].windows[c]) s.worst = std::max(s.worst, LineClass(c + 1));
            }
            for (unsigned f = 0; f < 4; ++f) s.shared_bytes += lines[i].cum[f];
        }
        if (s.worst != LineClass::None) pages.push_back(s);
    }
    std::sort(pages.begin(), pages.end(),
              [](const PageSummary& a, const PageSummary& b) { return a.shared_bytes > b.shared_bytes; });
    // Every shared line, for the offline summary: its cumulative bytes, its windows and the words ever in each class.
    for (const PageSummary& s : pages) {
        const Line* lines = page_lines_[s.page].load(std::memory_order_acquire);
        for (uint32_t k = 0; k < kLinesPerPage; ++k) {
            const Line& l = lines[k];
            if (!(l.windows[0] | l.windows[1] | l.windows[2] | l.windows[3])) continue;
            std::fprintf(out, "L 0x%08X gw=%u gr=%u dw=%u dr=%u win=%u,%u,%u,%u words=%04x,%04x,%04x,%04x\n",
                         (s.page << kPageShift) + (k << kLineShift), l.cum[0], l.cum[1], l.cum[2], l.cum[3],
                         l.windows[0], l.windows[1], l.windows[2], l.windows[3], l.words[0], l.words[1], l.words[2],
                         l.words[3]);
        }
    }
    for (const PageSummary& s : pages)
        std::fprintf(out, "P 0x%08X worst=%s shared_bytes=%llu gw=%llu gr=%llu dw=%llu dr=%llu snap=%u blind=%u rev=%u mixed=%u\n",
                     s.page << kPageShift, class_name(s.worst), (unsigned long long)s.shared_bytes,
                     (unsigned long long)s.bytes[0], (unsigned long long)s.bytes[1], (unsigned long long)s.bytes[2],
                     (unsigned long long)s.bytes[3], s.windows[0], s.windows[1], s.windows[2], s.windows[3]);

    // Detail for the top pages: their lines, the memory at them, and the host code that stored to them.
    const size_t shown = std::min(max_pages, pages.size());
    std::unordered_map<uint32_t, std::vector<std::pair<std::pair<uint64_t, unsigned>, uint32_t>>> page_writers;
    {
        std::unordered_map<uint32_t, bool> wanted;
        for (size_t i = 0; i < shown; ++i) wanted[pages[i].page] = true;
        for (unsigned r = 0; r < 2; ++r)
            for (const auto& entry : writers_[r])
                if (wanted.count(entry.first.page))
                    page_writers[entry.first.page].push_back({{entry.first.writer, r}, entry.second});
    }
    for (size_t i = 0; i < shown; ++i) {
        const PageSummary& s = pages[i];
        std::fprintf(out, "DETAIL 0x%08X worst=%s shared_bytes=%llu\n", s.page << kPageShift, class_name(s.worst),
                     (unsigned long long)s.shared_bytes);
        const Line* lines = page_lines_[s.page].load(std::memory_order_acquire);
        std::vector<uint32_t> order;
        for (uint32_t k = 0; k < kLinesPerPage; ++k)
            if (lines[k].windows[0] + lines[k].windows[1] + lines[k].windows[2] + lines[k].windows[3]) order.push_back(k);
        auto weight = [&](uint32_t k) {
            return uint64_t(lines[k].cum[0]) + lines[k].cum[1] + lines[k].cum[2] + lines[k].cum[3];
        };
        std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return weight(a) > weight(b); });
        if (order.size() > 10) order.resize(10);
        for (uint32_t k : order) {
            const uint32_t address = (s.page << kPageShift) + (k << kLineShift);
            std::fprintf(out, "  LINE 0x%08X gw=%u gr=%u dw=%u dr=%u snap=%u blind=%u rev=%u mixed=%u data=", address,
                         lines[k].cum[0], lines[k].cum[1], lines[k].cum[2], lines[k].cum[3], lines[k].windows[0],
                         lines[k].windows[1], lines[k].windows[2], lines[k].windows[3]);
            if (const uint8_t* bytes = memory ? memory(address) : nullptr)
                for (unsigned b = 0; b < 64; ++b) std::fprintf(out, "%02x", bytes[b]);
            std::fprintf(out, "\n");
        }
        auto& writers = page_writers[s.page];
        std::sort(writers.begin(), writers.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        if (writers.size() > 8) writers.resize(8);
        for (const auto& w : writers)
            std::fprintf(out, "  WRITER %s count=%u %s\n", w.first.second == 0 ? "game" : "draw", w.second,
                         resolve_writer ? resolve_writer(w.first.first).c_str() : "?");
    }
}

}  // namespace native::census

// --- The hooks ------------------------------------------------------------------------------------------------------

namespace native {
namespace {

census::PageCensus* g_census = nullptr;
std::string g_path;
uint32_t g_first_frame = 0, g_last_frame = 0;
thread_local census::Role t_role = census::Role::Other;

// The second pass of the word census (spec M19-D8, JSRF_CENSUS_WATCH=<file of hex word addresses>): for the words a first
// report named, who stored and who loaded them, as the hook's return address (the translated function) with the role and
// a count. One map for each role, each touched by its own thread only.
std::unordered_set<uint32_t> g_watch_words;
struct WatchKey {
    uint32_t word;
    uint8_t store;
    uint64_t site;
    bool operator<(const WatchKey& o) const {
        return word != o.word ? word < o.word : store != o.store ? store < o.store : site < o.site;
    }
};
std::map<WatchKey, uint32_t> g_watch_counts[2];
// Whether a watched word changed between a job's post and its join (the update's whole stretch beside that job): a word the update
// rewrites with the value it had never shows the draw anything new, whoever touches it.
struct WatchValue {
    uint32_t value = 0;
    bool valid = false;
    uint32_t windows = 0, changed = 0;
};
std::map<uint32_t, WatchValue> g_watch_values;
bool g_watch_window_open = false;
bool watch_readable(uint32_t word) {
    xplat_vm_region region;
    const uint8_t* host = xmem::host<const uint8_t>(word);
    return xplat_vm_query(host, &region) && region.state == XPLAT_VM_COMMITTED && (region.prot & XPLAT_VM_READ) != 0;
}
// JSRF_CENSUS_RANGE=<lo>-<hi> (hex guest addresses): a draw-thread load of a dword whose value lies in [lo, hi) is a load of
// a pointer into the structure; the translated function that made it is a candidate for a draw-thread variant (spec M19-D8).
[[maybe_unused]] uint32_t g_range_lo = 0;   // (used only by a build that tracks loads)
uint32_t g_range_hi = 0;
std::map<uint64_t, uint32_t> g_range_pointer_loads;   // draw thread only: return address -> count
std::map<uint64_t, uint32_t> g_range_word_loads;      // draw thread only: loads of words inside the range, by function

// The access hooks: only a build that tracks loads installs them (page_census_activate_hooks); the Vita's does not, and
// -Werror there refuses an unused function.
#if defined(JSRF_RECOMP_TRACK_LOADS)
void account(bool store, uint32_t address, uint32_t size, uint64_t writer) {
    census::PageCensus* c = g_census;
    if (!c->open()) return;
    const census::Role role = t_role;
    if (role == census::Role::Other) {
        c->count_other();
        return;
    }
    if (!g_watch_words.empty()) {
        for (uint32_t word = address & ~3u; word < address + size; word += 4)
            if (g_watch_words.count(word)) ++g_watch_counts[role == census::Role::Game ? 0 : 1][WatchKey{word, uint8_t(store), writer}];
    }
    if (g_range_hi && role == census::Role::Draw && !store) {
        if (size == 4 && address < 0x0A000000) {
            const uint32_t value = *xmem::host<const uint32_t>(address);
            if (value >= g_range_lo && value < g_range_hi) ++g_range_pointer_loads[writer];
        }
        if (address >= g_range_lo && address < g_range_hi) ++g_range_word_loads[writer];
    }
    c->access(role, store, address, size, writer);
}

void store_hook(uint32_t address, uint32_t size) {
    account(true, address, size, JSRF_CENSUS_RETURN_ADDRESS());
}
void load_hook(uint32_t address, uint32_t size) {
    account(false, address, size, JSRF_CENSUS_RETURN_ADDRESS());
}
#endif

std::string resolve_symbol(uint64_t address) {
    char text[300];
#if defined(_WIN32)
    static bool initialized = false;
    if (!initialized) {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        initialized = SymInitialize(GetCurrentProcess(), nullptr, TRUE) != 0;
    }
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    DWORD64 displacement = 0;
    if (initialized && SymFromAddr(GetCurrentProcess(), address, &displacement, symbol)) {
        std::snprintf(text, sizeof text, "%s+0x%llx", symbol->Name, (unsigned long long)displacement);
        return text;
    }
#endif
    std::snprintf(text, sizeof text, "host 0x%llx", (unsigned long long)address);
    return text;
}

}  // namespace

bool enable_page_census(const std::string& path, uint32_t first_frame, uint32_t last_frame, std::string& error) {
#if defined(JSRF_RECOMP_TRACK_LOADS)
    (void)error;
    if (g_census) return true;
    g_census = new census::PageCensus();
    g_path = path;
    g_first_frame = first_frame;
    g_last_frame = last_frame;
    std::string list;
#if defined(_WIN32)
    {
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "JSRF_CENSUS_WATCH") == 0 && value) list = value;
        std::free(value);
    }
#else
    if (const char* value = std::getenv("JSRF_CENSUS_WATCH")) list = value;
#endif
    {
        std::string range;
#if defined(_WIN32)
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "JSRF_CENSUS_RANGE") == 0 && value) range = value;
        std::free(value);
#else
        if (const char* value = std::getenv("JSRF_CENSUS_RANGE")) range = value;
#endif
        const size_t dash = range.find('-');
        if (dash != std::string::npos) {
            g_range_lo = uint32_t(std::strtoul(range.substr(0, dash).c_str(), nullptr, 16));
            g_range_hi = uint32_t(std::strtoul(range.substr(dash + 1).c_str(), nullptr, 16));
        }
    }
    if (!list.empty()) {
        std::ifstream in(list);
        std::string token;
        while (in >> token) g_watch_words.insert(uint32_t(std::strtoul(token.c_str(), nullptr, 16)) & ~3u);
    }
    return true;
#else
    (void)path;
    (void)first_frame;
    (void)last_frame;
    error = "--overlap-page-census needs a build with JSRF_RECOMP_TRACK_WRITES and JSRF_RECOMP_TRACK_LOADS";
    return false;
#endif
}

bool page_census_enabled() {
    return g_census != nullptr;
}

void page_census_activate_hooks() {
#if defined(JSRF_RECOMP_TRACK_LOADS)
    if (!g_census) return;
    // The game thread is whichever thread posts the jobs; page_census_job_posted marks it.
    game::recomp::g_write_hook = &store_hook;
    game::recomp::g_load_hook = &load_hook;
#endif
}

void page_census_job_posted(uint32_t frame) {
    if (!g_census) return;
    t_role = census::Role::Game;
    if (frame > g_last_frame) {
        // The range is over, and the draw is idle (serial: not yet posted; overlap: joined by the turn): write the
        // report from here, on the game thread, so the exit has nothing to wait for.
        page_census_finish();
        return;
    }
    if (frame >= g_first_frame) {
        g_census->begin_window();
        if (!g_watch_words.empty()) {
            for (uint32_t word : g_watch_words) {
                WatchValue& v = g_watch_values[word];
                v.valid = watch_readable(word);
                if (v.valid) v.value = *xmem::host<const uint32_t>(word);
            }
            g_watch_window_open = true;
        }
    } else {
        g_census->end_window();
    }
}

void page_census_job_joined() {
    if (g_census) g_census->end_window();
    if (g_census && g_watch_window_open) {
        g_watch_window_open = false;
        for (auto& entry : g_watch_values) {
            WatchValue& v = entry.second;
            if (!v.valid || !watch_readable(entry.first)) continue;
            ++v.windows;
            if (*xmem::host<const uint32_t>(entry.first) != v.value) ++v.changed;
        }
    }
}

void page_census_mark_draw_thread(bool draw) {
    if (g_census) t_role = draw ? census::Role::Draw : census::Role::Other;
}

void page_census_finish() {
    if (!g_census) return;
#if defined(JSRF_RECOMP_TRACK_LOADS)
    game::recomp::g_write_hook = nullptr;
    game::recomp::g_load_hook = nullptr;
#endif
    g_census->end_window();
    std::FILE* out = nullptr;
#if defined(_WIN32)
    if (fopen_s(&out, g_path.c_str(), "wb") != 0) out = nullptr;
#else
    out = std::fopen(g_path.c_str(), "wb");
#endif
    if (out) {
        g_census->dump(out, 120, &resolve_symbol,
                       [](uint32_t address) { return static_cast<const uint8_t*>(xmem::host<const uint8_t>(address)); });
        std::fclose(out);
    }
    if (g_range_hi) {
        std::FILE* rf = nullptr;
        const std::string rpath = g_path + ".range";
#if defined(_WIN32)
        if (fopen_s(&rf, rpath.c_str(), "wb") != 0) rf = nullptr;
#else
        rf = std::fopen(rpath.c_str(), "wb");
#endif
        if (rf) {
            for (const auto& e : g_range_pointer_loads)
                std::fprintf(rf, "POINTER_LOAD %u %s\n", e.second, resolve_symbol(e.first).c_str());
            for (const auto& e : g_range_word_loads)
                std::fprintf(rf, "WORD_LOAD %u %s\n", e.second, resolve_symbol(e.first).c_str());
            std::fclose(rf);
        }
    }
    if (!g_watch_words.empty()) {
        std::FILE* wf = nullptr;
        const std::string wpath = g_path + ".watch";
#if defined(_WIN32)
        if (fopen_s(&wf, wpath.c_str(), "wb") != 0) wf = nullptr;
#else
        wf = std::fopen(wpath.c_str(), "wb");
#endif
        if (wf) {
            for (const auto& e : g_watch_values)
                std::fprintf(wf, "CHANGED 0x%08X %u %u\n", e.first, e.second.changed, e.second.windows);
            for (unsigned r = 0; r < 2; ++r)
                for (const auto& e : g_watch_counts[r])
                    std::fprintf(wf, "WATCH 0x%08X %s %s %u %s\n", e.first.word, r == 0 ? "game" : "draw",
                                 e.first.store ? "store" : "load", e.second, resolve_symbol(e.first.site).c_str());
            std::fclose(wf);
        }
    }
    std::fprintf(stderr, "page census: %s written\n", g_path.c_str());
    delete g_census;
    g_census = nullptr;
}

}  // namespace native
