#pragma once
// Whether the Z: cache is warm (spec M4b-D9, plan ruling R14; survey §8.4): a deterministic run is comparable only
// from a warm cache, because the first-run D: -> Z: copy is slow and QPC-checked (M4 survey §6 item 5).
#include <filesystem>

namespace host::lockstep {

// The file whose presence says the boot-time copy reached its end, relative to a cache partition folder. It is the
// last file the copy writes (survey §8.4, which overrules the plan's "Media/Stage/Stg00_.bin": that file appears 16 s
// before the copy ends). The marker proves the copy finished; a comparable run also needs a warm-up boot that reached
// the garage, so the on-demand copies (Media/Disp/SprNorm1.*) exist too.
constexpr const char* kWarmCacheMarker = "Media/Cache/JSRF_CACHE_COMPLETE.CMP";

// True when some <userdata>/cache/<n> (n = 3, 4, 5) holds kWarmCacheMarker (compared without regard to case, as FATX
// names are) and no file under <userdata>/cache ends in '~' (a copy the game had not finished renaming).
bool zcache_warm(const std::filesystem::path& userdata);

}  // namespace host::lockstep
