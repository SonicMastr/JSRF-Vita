// A gpu::Device (host/gpu.h) that draws nothing and counts everything, to measure what the game asks of the renderer
// before there is one. Once a second the log gets a line of per-frame averages and a histogram of draws per frame.
//
// No shader is compiled (the Vita has no HLSL compiler): CreateShader hands out empty objects and ShaderCached says
// yes, so that host/device.cpp:2421 makes them at once on the game thread and drops no draw while one is pending.
//
// The interface has no call that changes a texture: the host makes a new one (host/textures.cpp), so "textures created"
// and their bytes are the uploads.
#include <windows.h>

#include <psp2/kernel/processmgr.h>

#include <stdint.h>
#include <stdio.h>

#include <algorithm>
#include <atomic>

#include "display.h"
#include "gpu.h"
#include "host.h"

namespace gpu {

struct Texture {
	TextureDesc desc;
};
struct Shader {};
struct Geometry {
	UINT vertexCount, indexCount;
};

namespace {

constexpr unsigned BUCKET = 100;    // draws per frame in one bar of the histogram
constexpr unsigned BUCKETS = 21;    // the last is 2000 and over

struct Counts {
	uint64_t frames, draws, vertices, indices;
	uint64_t textures, textureBytes, geometries, targets, clears, copies, reads;
	uint32_t histogram[BUCKETS];
};

// The bytes of a texture's initial data: faces first, each with its levels (gpu.h SubData).
uint64_t InitialBytes(const TextureDesc & desc, const SubData * initial) {
	if (!initial) return 0;
	const UINT faces = desc.kind == KIND_CUBE ? 6 : 1;
	const UINT levels = desc.generateMips ? 1 : desc.levels;
	uint64_t bytes = 0;
	for (UINT face = 0; face < faces; face++)
		for (UINT level = 0; level < levels; level++)
			bytes += static_cast<uint64_t>(initial[face * levels + level].slicePitch) * std::max(1u, desc.depth >> level);
	return bytes;
}

class NullDevice final : public Device {
public:
	const char * Name() override { return "null (counts only)"; }

	Texture * CreateTexture(const TextureDesc & desc, const SubData * initial) override {
		if (desc.target) counts_.targets++;
		counts_.textures++;
		counts_.textureBytes += InitialBytes(desc, initial);
		return new Texture{ desc };
	}
	void Release(Texture * texture) override { delete texture; }
	void ClearColour(Texture *, const float[4], const RECT *, UINT) override { counts_.clears++; }
	void ClearDepth(Texture *, bool, bool, float, uint8_t) override { counts_.clears++; }
	void Copy(Texture *, Texture *) override { counts_.copies++; }
	// No picture: the callers skip their screenshot or capture (host/device.cpp:607/704/728/769).
	bool Read(Texture *, std::vector<uint8_t> &, UINT &, UINT &) override {
		counts_.reads++;
		return false;
	}
	Shader * CreateShader(Stage, const std::string &, uint16_t) override {
		shaders_++;
		return new Shader;
	}
	bool ShaderCached(Stage, const std::string &) override { return true; }
	Geometry * CreateGeometry(const float *, UINT, UINT vertexCount, const uint32_t *, UINT indexCount) override {
		counts_.geometries++;
		return new Geometry{ vertexCount, indexCount };
	}
	void Release(Geometry * geometry) override { delete geometry; }
	void Submit(const Draw & draw) override {
		frameDraws_++;
		counts_.draws++;
		counts_.vertices += draw.geometry ? draw.geometry->vertexCount : draw.vertexCount;
		counts_.indices += draw.geometry ? draw.geometry->indexCount : draw.indexCount;
	}
	UINT Samples(UINT) override { return 1; }
	void EndFrame(Texture *, UINT, UINT) override {}
	void Present() override {
		jet2_wait_vblank();
		counts_.frames++;
		counts_.histogram[std::min(frameDraws_ / BUCKET, BUCKETS - 1)]++;
		frameDraws_ = 0;
		const uint64_t now = sceKernelGetProcessTimeWide();
		if (now - since_ >= 1000000) Report(now);
	}
	void SetVSync(bool) override {}   // Present always waits: there is nothing to show early
	void Resize(UINT, UINT) override {}

private:
	void Report(uint64_t now) {
		const double frames = static_cast<double>(counts_.frames);
		const double seconds = static_cast<double>(now - since_) / 1e6;
		HostLog("null gpu: %.1f fps; per frame: %.1f draws, %.0f vertices, %.0f indices, %.2f textures (%.1f KB), "
		        "%.2f geometries, %.2f targets, %.1f clears, %.2f copies, %.2f reads; shaders so far %u",
		        frames / seconds, counts_.draws / frames, counts_.vertices / frames, counts_.indices / frames,
		        counts_.textures / frames, counts_.textureBytes / frames / 1024.0, counts_.geometries / frames,
		        counts_.targets / frames, counts_.clears / frames, counts_.copies / frames, counts_.reads / frames,
		        static_cast<unsigned>(shaders_.load()));
		char text[BUCKETS * 16];
		int at = 0;
		text[0] = 0;
		for (unsigned i = 0; i < BUCKETS; i++)
			if (counts_.histogram[i])
				at += snprintf(text + at, sizeof text - at, " %u%s:%u", i * BUCKET, i == BUCKETS - 1 ? "+" : "",
				               static_cast<unsigned>(counts_.histogram[i]));
		HostLog("null gpu: frames by draws (from:frames)%s", text);
		counts_ = {};
		since_ = now;
	}

	Counts counts_ = {};
	unsigned frameDraws_ = 0;
	std::atomic<uint32_t> shaders_{ 0 };   // the shader compile threads may create them (gpu.h)
	uint64_t since_ = sceKernelGetProcessTimeWide();
};

}  // namespace

// Stands where host/device.cpp makes its Vulkan device (edits.HOST_EDITS). There is no libgxm renderer yet.
Device * CreateGxm(SDL_Window *, UINT, UINT) { return new NullDevice; }

}  // namespace gpu
