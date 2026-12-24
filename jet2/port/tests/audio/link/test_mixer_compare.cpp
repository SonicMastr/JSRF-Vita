// The mixer with the port's faster ways (audio/mixer_patches.py) against the mixer without them: run.sh builds this
// with both and holds the two runs together (compare_mixers.py). The same calls over a set of voices of every kind, one
// output frame after another, write every output sample to one file and every voice's play position and status after
// every frame to another: the second must be the same byte for byte, the first within -90 dB.
//
//   mixer_compare <samples> <positions> <frames> <voice, -1 for all, -2 for all of them loud> <spatial output> <xboxdsp>
//       <switches>
//
// Loud: every voice at full volume, the 2D ones into the front pair four times over, so that the limiter turns the sum down now and then and lets it back up.
//
// switches, of the build with the faster ways (-DMIXER_SWITCHES): on, off (every one of them off) or turn (they all
// turn every few frames, so that a voice's state goes back and forth between the two ways).
#include "harness.h"

#include <string>

#ifdef MIXER_SWITCHES
#include "../../../audio/mixer_switches.h"
#endif

namespace {

unsigned s_random = 2463534242u;
unsigned Random(unsigned n) {
	s_random ^= s_random << 13;
	s_random ^= s_random >> 17;
	s_random ^= s_random << 5;
	return s_random % n;
}
float Between(float low, float high) { return low + (high - low) * (float)Random(1001) / 1000.0f; }

enum Kind {
	TONE, STEREO_STREAM, ADPCM_3D, ADPCM_ENDS, BYTES_LOOP, BYTES_STEREO, TINY_LOOP, FAST, CHANGING, OCCLUDED, UNHEARD_3D,
	UNHEARD_2D, ADPCM_STEREO_LOOP, KINDS
};

struct Voice {
	Buffer * buffer = nullptr;
	DWORD frames = 0, frameBytes = 0;
	bool adpcm = false, threeD = false, loops = true;
};
Voice s_voices[KINDS];

// A voice of its own sound: a triangle of its own period with a little noise, or noise for the ADPCM ones.
Voice Make(int kind, bool threeD, WORD tag, WORD channels, WORD bits, DWORD rate, DWORD frames) {
	WAVEFORMATEX format = {};
	format.wFormatTag = tag;
	format.nChannels = channels;
	format.nSamplesPerSec = rate;
	format.wBitsPerSample = tag == XBOX_ADPCM ? 4 : bits;
	BufferDesc desc = {};
	desc.size = sizeof desc;
	desc.flags = threeD ? CTRL3D : 0;
	desc.bytes = tag == XBOX_ADPCM ? (frames / 64) * 36 * channels : frames * channels * bits / 8;
	desc.format = &format;
	Voice v;
	IDirectSound_CreateSoundBuffer(nullptr, &desc, &v.buffer, nullptr);
	v.frames = frames;
	v.frameBytes = tag == XBOX_ADPCM ? 0 : channels * bits / 8;
	v.adpcm = tag == XBOX_ADPCM;
	v.threeD = threeD;
	void * first = nullptr;
	DWORD bytes = 0;
	IDirectSoundBuffer_Lock(v.buffer, 0, 0, &first, &bytes, nullptr, nullptr, 2);
	BYTE * data = (BYTE *)first;
	const unsigned period = 37 + 13 * (unsigned)kind;
	for (DWORD i = 0; i < bytes; i++) {
		if (v.adpcm) {
			data[i] = (BYTE)Random(256);
			if (i % (36 * channels) < 4u * channels && i % 4 >= 2) data[i] = (BYTE)Random(30);   // a modest step
		} else if (bits == 8) {
			const unsigned at = (i / channels + 5 * (i % channels)) % period;
			data[i] = (BYTE)(128 + (int)(at < period / 2 ? at : period - at) * 160 / (int)period - 40 + (int)Random(3));
		} else if (i % 2 == 0) {
			const unsigned at = (i / 2 / channels + 11 * (i / 2 % channels)) % period;
			const SHORT s = (SHORT)((int)(at < period / 2 ? at : period - at) * 24000 / (int)period - 6000 + (int)Random(400));
			memcpy(data + i, &s, 2);
		}
	}
	IDirectSoundBuffer_Unlock(v.buffer, first, bytes, nullptr, 0);
	IDirectSoundBuffer_SetVolume(v.buffer, -600);
	return v;
}

void Occlude(Buffer * b, LONG amount) {
	const I3dl2Buffer source = { 0, -amount, 0, -amount / 2, 0.0f, -amount, 0.5f, -amount, 0.25f };
	IDirectSoundBuffer_SetI3DL2Source(b, &source, 0);
}

bool s_loud;

void NewVoice(int kind) {
	Voice & v = s_voices[kind];
	switch (kind) {
	case TONE: v = Make(kind, false, 1, 1, 16, 22050, 3000); break;
	case STEREO_STREAM: v = Make(kind, false, 1, 2, 16, 44100, 5000); break;
	case ADPCM_3D: v = Make(kind, true, XBOX_ADPCM, 1, 4, 22050, 64 * 40); break;
	case ADPCM_ENDS: v = Make(kind, false, XBOX_ADPCM, 2, 4, 32000, 64 * 12), v.loops = false; break;
	case BYTES_LOOP: v = Make(kind, false, 1, 1, 8, 11025, 900); break;
	case BYTES_STEREO: v = Make(kind, false, 1, 2, 8, 48000, 700), v.loops = false; break;
	case TINY_LOOP: v = Make(kind, false, 1, 1, 16, 48000, 400); break;
	case FAST: v = Make(kind, false, 1, 1, 16, 48000, 4000); break;
	case CHANGING: v = Make(kind, false, 1, 1, 16, 22050, 2500); break;
	case OCCLUDED: v = Make(kind, true, 1, 1, 16, 22050, 2000); break;
	case UNHEARD_3D: v = Make(kind, true, 1, 1, 16, 32000, 1500), v.loops = false; break;
	case UNHEARD_2D: v = Make(kind, false, XBOX_ADPCM, 1, 4, 44100, 64 * 30); break;
	default: v = Make(kind, false, XBOX_ADPCM, 2, 4, 44100, 64 * 9); break;
	}
	Buffer * b = v.buffer;
	if (kind == OCCLUDED) Occlude(b, 2400);
	if (v.threeD) IDirectSoundBuffer_SetPosition(b, Between(-6, 6), Between(-2, 2), Between(-6, 6), 0);
	// a loop of a few frames: passed several times in one block
	if (kind == TINY_LOOP) IDirectSoundBuffer_SetLoopRegion(b, 100 * 2, 7 * 2);
	if (kind == TONE) IDirectSoundBuffer_SetLoopRegion(b, 500 * 2, 1001 * 2);
	if (kind == ADPCM_STEREO_LOOP) IDirectSoundBuffer_SetLoopRegion(b, 2 * 72, 72);
	if (kind == FAST) IDirectSoundBuffer_SetFrequency(b, 150000);
	if (s_loud) {
		IDirectSoundBuffer_SetVolume(b, 0);
		// the front pair four times over, so that the sum passes full scale
		const MixBinVolumePair pairs[8] = { { 0, 0 }, { 1, 0 }, { 0, 0 }, { 1, 0 }, { 0, 0 }, { 1, 0 }, { 0, 0 }, { 1, 0 } };
		const MixBins bins = { 8, pairs };
		if (!v.threeD) IDirectSoundBuffer_SetMixBins(b, &bins);
	}
	IDirectSoundBuffer_Play(b, 0, 0, v.loops ? 1 : 0);
}

// One of the game's calls on a voice, at random.
void Call(int kind, long frame) {
	Voice & v = s_voices[kind];
	Buffer * b = v.buffer;
	switch (Random(12)) {
	case 0: IDirectSoundBuffer_Play(b, 0, 0, v.loops ? 1 : 0); break;
	case 1: if (Random(4) == 0) IDirectSoundBuffer_Stop(b); break;
	case 2: IDirectSoundBuffer_SetVolume(b, s_loud ? 0 : -(LONG)Random(2000)); break;
	case 3:
		IDirectSoundBuffer_SetCurrentPosition(b,
			v.adpcm ? Random(v.frames / 64) * 36 : Random(v.frames) * v.frameBytes);
		break;
	case 4:
		if (kind == FAST) IDirectSoundBuffer_SetFrequency(b, 100000 + Random(90000));
		else if (kind != CHANGING) IDirectSoundBuffer_SetFrequency(b, Random(4) ? 6000 + Random(60000) : 0);
		break;
	case 5:
		if (kind == TINY_LOOP) IDirectSoundBuffer_SetLoopRegion(b, Random(150) * 2, (1 + Random(30)) * 2);
		else if (!v.adpcm && v.loops && Random(3) == 0)
			IDirectSoundBuffer_SetLoopRegion(b, Random(v.frames / 2) * v.frameBytes, (50 + Random(v.frames / 2)) * v.frameBytes);
		break;
	case 6:
		if (v.threeD) IDirectSoundBuffer_SetPosition(b, Between(-9, 9), Between(-3, 3), Between(-9, 9), Random(2));
		break;
	case 7:
		if (kind == OCCLUDED) Occlude(b, (LONG)Random(5) * 900);
		break;
	case 8: IDirectSound_CommitDeferredSettings(nullptr); break;
	case 9: {
		const MixBinVolumePair pairs[3] = { { 0, -(LONG)Random(600) }, { 1, -(LONG)Random(600) }, { Random(6), -900 } };
		const MixBins bins = { 2 + Random(2), pairs };
		if (!s_loud && !v.threeD && frame % 3 == 0) IDirectSoundBuffer_SetMixBins(b, Random(4) ? &bins : nullptr);
		break;
	}
	default: break;
	}
}

}  // namespace

int main(int argc, char ** argv) {
	if (argc != 8) {
		fprintf(stderr, "usage: mixer_compare <samples> <positions> <frames> <voice> <output> <xboxdsp> <on|off|turn>\n");
		return 2;
	}
	FILE * samples = fopen(argv[1], "wb"), * positions = fopen(argv[2], "wb");
	const long frames = atol(argv[3]);
	const int voice = atoi(argv[4]), only = voice < 0 ? -1 : voice;
	s_loud = voice == -2;
	const spatial::Output output = (spatial::Output)atoi(argv[5]);
	g_options.xboxDsp = atoi(argv[6]);
	const std::string switches = argv[7];
#ifdef MIXER_SWITCHES
	const char * const names = "JET2_M33_MIX_VOICE,JET2_M33_MIX_BUS,JET2_M33_MIX_WALK,JET2_M33_MIX_DIRECT";
	if (switches == "off")
		for (const char * name : { "JET2_M33_MIX_VOICE", "JET2_M33_MIX_BUS", "JET2_M33_MIX_WALK", "JET2_M33_MIX_DIRECT" })
			setenv(name, "0", 1);
	if (switches == "turn") setenv("JET2_AB", names, 1), setenv("JET2_AB_SECONDS", "1", 1);
	jet2::ab::start([](const char *) {});
#endif
	spatial::Configure(output);
	const int channels = spatial::Channels(output);

	void * sound = nullptr;
	DirectSoundCreate(nullptr, &sound, nullptr);
	for (int kind = 0; kind < KINDS; kind++) {
		NewVoice(kind);
		// every voice is made, so that all runs draw the same numbers; those not asked for are stopped
		if (only >= 0 && kind != only) IDirectSoundBuffer_Stop(s_voices[kind].buffer);
	}
	if (only >= 0) s_statsOn = true;   // the other way through the limiter as well

	static float out[FRAME * spatial::MAX_CHANNELS];
	long heard = 0, limited = 0;
	for (long frame = 0; frame < frames; frame++) {
#ifdef MIXER_SWITCHES
		jet2::ab::frame_end((uint64_t)(frame + 1) * 150000);   // a turn every seven frames
#endif
		if (Random(3) == 0) {
			const int kind = only >= 0 ? only : (int)Random(KINDS);
			Call(kind, frame);
		}
		// a voice whose step changes with every block
		if (only < 0 || only == CHANGING) IDirectSoundBuffer_SetFrequency(s_voices[CHANGING].buffer, 8000 + Random(180000));
		// voices that fall silent and come back, with their positions and filters going on
		for (int kind : { (int)UNHEARD_3D, (int)UNHEARD_2D }) {
			if (only >= 0 && kind != only) continue;
			if (frame % 97 == 0) IDirectSoundBuffer_SetVolume(s_voices[kind].buffer, -10000);
			if (frame % 97 == 60) IDirectSoundBuffer_SetVolume(s_voices[kind].buffer, -300);
			if (frame % 131 == 0) {
				IDirectSoundBuffer_Play(s_voices[kind].buffer, 0, 0, s_voices[kind].loops ? 1 : 0);
				if (s_voices[kind].threeD) Occlude(s_voices[kind].buffer, Random(2) ? 0 : 1500);
			}
		}
		// one released and made again now and then
		if (only < 0 && frame % 501 == 500) {
			const int kind = (int)Random(KINDS);
			IDirectSoundBuffer_Release(s_voices[kind].buffer);
			NewVoice(kind);
		}
		Frame(out);
		fwrite(out, sizeof(float), (size_t)FRAME * channels, samples);
		for (const Voice & v : s_voices) {
			DWORD read[3] = {};
			IDirectSoundBuffer_GetStatus(v.buffer, &read[0]);
			IDirectSoundBuffer_GetCurrentPosition(v.buffer, &read[1], &read[2]);
			fwrite(read, sizeof read[0], 3, positions);
		}
		for (int k = 0; k < FRAME * channels; k++)
			if (out[k] != 0.0f) {
				heard++;
				break;
			}
		for (int k = 0; k < FRAME * channels; k++)
			if (out[k] > 0.9f || out[k] < -0.9f) {
				limited++;
				break;
			}
	}
	fclose(samples);
	fclose(positions);
	if (heard * 4 < frames) {
		fprintf(stderr, "sound in only %ld of %ld frames\n", heard, frames);
		return 1;
	}
	if (s_loud && (limited == 0 || limited * 2 > frames)) {
		fprintf(stderr, "the loud run is near full scale in %ld of %ld frames\n", limited, frames);
		return 1;
	}
	return 0;
}
