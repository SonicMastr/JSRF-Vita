#include <doctest/doctest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "collect_keys.h"
#include "fixture_suite.h"
#include "gxm/m17/program_keys.h"
#include "gxm_build_identity.h"
#include "gxm_identities.h"
#include "smoke_renderer.h"

// The key collector of the GXM device fixtures (spec M17-D15.3; plan Task 31): the PC half of the fixtures' bank.
// apps/gxm_smoke/collect_keys.h.
using namespace rhi::gxm::m17;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kLowering = identity::kFastVertexLowering;

// A fresh folder under the system temporary directory, removed with the object.
class TempFolder {
public:
    TempFolder() {
        static std::atomic<int> counter{0};
        path_ = fs::temp_directory_path() / ("jsrf_gxm_smoke_collect_test_" + std::to_string(counter++) + "_" +
                                              std::to_string(reinterpret_cast<uintptr_t>(this)));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempFolder() {
        std::error_code ignore;
        fs::remove_all(path_, ignore);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

std::string read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// Every file of `folder` by name, parsed; a file that is not an identity file fails the test.
std::map<std::string, host::IdentityFile> read_folder(const fs::path& folder) {
    std::map<std::string, host::IdentityFile> files;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const std::string name = entry.path().filename().string();
        CHECK_MESSAGE(entry.path().extension() == ".gxmkey", "stray file in the identity folder: " << name);
        host::IdentityFile parsed;
        std::string err;
        CHECK_MESSAGE(host::parse_identity_file(read_text(entry.path()), parsed, err), name << ": " << err);
        files[name] = parsed;
    }
    return files;
}

// The independent oracle: a backend that derives the keys of every draw the way the renderer does (renderer_vita.cpp
// execute(): validation, apply_uploads, derive each draw, apply_destroys) and checks that the folder holds each of them.
// It sees the very frames the collector saw because both run the same suite.
class KeyCheckingBackend final : public rhi::Backend {
public:
    explicit KeyCheckingBackend(const std::map<std::string, host::IdentityFile>& files)
        : null_(rhi::create_null_backend()), files_(files) {}

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        if (!null_->execute(frame, err)) return false;
        deriver_.apply_uploads(frame);
        for (const rhi::DrawCall& draw : frame.draws()) {
            const DrawKeys keys = deriver_.derive(frame, draw, false);
            expect(encode_key(keys.vertex), "vertex");
            if (keys.strict_fallback) expect(encode_key(*keys.strict_fallback), "strict vertex");
            expect(encode_key(keys.fragment), "fragment");
            ++draws;
        }
        deriver_.apply_destroys(frame);
        return true;
    }
    const char* name() const override { return "key-checking"; }

    uint64_t draws = 0;
    uint64_t missing = 0;

private:
    void expect(const std::vector<uint8_t>& bytes, const char* what) {
        if (files_.count(host::identity_file_name(bytes)) == 0) {
            ++missing;
            MESSAGE("the folder has no " << std::string(what) << " key " << key_hex(bytes).substr(0, 48) << "...");
        }
    }

    std::unique_ptr<rhi::NullBackend> null_;
    const std::map<std::string, host::IdentityFile>& files_;
    KeyDeriver deriver_;
};

// A Device-mode backend whose "GPU" draws nothing: every read-back is opaque black. Every check that compares a pixel with
// a colour must therefore fail, which proves that Collect mode's skipped comparisons are not skipped in Device mode.
class BlackScreenBackend final : public rhi::Backend {
public:
    BlackScreenBackend() : null_(rhi::create_null_backend()) {}
    bool execute(const rhi::FrameList& frame, std::string& err) override { return null_->execute(frame, err); }
    bool read_color_image(rhi::TextureId, rhi::ColorImage& image, std::string&) override {
        image.width = 640;
        image.height = 480;
        image.rgba.assign(size_t(640) * 480 * 4, 0);
        for (size_t at = 3; at < image.rgba.size(); at += 4) image.rgba[at] = 255;
        return true;
    }
    const char* name() const override { return "black-screen"; }

private:
    std::unique_ptr<rhi::NullBackend> null_;
};

}  // namespace

TEST_CASE("GXM smoke collector: the fixtures' frames yield identity files of every family they use") {
    TempFolder folder;
    host::GxmIdentityCounts counts;
    std::string err;
    REQUIRE_MESSAGE(gxm_smoke::collect_fixture_keys(folder.path(), kLowering, counts, err), err);

    const auto files = read_folder(folder.path());
    CHECK(files.size() == counts.written);
    CHECK(counts.already_present == 0);
    CHECK(counts.frames > 1000);   // 120 presentation frames, 100 static texture reuses, 300 sampler cases, ...
    CHECK(counts.draws > counts.frames);
    // The fixtures use the fixed-function and pre-transformed vertex programs and both fragment families (the stage
    // families of the texture and sampler checks, the combiner families of the combiner and sampler checks).
    CHECK(counts.keys[size_t(Family::FixedVertex)] > 0);
    CHECK(counts.keys[size_t(Family::Stage)] > 0);
    CHECK(counts.keys[size_t(Family::Combiner)] > 0);
    uint64_t distinct = 0;
    for (const uint64_t count : counts.keys) distinct += count;
    CHECK(distinct == files.size());
    for (const auto& [name, file] : files) {
        CHECK(file.fast_vertex_lowering == kLowering);
        CHECK(file.levers.empty());
        // The fixtures never run with --gxm-gles2-compat, so no key is compat-only.
        CHECK(file.state != host::IdentityState::Compat);
        CHECK(name == host::identity_file_name(file.key_bytes));
    }
    // Decoding a vertex family's bytes gives back a vertex key and a fragment family's a fragment key.
    for (const auto& [name, file] : files) {
        if (file.family == Family::FixedVertex || file.family == Family::Nv2aVertex) {
            VertexProgramKey key;
            CHECK_MESSAGE(decode_key(file.key_bytes, key), name);
        } else {
            FragmentProgramKey key;
            CHECK_MESSAGE(decode_key(file.key_bytes, key), name);
        }
    }
}

TEST_CASE("GXM smoke collector: a second run writes nothing new") {
    TempFolder folder;
    host::GxmIdentityCounts first, second;
    std::string err;
    REQUIRE_MESSAGE(gxm_smoke::collect_fixture_keys(folder.path(), kLowering, first, err), err);
    std::map<std::string, std::string> before;
    for (const auto& entry : fs::directory_iterator(folder.path()))
        before[entry.path().filename().string()] = read_text(entry.path());
    REQUIRE(first.written > 0);
    REQUIRE(before.size() == first.written);

    REQUIRE_MESSAGE(gxm_smoke::collect_fixture_keys(folder.path(), kLowering, second, err), err);
    CHECK(second.written == 0);
    CHECK(second.already_present == first.written);
    CHECK(second.frames == first.frames);
    CHECK(second.draws == first.draws);
    std::map<std::string, std::string> after;
    for (const auto& entry : fs::directory_iterator(folder.path()))
        after[entry.path().filename().string()] = read_text(entry.path());
    CHECK(after == before);   // no file added, none rewritten
}

TEST_CASE("GXM smoke collector: every key the renderer's derivation gives for the fixtures' draws has a file") {
    TempFolder folder;
    host::GxmIdentityCounts counts;
    std::string err;
    REQUIRE_MESSAGE(gxm_smoke::collect_fixture_keys(folder.path(), kLowering, counts, err), err);
    const auto files = read_folder(folder.path());

    auto checker = std::make_unique<KeyCheckingBackend>(files);
    KeyCheckingBackend* oracle = checker.get();
    SmokeRenderer renderer(std::move(checker), SmokeRenderer::Mode::Collect);
    REQUIRE_MESSAGE(run_fixture_suite(renderer, err), err);
    CHECK(oracle->draws == counts.draws);
    CHECK(oracle->missing == 0);
}

TEST_CASE("GXM smoke collector: a folder inside the repository or a missing folder is refused") {
    host::GxmIdentityCounts counts;
    std::string err;
    CHECK_FALSE(gxm_smoke::collect_fixture_keys(fs::path(__FILE__).parent_path(), kLowering, counts, err));
    CHECK(err.find("inside the repository") != std::string::npos);
    TempFolder folder;
    CHECK_FALSE(gxm_smoke::collect_fixture_keys(folder.path() / "absent", kLowering, counts, err));
    CHECK(err.find("does not exist") != std::string::npos);
    CHECK(fs::is_empty(folder.path()));
}

TEST_CASE("GXM smoke fixtures: in Device mode a pixel that is not what the check expects fails the run") {
    // The suite is shared with the device app. Collect mode skips the comparisons; Device mode must not.
    SmokeRenderer renderer(std::make_unique<BlackScreenBackend>());
    REQUIRE(renderer.compares());
    std::string err;
    CHECK_FALSE(run_fixture_suite(renderer, err));
    CHECK(err.find("GXM pixel differs") != std::string::npos);
    SmokeRenderer collecting(std::make_unique<BlackScreenBackend>(), SmokeRenderer::Mode::Collect);
    CHECK_FALSE(collecting.compares());
}
