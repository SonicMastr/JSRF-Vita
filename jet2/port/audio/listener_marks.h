// A commit of the listener's settings marks every 3D sound as changed. Jet2's CommitAll walked every buffer of the
// game to mark it, about twice a frame, though only a playing one is worked out again then; the others keep the mark for
// their next Play (link_patches.py). Here a commit is only counted, with the bits it set, and each buffer takes what it
// has not seen when it is next worked out (Commit3d), so that CommitAll walks the playing 3D sounds alone.
#pragma once
#include <stdint.h>

namespace jet2audio {

struct ListenerMarks {
	static constexpr int BITS = 9;   // the parts of a source's calculation (host/sound.cpp's CALC_ flags)
	uint32_t commits = 0;            // the commits that changed something
	uint32_t last[BITS] = {};        // of each bit, the commit that set it last

	void commit(uint32_t mask) {
		if (!mask) return;
		commits++;
		for (int bit = 0; bit < BITS; bit++)
			if (mask & 1u << bit) last[bit] = commits;
	}
	// The bits set by the commits after `seen`, which moves up to now.
	uint32_t since(uint32_t & seen) const {
		if (seen == commits) return 0;
		uint32_t mask = 0;
		for (int bit = 0; bit < BITS; bit++)
			if (last[bit] > seen) mask |= 1u << bit;
		seen = commits;
		return mask;
	}
};

}  // namespace jet2audio
