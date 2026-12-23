// A gpu::Device that draws nothing and records what reached it. It makes real objects, as the renderers do, and gives a
// released object's memory to the next create of its kind, as an allocator may.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "gpu.h"

// gpu.h only declares these; every renderer defines them for itself, so the test does too.
namespace gpu {
struct Texture {
    int unused;
};
struct Shader {
    int unused;
};
struct Geometry {
    int unused;
};
}  // namespace gpu

// A call and its arguments as one line, so that a test can compare whole calls.
__attribute__((format(printf, 1, 2))) inline std::string call_text(const char* format, ...) {
    char text[256];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    return text;
}

// The objects of one kind: the last one released is the next one made.
template <typename T>
class Objects {
public:
    T* make() {
        if (released_.empty()) {
            made_.push_back(std::make_unique<T>());
            return made_.back().get();
        }
        T* reused = released_.back();
        released_.pop_back();
        return reused;
    }
    void release(T* object) {
        if (object) released_.push_back(object);
    }

private:
    std::vector<std::unique_ptr<T>> made_;
    std::vector<T*> released_;
};

class FakeDevice : public gpu::Device {
public:
    std::vector<std::string> calls;
    bool fail_next_create = false;
    bool* deleted = nullptr;  // set by the destructor, when the test asks to know
    gpu::Texture* last_texture = nullptr;
    gpu::Shader* last_shader = nullptr;
    gpu::Geometry* last_geometry = nullptr;

    ~FakeDevice() override {
        if (deleted) *deleted = true;
    }

    const char* Name() override {
        calls.push_back("Name");
        return "fake";
    }
    gpu::Texture* CreateTexture(const gpu::TextureDesc& desc, const gpu::SubData* initial) override {
        calls.push_back(call_text("CreateTexture %ux%u initial %p", desc.width, desc.height, initial));
        return last_texture = fails() ? nullptr : textures_.make();
    }
    void Release(gpu::Texture* texture) override {
        calls.push_back(call_text("Release texture %p", texture));
        textures_.release(texture);
    }
    void ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override {
        calls.push_back(call_text("ClearColour %p %g %g %g %g rects %p count %u", target, rgba[0], rgba[1], rgba[2],
                                  rgba[3], rects, count));
    }
    void ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override {
        calls.push_back(call_text("ClearDepth %p %d %d %g %u", target, depth, stencil, z, s));
    }
    void Copy(gpu::Texture* to, gpu::Texture* from) override { calls.push_back(call_text("Copy %p %p", to, from)); }
    bool Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override {
        calls.push_back(call_text("Read %p", texture));
        pixels = {1, 2, 3, 4};
        width = 1;
        height = 1;
        return true;
    }
    gpu::Shader* CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) override {
        calls.push_back(call_text("CreateShader %d %s %u", stage, source.c_str(), attributes));
        return last_shader = fails() ? nullptr : shaders_.make();
    }
    bool ShaderCached(gpu::Stage stage, const std::string& source) override {
        calls.push_back(call_text("ShaderCached %d %s", stage, source.c_str()));
        return true;
    }
    gpu::Geometry* CreateGeometry(const float* vertices, UINT stride, UINT vertexCount, const uint32_t* indices,
                                  UINT indexCount) override {
        calls.push_back(call_text("CreateGeometry %p %u %u %p %u", vertices, stride, vertexCount, indices, indexCount));
        return last_geometry = fails() ? nullptr : geometries_.make();
    }
    void Release(gpu::Geometry* geometry) override {
        calls.push_back(call_text("Release geometry %p", geometry));
        geometries_.release(geometry);
    }
    void Submit(const gpu::Draw& draw) override { calls.push_back(call_text("Submit %p", &draw)); }
    UINT Samples(UINT wanted) override {
        calls.push_back(call_text("Samples %u", wanted));
        return 4;
    }
    bool SetHdr(bool on) override {
        calls.push_back(call_text("SetHdr %d", on));
        return true;
    }
    void SetHdrMetadata(float maxNits, float maxAverageNits) override {
        calls.push_back(call_text("SetHdrMetadata %g %g", maxNits, maxAverageNits));
    }
    void EndFrame(gpu::Texture* back, UINT width, UINT height) override {
        calls.push_back(call_text("EndFrame %p %u %u", back, width, height));
    }
    void Present() override { calls.push_back("Present"); }
    void SetVSync(bool on) override { calls.push_back(call_text("SetVSync %d", on)); }
    void Resize(UINT width, UINT height) override { calls.push_back(call_text("Resize %u %u", width, height)); }

private:
    bool fails() {
        const bool fail = fail_next_create;
        fail_next_create = false;
        return fail;
    }

    Objects<gpu::Texture> textures_;
    Objects<gpu::Shader> shaders_;
    Objects<gpu::Geometry> geometries_;
};
