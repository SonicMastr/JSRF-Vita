#pragma once
// M17 native GXM renderer: the frame walk (spec M17-D4; plan Task 6).
//
// A FrameList records its commands as a flat sequence, and the i-th command of a kind uses the i-th record of that
// kind (rhi.h, "FrameList"). walk_frame is the one place that pairs them up: it calls a visitor for every command in
// order, with its record, keeping one counter per kind. Every later planner and the execution core are visitors, so
// none of them can mis-pair a record.
//
// The frame must have passed rhi::validate: the walk indexes the record vectors without checking, so a malformed
// frame is undefined here.
#include <cstddef>
#include <cstdint>

#include <rhi/rhi.h>

namespace rhi::gxm::m17 {

// One counter per record kind, and the number of commands walked. After a complete walk each equals its vector's size.
struct FrameCursor {
    size_t commands = 0;
    size_t passes = 0;
    size_t clears = 0;
    size_t draws = 0;
    size_t creates = 0;
    size_t updates = 0;
    size_t destroys = 0;
};

// What begin_pass receives: the pass's position among the frame's passes, the target it draws to, and the clear it
// begins with (the ClearOp of FrameList::begin_pass; M17-D4a widens it with first_use_clear).
struct PassBegin {
    size_t index;
    Target target;
    const ClearOp& clear;
};

// True when `cursor` counted every record the frame holds (the walk ran to the end).
bool cursor_consumed_frame(const FrameList& frame, const FrameCursor& cursor);

// Calls, in command order, on `visitor`:
//   begin_frame(uint64_t frame_number)      BeginFrame
//   begin_pass(const PassBegin&)            BeginPass
//   clear(const ClearOp&)                   Clear, inside a pass
//   draw(const DrawCall&)                   Draw, inside a pass
//   end_pass()                              EndPass
//   present()                               Present
//   create_texture(const TextureCreate&)    CreateTexture
//   update_texture(const TextureUpdate&)    UpdateTexture
//   destroy_texture(TextureId)              DestroyTexture
// and returns the cursor after the last command. The visitor may be any type with those members.
template <class Visitor>
FrameCursor walk_frame(const FrameList& frame, Visitor& visitor) {
    FrameCursor cursor;
    for (const Command command : frame.commands()) {
        ++cursor.commands;
        switch (command) {
            case Command::BeginFrame:
                visitor.begin_frame(frame.frame_number());
                break;
            case Command::BeginPass: {
                const size_t index = cursor.passes++;
                const PassBegin pass{index, frame.pass_target(index), frame.pass_clear(index)};
                visitor.begin_pass(pass);
                break;
            }
            case Command::EndPass:
                visitor.end_pass();
                break;
            case Command::Present:
                visitor.present();
                break;
            case Command::CreateTexture:
                visitor.create_texture(frame.texture_creates()[cursor.creates++]);
                break;
            case Command::UpdateTexture:
                visitor.update_texture(frame.texture_updates()[cursor.updates++]);
                break;
            case Command::DestroyTexture:
                visitor.destroy_texture(frame.texture_destroys()[cursor.destroys++]);
                break;
            case Command::Clear:
                visitor.clear(frame.clears()[cursor.clears++]);
                break;
            case Command::Draw:
                visitor.draw(frame.draws()[cursor.draws++]);
                break;
        }
    }
    return cursor;
}

}  // namespace rhi::gxm::m17
