#pragma once
// The frame arenas the GXM device fixtures record into (spec M17-D5a), so that the product renderer draws their frames
// the way it draws the game's.
//
// On the Vita every recording of the game's FrameQueue records into an 8 MiB uncached memblock the host lent it
// (host_native/vita/frame_arenas.cpp; FrameReservation::blocks), and the gxm renderer, which mapped the blocks when it
// created its device (GpuOptions::frame_arenas), draws the vertex and index runs where they are. Only a frame whose runs
// are not in a mapped block has them copied into the 2 MiB frame slots, and a frame whose runs do not fit two slots
// fails (M17-D5). The fixtures' frames are built on the heap by portable checks that the key collector runs too, so
// without this the renderer would copy every one of them into the slots, and the heavy streaming frame would not fit.
//
// ArenaRecordings is the device app's stand-in for the game's queue: it records each frame the checks built again into
// a recording bound to one of the blocks, at the same arena offsets, and runs that recording. The renderer then reads it
// after execute() returns, until its arena fence passes (M17-D5a item 4: the vertex notification of the frame's last
// scene); host_common/render_loop.cpp parks a recording until then, and the game thread then records the next frame over
// it. ArenaRecordings does both at once: it waits for the fence right after execute() and overwrites the bytes the frame
// used, while the GPU may still be shading the frame. A fence that passed before the GPU had read the runs would show
// in the next pixel the checks read.
#include <rhi/rhi.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gxm_smoke {

// Records `source` again into `recording`, which holds nothing and is bound to a frame arena (FrameList::bind_block): the
// whole arena in one append, which lands at offset 0 of the empty block, so every range of the frame's draws and texture
// updates names the same bytes in both; then each command in order with its record. A texture level the frame owns stays
// shared with it (it is immutable). False, with `err` naming both sizes, when `recording` is not bound or the arena is
// larger than its block: the recording would continue on the heap, and the renderer would copy its runs.
bool record_into_arena(const rhi::FrameList& source, rhi::FrameList& recording, std::string& err);

class ArenaRecordings {
public:
    // What a recording's used bytes are overwritten with once its fence passed: 0xA5A5A5A5 is about -2.9e-16 as a float,
    // so a position read after it collapses a triangle, and the pixel a check reads shows it.
    static constexpr uint8_t kPoison = 0xA5;

    // One recording per block, bound to it for the life of this object. The blocks must outlive it, and the renderer
    // must have mapped them (GpuOptions::frame_arenas) for its draws to read them in place.
    explicit ArenaRecordings(const std::vector<rhi::ArenaBlock>& blocks);

    bool empty() const { return recordings_.empty(); }

    // Records `frame` into the next block's recording (record_into_arena), runs it on `backend`, waits until the
    // backend's arena fence for it passed and overwrites the bytes it used with kPoison. The blocks take turns, so each
    // of them is drawn from. False with `err` set when the frame is refused, the arena is too small or the fence does
    // not pass; the recording is then left as it is, since the GPU may still read it.
    bool execute(rhi::Backend& backend, const rhi::FrameList& frame, std::string& err);

    // How often execute() waited for a fence (wait_arena_fence calls).
    uint64_t fence_waits() const { return fence_waits_; }

private:
    std::vector<rhi::FrameList> recordings_;
    size_t next_ = 0;
    uint64_t fence_waits_ = 0;
};

}  // namespace gxm_smoke
