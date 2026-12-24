// The buffers the mixer has something to do with, so that it does not look at all of them for every mix block.
//
// The game keeps hundreds of sound buffers, each some 7 KB of its own memory, and Jet2's mixer walked all of them every
// 2/3 ms to find the dozen that play: a cache line of each, most of them from the second level cache or further. A
// buffer can only come to need a look through an order (voice_link.h's WriteOrder), and the list itself or a buffer's
// samples change only with the mix lock held; each of these counts in g_voicesChanged. While the count stands still, the
// voices that need a look are among those that needed one at the last full walk, in the same order.
#pragma once
#include <stdint.h>

#include <vector>

#include "voice_link.h"

namespace jet2audio {

template <class Buffer>
class AwakeVoices {
public:
	// The buffers to look at, in the order of `all`: those Due at the last change. The mix lock held.
	const std::vector<Buffer *> & of(const std::vector<Buffer *> & all) {
		// Read before the walk: a change made during it walks again the next time.
		const uint32_t changed = g_voicesChanged.load(std::memory_order_acquire);
		if (!built_ || changed != seen_) {
			voices_.clear();
			for (Buffer * b : all)
				if (Due(*b)) voices_.push_back(b);
			seen_ = changed;
			built_ = true;
		}
		return voices_;
	}

private:
	std::vector<Buffer *> voices_;
	uint32_t seen_ = 0;
	bool built_ = false;
};

}  // namespace jet2audio
