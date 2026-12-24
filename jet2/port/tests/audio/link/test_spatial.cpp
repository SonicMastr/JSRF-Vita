// In place of Jet2's host/spatial.cpp for the order tests: a placed sound goes to the first channel as it is, and
// g_inVoice runs in the middle of that voice's mix (after its samples are made and its cursor has moved, before the
// mixer publishes them), where a call of the game may come in from another thread.
#include <functional>

#include "spatial.h"

std::function<void()> g_inVoice;

namespace spatial {
int Channels(Output) { return 2; }
const char * Name(Output) { return "test"; }
void Configure(Output) {}
Output Current() { return STEREO; }
void Render(Source &, const float * in, const float[3], float out[MAX_CHANNELS][FRAME]) {
	for (int i = 0; i < FRAME; i++) out[0][i] += in[i];
	if (g_inVoice) g_inVoice();
}
void Bed(const float[6][FRAME], float[MAX_CHANNELS][FRAME]) {}
}  // namespace spatial
