// The recording fake of gxm_calls.h: every libgxm call becomes one line of a log, with pointers printed as
// "<region>+<offset>" (the tests and the fake memory name the regions) and surfaces and textures as c1, d1, t1 in the
// order they were initialised.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gxm_calls.h"

namespace fake_gxm {

// Forgets the log, the regions and the numbering. Call at the start of every test.
void reset();

std::vector<std::string>& log();
// The log's lines that start with `prefix` ("draw ", "begin_scene ").
std::vector<std::string> lines(const std::string& prefix);
// The log as one string, a line a call, for a failing test's message.
std::string text();
void clear_log();
// Moves the clock the sink reads (calls::now_us) on by `us`.
void advance_time(uint64_t us);

void name_region(const void* base, size_t bytes, const std::string& name);
std::string where(const void* pointer);

// The scenes a frame the render target of this size was made for; 0: there is none.
uint32_t target_scenes(uint32_t width, uint32_t height, bool multisampled = false);
// The sizes of render target that can exist at once, as the real cache has a limit; none until this is called.
void set_target_limit(size_t sizes);

// The notification words the GPU "wrote": notification_wait() completes a frame by writing its value.
void set_gpu_done(volatile uint32_t* word, uint32_t value);

jet2::gxm::GxmContext* context();
jet2::gxm::SyncObject* sync_object(int index);

}  // namespace fake_gxm
