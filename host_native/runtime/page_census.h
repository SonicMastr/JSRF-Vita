#pragma once
// Spec M19-D6's page census: which guest memory the game's draw (job N, the turn's tail) and the update that runs
// beside it (the update of tick N+1) share. A diagnostic, off by default (--overlap-page-census <file>), and a build
// that reports loads (CMake option JSRF_RECOMP_TRACK_LOADS, which also needs JSRF_RECOMP_TRACK_WRITES).
//
// A "window" is one draw job together with the update that overlaps it: it opens when the game thread posts the job and
// closes when the next one is posted (--draw-thread serial) or when the job is joined (--draw-thread overlap). The
// serial window holds exactly the accesses overlap would run concurrently, in a fixed order, so serial is the census of
// record and overlap its cross-check. Inside a window each 64-byte line (a cache line, 64 to a page) gets the bits "the
// game thread (the update) wrote / read it" and "the draw thread wrote / read it". At the window's end each touched
// line is classed from the two sets of bits:
//
//   snapshot  the update wrote it, the draw read it and did not write it: a copy taken at the post gives the draw the
//             state at the hand-off, and the update's writes need not reach it.
//   reverse   the draw wrote it and the update read it (and did not write it): the update needs the draw's result while
//             the draw is still running. A true dependency (an ordering problem, not a copy).
//   scratch   both wrote it and neither thread's first access to it in the window was a read: each thread used it as
//             a temporary of its own (the matrix stack, a transform buffer); a private copy each, no merge. (Called
//             "blind" in the code: the enum keeps the name.)
//   mixed     both wrote it and some thread's first access was a read (a read-modify-write both threads do, a counter,
//             a list head), or a value one thread consumes after the other wrote it: a true dependency.
// A dword is classed on its own, so two threads using different words of one 64-byte line are only false sharing.
//
// What the census cannot see: only accesses through game::recomp's load and store functions reach the hooks (the
// translated code); the native hot paths, the decompiled functions that run in place of translations, the D3D front and
// every other xmem::host caller are invisible to it. Page and line numbers are guest addresses.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace native::census {

enum class Role : uint8_t { Other = 0, Game = 1, Draw = 2 };
enum Bit : uint8_t { kWrite = 1, kRead = 2 };
// A line's class in one window (and the order of a page's: the worst of its lines).
enum class LineClass : uint8_t { None = 0, Snapshot = 1, Blind = 2, Reverse = 3, Mixed = 4 };

constexpr uint32_t kLineShift = 6;   // 64-byte lines
constexpr uint32_t kPageShift = 12;
constexpr uint32_t kLinesPerPage = 1u << (kPageShift - kLineShift);

// A line's counters: bytes accessed over all windows, by who and how, the same for the open window (cleared at its
// end), and the number of windows the line was in each class.
enum Field : unsigned { kGameWrite = 0, kGameRead = 1, kDrawWrite = 2, kDrawRead = 3 };
struct Line {
    uint32_t cum[4] = {};
    uint32_t win[4] = {};
    uint16_t windows[4] = {};   // windows the line was in each class (its worst dword), snapshot, blind, reverse, mixed
    uint16_t words[4] = {};     // the dwords that were ever in each class, one bit each (bit 0 = the first dword)
};

struct Totals {
    uint64_t windows = 0;
    // Events (accesses reported) and bytes inside windows, by role: [0] the game thread, [1] the draw thread.
    uint64_t stores[2] = {}, loads[2] = {}, store_bytes[2] = {}, load_bytes[2] = {};
    uint64_t other_events = 0;   // accesses by other threads inside windows (not classed)
    uint64_t out_of_range = 0;   // accesses at or above the limit
    // Sums over the windows (divide by `windows`).
    uint64_t pages_written[2] = {};     // distinct pages with a store, [game, draw]
    uint64_t lines_written[2] = {};     // distinct lines with a store
    uint64_t pages_both_written = 0;    // pages with a store by both threads
    uint64_t pages_by_worst[5] = {};    // shared pages, by the worst class of their lines
    uint64_t lines_by_class[5] = {};    // lines, by the worst class of their dwords
    uint64_t dwords_by_class[5] = {};   // 4-byte words, each classed on its own
    // The same, by region (region_of): 0 everything else, 1 the game thread's guest stack, 2 the matrix stack that overlap
    // already gives each thread its own copy of (game/src/matrix: its globals and its matrices).
    uint64_t dwords_by_region[3][5] = {};
    uint64_t lines_false_shared = 0;    // lines both threads touched (one wrote) whose dwords never meet
    uint64_t snapshot_pages = 0;        // pages with at least one snapshot line
};

struct WriterKey {
    uint64_t writer;
    uint32_t page;
    bool operator==(const WriterKey& o) const { return writer == o.writer && page == o.page; }
};
struct WriterKeyHash {
    size_t operator()(const WriterKey& k) const {
        return size_t((k.writer * 0x9E3779B97F4A7C15ull) ^ (uint64_t(k.page) << 8));
    }
};

class PageCensus {
  public:
    // Guest addresses below `guest_limit` are counted; others only add to Totals::out_of_range.
    explicit PageCensus(uint32_t guest_limit = 0x0A001000);
    ~PageCensus();
    PageCensus(const PageCensus&) = delete;
    PageCensus& operator=(const PageCensus&) = delete;

    // Opens a window (closing an open one first). Game thread, with the draw thread idle.
    void begin_window();
    // Closes the open window and classes its lines. Game thread, with the draw thread idle.
    void end_window();
    bool open() const { return open_.load(std::memory_order_relaxed); }

    // One access by `role` inside the window. `writer` is the host return address of a store's hook (0: unknown). The
    // game thread and the draw thread each call this for their own role only, so there is no lock.
    void access(Role role, bool store, uint32_t address, uint32_t size, uint64_t writer);
    void count_other() { other_events_.fetch_add(1, std::memory_order_relaxed); }

    const Totals& totals() const { return totals_; }
    const Line* line_at(uint32_t address) const;
    LineClass window_class_of(uint32_t address) const;   // the open window's class of a line (the tests)

    // The report: totals, then the pages by decreasing shared bytes (at most `max_pages`), each with its lines, the
    // memory at its top lines (data from the game: keep the file outside the repository) and its top writers.
    using Resolver = std::function<std::string(uint64_t)>;
    using Memory = std::function<const uint8_t*(uint32_t)>;
    void dump(std::FILE* out, size_t max_pages, const Resolver& resolve_writer, const Memory& memory) const;

  private:
    Line* line_for(uint32_t line_index);
    const Line* existing_line(uint32_t line_index) const;
    LineClass classify_line(uint32_t line_index, uint32_t game_bits, uint32_t draw_bits, uint64_t* dwords, uint64_t (*regions)[5], Line* line) const;   // reads game_first_read_[line_index] too
    static unsigned region_of(uint32_t address);
    // One dword: bit 0 wrote, bit 1 read, bit 2 the first access was a read.
    static LineClass classify(unsigned game_bits, unsigned draw_bits);

    uint32_t pages_ = 0;
    uint32_t lines_ = 0;
    std::unique_ptr<std::atomic<Line*>[]> page_lines_;   // per page, made at its first access (by either thread)
    std::vector<uint32_t> game_bits_, draw_bits_;       // per line, this window: bits 0-15 the dwords written, 16-31 read
    std::vector<uint16_t> game_first_read_, draw_first_read_;   // per line: the dwords whose first access was a read
    std::vector<uint32_t> touched_[2];                  // lines with bits set this window: game, draw
    std::vector<uint32_t> page_stamp_;                  // per page: the window that last counted it
    std::vector<uint8_t> page_worst_;                   // per page, this window: the worst class so far
    std::vector<uint8_t> page_flags_;                   // per page, this window: 1 game stored, 2 draw stored, 4 snapshot
    std::vector<uint32_t> window_pages_;                // the pages touched this window
    std::unordered_map<WriterKey, uint32_t, WriterKeyHash> writers_[2];   // stores by (page, host return address)
    Totals totals_;
    std::atomic<bool> open_{false};
    uint32_t window_number_ = 0;
    std::atomic<uint64_t> other_events_{0};
    std::atomic<uint64_t> out_of_range_{0};
};

}  // namespace native::census

namespace native {

// Makes the census: the report goes to `path` at page_census_finish, and windows open for frames first..last of the
// game's counter. False, with `error`, when this build does not report loads. No hook is installed yet.
bool enable_page_census(const std::string& path, uint32_t first_frame, uint32_t last_frame, std::string& error);
bool page_census_enabled();
// Installs the hooks (game::recomp::g_write_hook and g_load_hook). The native hot paths and the overrides that run when
// a write observer is installed check for one when they install, so a serial census calls this before they do (their
// translations then run, and are seen), and an overlap census, which needs those hot paths, after.
void page_census_activate_hooks();
// On the game thread when it posts a job (serial: before it waits for it; overlap: before it posts). `frame` is the
// game's frame counter (game+0x87E4): the window opens only for frames inside the range.
void page_census_job_posted(uint32_t frame);
// On the game thread once the open job is joined (overlap): closes the window.
void page_census_job_joined();
// The calling thread is (or is no longer) the draw thread: overlap's draw thread once; serial's worker around each job.
void page_census_mark_draw_thread(bool draw);
// Writes the report and removes the hooks. At the exit.
void page_census_finish();

}  // namespace native
