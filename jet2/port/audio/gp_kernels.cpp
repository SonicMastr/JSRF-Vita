// Kernel lookup (gp_kernels.h). The kernels themselves are added in the next change.
#include "gp_kernels.h"

namespace jet2audio {

uint64_t BodyHash(const uint32_t * words, uint32_t length) {
	uint64_t h = 0xCBF29CE484222325ULL;
	for (uint32_t i = 0; i < length; i++) {
		for (int byte = 0; byte < 3; byte++) {
			h ^= (words[i] >> (8 * byte)) & 0xFF;
			h *= 0x100000001B3ULL;
		}
	}
	return h;
}

const Kernel * FindKernel(const uint32_t *, uint32_t, uint32_t) { return nullptr; }

}  // namespace jet2audio
