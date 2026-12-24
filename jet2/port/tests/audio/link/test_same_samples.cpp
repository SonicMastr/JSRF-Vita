// The same calls through sound.cpp with link_patches.py and without it (run.sh builds it twice) give the same samples
// and the same values read back: every frame's output and every GetStatus and GetCurrentPosition goes to the file named,
// and run.sh compares the two. The calls are made between two frames of the mixer, as a call between two mix blocks is,
// drawn by a fixed seed over a set of voices of every kind: 2D and 3D, PCM and ADPCM, mono and stereo, looping and
// not, short enough to run out, with releases, new buffers and new sample data among them.
//
//   same_samples <out file> <frames> <spatial output: 0 stereo, 1 headphones, 3 7.1> <xboxdsp 0 or 1>
#include "calls.h"

#include <string>

int main(int argc, char ** argv) {
	if (argc != 5) {
		fprintf(stderr, "usage: same_samples <out> <frames> <output> <xboxdsp>\n");
		return 2;
	}
	s_out = fopen(argv[1], "wb");
	const int frames = atoi(argv[2]);
	const spatial::Output output = (spatial::Output)atoi(argv[3]);
	g_options.xboxDsp = atoi(argv[4]);
	spatial::Configure(output);
	const int channels = spatial::Channels(output);

	void * sound = nullptr;
	DirectSoundCreate(nullptr, &sound, nullptr);
	for (int i = 0; i < VOICES; i++) NewVoice(i);

	static float out[FRAME * spatial::MAX_CHANNELS];
	long heard = 0;
	for (int frame = 0; frame < frames; frame++) {
		for (unsigned n = Random(4); n; n--) Call();
		Frame(out);
		Record(out, sizeof(float) * FRAME * channels);
		for (int k = 0; k < FRAME * channels; k++)
			if (out[k] != 0.0f) {
				heard++;
				break;
			}
	}
	fclose(s_out);
	long calls = 0;
	for (long n : s_calls) calls += n;
	printf("%d frames, %ld calls, sound in %ld frames\n", frames, calls, heard);
	// a run in which little is heard would compare little
	return heard * 4 > frames ? 0 : 1;
}
