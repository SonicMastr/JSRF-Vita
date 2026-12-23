// Kernel lookup by the hash of a loop body (gp_kernels.h).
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

const Kernel * FindKernel(const uint32_t * p, uint32_t first, uint32_t last) {
	uint32_t length = last - first + 1;
	uint64_t hash = BodyHash(p + first, length);
	const Kernel * tables[] = { MIX_KERNELS, DELAY_KERNELS, FILTER_KERNELS };
	const uint32_t counts[] = { MIX_KERNEL_COUNT, DELAY_KERNEL_COUNT, FILTER_KERNEL_COUNT };
	for (int t = 0; t < 3; t++)
		for (uint32_t i = 0; i < counts[t]; i++)
			if (tables[t][i].hash == hash && tables[t][i].length == length) return &tables[t][i];
	return nullptr;
}

}  // namespace jet2audio
