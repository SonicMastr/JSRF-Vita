// A call of the game that only sets or reads something does not wait for the mixer: with the mix lock held (the port's
// LockTaken, before the voices), a game thread makes each call in turn, and every one must return. Built against the
// patched sound.cpp; against the one without link_patches.py the first set call waits (the test's red).
#include "harness.h"

#include <atomic>
#include <thread>

int main() {
	void * sound = nullptr;
	DirectSoundCreate(nullptr, &sound, nullptr);
	Buffer * flat = MakeBuffer(false, 4096);
	Buffer * placed = MakeBuffer(true, 4096);
	Buffer * stopped = MakeBuffer(true, 4096);
	Fill(flat, 1);
	Fill(placed, 2);
	Fill(stopped, 3);
	IDirectSoundBuffer_Play(flat, 0, 0, 1);
	IDirectSoundBuffer_Play(placed, 0, 0, 1);
	static float out[FRAME * 8];
	Frame(out);

	const MixBinVolumePair pairs[2] = { { 0, -300 }, { 1, -600 } };
	const MixBins bins = { 2, pairs };
	const Buffer3DParameters all = { sizeof(Buffer3DParameters), { 1.0f, 0.0f, 3.0f }, {}, 360, 360, { 0, 0, 1 }, 0,
		1.0f, 100.0f, 0, 1.0f, 1.0f, 1.0f };
	const Listener3DParameters listener = { sizeof(Listener3DParameters), { 1, 0, 0 }, {}, { 0, 0, 1 }, { 0, 1, 0 },
		1.0f, 1.0f, 1.0f };
	const I3dl2Buffer i3dl2 = { -100, -200, 0, 0, 0.0f, 0, 0.0f, 0, 0.25f };
	DWORD status, play, write;
	struct Call {
		const char * name;
		std::function<void()> call;
	};
	const std::vector<Call> calls = {
		{ "SetVolume", [&] { IDirectSoundBuffer_SetVolume(flat, -500); } },
		{ "SetFrequency", [&] { IDirectSoundBuffer_SetFrequency(flat, 24000); } },
		{ "SetHeadroom", [&] { IDirectSoundBuffer_SetHeadroom(flat, 100); } },
		{ "SetMixBins", [&] { IDirectSoundBuffer_SetMixBins(flat, &bins); } },
		{ "SetLoopRegion", [&] { IDirectSoundBuffer_SetLoopRegion(flat, 0, 2000); } },
		{ "SetCurrentPosition", [&] { IDirectSoundBuffer_SetCurrentPosition(flat, 100); } },
		{ "GetStatus", [&] { IDirectSoundBuffer_GetStatus(flat, &status); } },
		{ "GetCurrentPosition", [&] { IDirectSoundBuffer_GetCurrentPosition(flat, &play, &write); } },
		{ "Stop", [&] { IDirectSoundBuffer_Stop(flat); } },
		{ "Play", [&] { IDirectSoundBuffer_Play(stopped, 0, 0, 1); } },
		{ "SetPosition", [&] { IDirectSoundBuffer_SetPosition(placed, 1.0f, 2.0f, 3.0f, 0); } },
		{ "SetVelocity", [&] { IDirectSoundBuffer_SetVelocity(placed, 0.0f, 0.0f, 1.0f, 0); } },
		{ "SetMode", [&] { IDirectSoundBuffer_SetMode(placed, 0, 0); } },
		{ "SetConeAngles", [&] { IDirectSoundBuffer_SetConeAngles(placed, 90, 180, 0); } },
		{ "SetMinDistance", [&] { IDirectSoundBuffer_SetMinDistance(placed, 2.0f, 0); } },
		{ "SetI3DL2Source", [&] { IDirectSoundBuffer_SetI3DL2Source(placed, &i3dl2, 0); } },
		{ "SetAllParameters", [&] { IDirectSoundBuffer_SetAllParameters(placed, &all, 1); } },
		{ "listener SetPosition", [&] { IDirectSound_SetPosition(nullptr, 1.0f, 0.0f, 0.0f, 1); } },
		{ "listener SetOrientation", [&] { IDirectSound_SetOrientation(nullptr, 0, 0, 1, 0, 1, 0, 1); } },
		{ "listener SetAllParameters", [&] { IDirectSound_SetAllParameters(nullptr, &listener, 1); } },
		{ "CommitDeferredSettings", [&] { IDirectSound_CommitDeferredSettings(nullptr); } },
	};

	std::atomic<size_t> done{0};
	std::thread game;
	g_onLockTaken = [&] {
		if (game.joinable()) return;
		game = std::thread([&] {
			for (size_t i = 0; i < calls.size(); i++) {
				calls[i].call();
				done.store(i + 1);
			}
		});
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		while (done.load() < calls.size() && std::chrono::steady_clock::now() < until) std::this_thread::yield();
		const size_t returned = done.load();
		if (returned < calls.size())
			printf("FAIL: %s waited for the mixer (%zu of %zu calls returned while it held its lock)\n",
				calls[returned].name, returned, calls.size());
		else
			printf("ok: %zu calls returned while the mixer held its lock\n", calls.size());
		fflush(stdout);
		if (returned < calls.size()) _Exit(1);
	};
	Frame(out);
	game.join();
	g_onLockTaken = nullptr;
	Frame(out);
	return 0;
}
