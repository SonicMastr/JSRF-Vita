#pragma once
// --dump-frame <n> --dump-dir <folder> (spec M4b-D11): one frame's hashed regions as <region>.bin (each run's bytes as
// the hash saw them, the runs one after another) and map.txt:
//   # jsrf-lockstep-dump 1
//   # frame <n> tick <t>
//   <region> 0x<offset in the .bin> 0x<guest address> 0x<size>     one line per run
//   stack <thread id> 0x<low> 0x<high>                             one line per guest thread's OS stack
// The stack lines are informational: in deterministic mode guest code runs on arena stack blocks (spec M4b-D13), and the
// OS stack only holds the thread's start-up frames.
// tools/lockstep_diff.py compares two such folders. They hold game memory: the folder must be outside the repository.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "lockstep/regions.h"

namespace host::lockstep {

bool write_frame_dump(const std::filesystem::path& dir, uint64_t frame, uint32_t tick,
                      const std::vector<Region>& regions, const GuestBytes& memory,
                      const std::vector<xkrnl::StackRange>& stacks, std::string& err);

}  // namespace host::lockstep
