#include <doctest/doctest.h>
#include "gxm_identities.h"
#include "gxm/m17/miss_policy.h"
#include "gxm/m17/program_keys.h"
#include <rhi/vertex_payload.h>
#include "../xshader/microcode_builder.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

// The bank collector, --gxm-identities (spec M17-D10 "Collection on the PC"; plan Task 22).
using namespace host;
using namespace rhi;
using namespace rhi::gxm::m17;
namespace fs = std::filesystem;

namespace {
namespace xt = xshader_test;

// A fresh folder under the system temporary directory, removed with the object.
class TempFolder {
public:
    TempFolder() {
        static std::atomic<int> counter{0};
        path_ = fs::temp_directory_path() / ("jsrf_gxm_identities_test_" + std::to_string(counter++) + "_" +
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

void write_text(const fs::path& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << text;
}

// Every .gxmkey file of `folder`, by name, parsed.
std::map<std::string, IdentityFile> read_folder(const fs::path& folder) {
    std::map<std::string, IdentityFile> files;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const std::string name = entry.path().filename().string();
        CHECK_MESSAGE(entry.path().extension() == ".gxmkey", "stray file in the identity folder: " << name);
        if (entry.path().extension() != ".gxmkey") continue;
        IdentityFile parsed;
        std::string err;
        CHECK_MESSAGE(parse_identity_file(read_text(entry.path()), parsed, err), name << ": " << err);
        files[name] = parsed;
    }
    return files;
}

size_t count_family(const std::map<std::string, IdentityFile>& files, Family family) {
    size_t count = 0;
    for (const auto& [name, file] : files) count += file.family == family;
    return count;
}

// position = v3 and oT0.xy = v7; the last instruction writes oD0 from v(8 + tag), so `tag` varies the words.
std::vector<uint32_t> program_words(uint32_t tag = 0) {
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput;
    position.input = 3; position.out_mask = 15; position.out_address = xt::output_address(0);
    xt::Fields texture = position;
    texture.input = 7; texture.out_mask = 8 | 4; texture.out_address = xt::output_address(9);
    xt::Fields last = texture;
    last.input = uint32_t(8 + tag); last.out_mask = 15; last.out_address = xt::output_address(3); last.final = 1;
    return xt::program({xt::encode(position), xt::encode(texture), xt::encode(last)});
}

std::shared_ptr<const VertexDrawData> draw_data(const std::vector<uint32_t>& words, bool bounded) {
    xshader::VertexGlslLimits limits;
    if (bounded) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto compiled = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(compiled), reason);
    float constants[192][4]{};
    auto data = VertexDrawData::create(compiled, constants, 640, 480, 1, reason, bounded);
    REQUIRE_MESSAGE(bool(data), reason);
    return data;
}

// A valid NV2A combiner draw: stage 0 samples texture 1 as PROJECT2D with the game's -0.8 bias.
DrawCall nv2a_draw(FrameList& frame, bool bounded, uint32_t tag = 0) {
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.program.combiners = true;
    draw.program.combiner_textures = 1;
    draw.combiner.texture_modes[0] = 1;
    draw.combiner.stage_count = 1;
    draw.vertex_data = draw_data(program_words(tag), bounded);
    const size_t inputs = draw.vertex_data->shader().lowered().inputs.size();
    draw.layout.count = uint8_t(inputs);
    draw.layout.stride = uint16_t(16 * inputs);
    for (size_t i = 0; i < inputs; ++i)
        draw.layout.attributes[i] = {AttribSlot(i), AttribType::Float4, uint16_t(16 * i)};
    const std::vector<uint8_t> vertices(size_t(draw.layout.stride) * 3, 0);
    draw.vertices = frame.append(vertices.data(), vertices.size());
    draw.count = 3;
    draw.textures[0].texture = 1;
    draw.textures[0].sampler.lod_bias = -0.8f;
    return draw;
}

// The M16 opaque two-texture stage material on a fixed-function layout (the stage family).
DrawCall stage_draw(FrameList& frame) {
    struct Vertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.lighting = true;
    draw.program.alpha_test = CompareFunc::Greater;
    draw.program.tex_source[1] = TexSource::UV1;
    for (int i = 0; i < 2; ++i) {
        auto& stage = draw.program.stages[i];
        stage.color_op = stage.alpha_op = StageOp::Modulate;
        stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
        stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
    }
    draw.layout.stride = sizeof(Vertex); draw.layout.count = 4;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float2, 16};
    draw.layout.attributes[3] = {AttribSlot::Tex1, AttribType::Float2, 24};
    const Vertex vertices[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                                {{1, -1, 0}, {60, 40, 20, 255}, {{1, 0}, {1, 0}}},
                                {{0, 1, 0}, {40, 20, 60, 255}, {{0.5f, 1}, {0.5f, 1}}}};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    draw.textures[0].texture = 1;
    draw.textures[1].texture = 2;
    return draw;
}

// One frame: creates texture 1 as the game's partial chain (512 squared, 8 of 10 levels) and texture 2, then draws.
// The textures are created only when `create_textures`, so a second frame can use them.
FrameList make_frame(uint64_t number, bool create_textures, const std::function<void(FrameList&)>& draws) {
    FrameList frame;
    frame.begin_frame(number);
    if (create_textures) {
        frame.create_texture(1, TextureDesc{TextureFormat::RGBA8, 512, 512, 8, TextureUsage::Sampled});
        frame.create_texture(2, TextureDesc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled});
    }
    frame.begin_pass(Target::Backbuffer, ClearOp{});
    draws(frame);
    frame.end_pass();
    frame.present();
    return frame;
}

}  // namespace

TEST_CASE("GXM identities: the file name is the FNV-1a 64 of the key's bytes and the file round-trips") {
    VertexProgramKey vertex;
    vertex.family = Family::Nv2aVertex;
    vertex.lowering = Lowering::Bounded;
    vertex.xvs = {1, 2, 3};
    const std::vector<uint8_t> bytes = encode_key(vertex);
    char expected[32];
    std::snprintf(expected, sizeof expected, "%016llx.gxmkey", static_cast<unsigned long long>(hash_bytes(bytes)));
    CHECK(identity_file_name(bytes) == expected);

    IdentityFile file;
    file.family = Family::Nv2aVertex;
    file.key_bytes = bytes;
    file.state = IdentityState::Both;
    file.fast_vertex_lowering = 1;
    file.description = "a vertex program";
    const std::string text = format_identity_file(file);
    CHECK(text.rfind("jsrf-gxm-identity 1\n", 0) == 0);
    CHECK(text.find("\nfamily: nv2a-vertex\n") != std::string::npos);
    CHECK(text.find("\nkey: " + key_hex(bytes) + "\n") != std::string::npos);
    CHECK(text.find("\nstate: both\n") != std::string::npos);
    CHECK(text.find("\nfast-vertex-lowering: 1\n") != std::string::npos);
    CHECK(text.find("\nlevers:\n") != std::string::npos);   // none under measurement yet: an empty value
    CHECK(text.find("\ndescription: a vertex program\n") != std::string::npos);

    IdentityFile parsed;
    std::string err;
    REQUIRE_MESSAGE(parse_identity_file(text, parsed, err), err);
    CHECK(parsed.family == Family::Nv2aVertex);
    CHECK(parsed.key_bytes == bytes);
    CHECK(parsed.state == IdentityState::Both);
    CHECK(parsed.fast_vertex_lowering == 1);
    CHECK(parsed.levers.empty());
    CHECK(parsed.description == "a vertex program");

    // Every family and state name round-trips.
    for (const Family family : {Family::Nv2aVertex, Family::FixedVertex, Family::Combiner, Family::Stage})
        for (const IdentityState state : {IdentityState::Normal, IdentityState::Compat, IdentityState::Both}) {
            IdentityFile each = file;
            each.family = family;
            each.state = state;
            each.levers = "quantize-lod-bias=on";
            REQUIRE_MESSAGE(parse_identity_file(format_identity_file(each), parsed, err), err);
            CHECK(parsed.family == family);
            CHECK(parsed.state == state);
            CHECK(parsed.levers == "quantize-lod-bias=on");
        }
}

TEST_CASE("GXM identities: a malformed file is refused with a reason") {
    IdentityFile file;
    file.family = Family::Stage;
    file.key_bytes = {1, 2, 3};
    file.state = IdentityState::Normal;
    file.description = "x";
    const std::string good = format_identity_file(file);
    IdentityFile parsed;
    std::string err;
    REQUIRE(parse_identity_file(good, parsed, err));

    auto replace = [&](const std::string& from, const std::string& to) {
        std::string text = good;
        const size_t at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    CHECK_FALSE(parse_identity_file("", parsed, err));
    CHECK_FALSE(parse_identity_file(replace("jsrf-gxm-identity 1", "jsrf-gxm-identity 2"), parsed, err));
    CHECK(err.find("format") != std::string::npos);
    CHECK_FALSE(parse_identity_file(replace("family: stage", "family: shader"), parsed, err));
    CHECK_FALSE(parse_identity_file(replace("key: 010203", "key: 0102zz"), parsed, err));
    CHECK_FALSE(parse_identity_file(replace("state: normal", "state: other"), parsed, err));
    CHECK_FALSE(parse_identity_file(replace("fast-vertex-lowering: 0", "fast-vertex-lowering: 2"), parsed, err));
    CHECK_FALSE(parse_identity_file(replace("levers:", "lever:"), parsed, err));
    CHECK_FALSE(parse_identity_file(good.substr(0, good.find("state:")), parsed, err));   // lines missing
    // CRLF is read (a file touched by an editor); the key stays the same.
    std::string crlf;
    for (const char c : good) { if (c == '\n') crlf += '\r'; crlf += c; }
    REQUIRE_MESSAGE(parse_identity_file(crlf, parsed, err), err);
    CHECK(parsed.key_bytes == file.key_bytes);
}

TEST_CASE("GXM identities: a bounded NV2A draw writes the bounded, strict and compat keys") {
    TempFolder folder;
    GxmIdentityCollector collector(folder.path(), 1);
    const FrameList frame = make_frame(1, true, [](FrameList& f) { f.draw(nv2a_draw(f, true)); });
    REQUIRE(validate(frame).empty());
    std::string err;
    REQUIRE_MESSAGE(collector.observe(frame, err), err);

    // The keys the deriver gives for the same draw, in both states.
    KeyDeriver deriver;
    DrawKeys normal, compat;
    deriver.walk(frame, [&](const DrawCall& draw) {
        normal = deriver.derive(frame, draw, false);
        compat = deriver.derive(frame, draw, true);
    });
    REQUIRE(normal.vertex.lowering == Lowering::Bounded);
    REQUIRE(normal.strict_fallback.has_value());
    REQUIRE_FALSE(normal.fragment == compat.fragment);   // the partial chain and the -0.8 bias

    const auto files = read_folder(folder.path());
    // bounded and strict vertex, their GLES2-arithmetic twins (compat, M17-D1), normal and compat fragment
    CHECK(files.size() == 6);
    auto find = [&](const std::vector<uint8_t>& bytes) -> const IdentityFile* {
        const auto found = files.find(identity_file_name(bytes));
        return found == files.end() ? nullptr : &found->second;
    };
    const IdentityFile* bounded = find(encode_key(normal.vertex));
    const IdentityFile* strict = find(encode_key(*normal.strict_fallback));
    const IdentityFile* fragment = find(encode_key(normal.fragment));
    const IdentityFile* fragment_compat = find(encode_key(compat.fragment));
    const IdentityFile* bounded_twin = find(encode_key(compat.vertex));
    REQUIRE(compat.strict_fallback.has_value());
    const IdentityFile* strict_twin = find(encode_key(*compat.strict_fallback));
    REQUIRE(bounded); REQUIRE(strict); REQUIRE(fragment); REQUIRE(fragment_compat);
    REQUIRE(bounded_twin); REQUIRE(strict_twin);
    CHECK(compat.vertex.gles2_arithmetic);
    CHECK(compat.strict_fallback->gles2_arithmetic);
    CHECK(bounded->family == Family::Nv2aVertex);
    CHECK(strict->family == Family::Nv2aVertex);
    CHECK(fragment->family == Family::Combiner);
    CHECK(fragment_compat->family == Family::Combiner);
    // Each vertex key has its twin in the compat state; the fragment keys differ too.
    CHECK(bounded->state == IdentityState::Normal);
    CHECK(strict->state == IdentityState::Normal);
    CHECK(bounded_twin->state == IdentityState::Compat);
    CHECK(strict_twin->state == IdentityState::Compat);
    CHECK(bounded_twin->description.find("GLES2 arithmetic") != std::string::npos);
    CHECK(fragment->state == IdentityState::Normal);
    CHECK(fragment_compat->state == IdentityState::Compat);
    for (const auto& [name, file] : files) {
        CHECK(file.fast_vertex_lowering == 1);
        CHECK(file.levers.empty());
        CHECK_FALSE(file.description.empty());
    }
    // The bytes decode to the very keys.
    VertexProgramKey decoded_vertex;
    REQUIRE(decode_key(bounded->key_bytes, decoded_vertex));
    CHECK(decoded_vertex == normal.vertex);
    FragmentProgramKey decoded_fragment;
    REQUIRE(decode_key(fragment_compat->key_bytes, decoded_fragment));
    CHECK(decoded_fragment == compat.fragment);

    const GxmIdentityCounts& counts = collector.counts();
    CHECK(counts.keys[size_t(Family::Nv2aVertex)] == 4);
    CHECK(counts.keys[size_t(Family::Combiner)] == 2);
    CHECK(counts.keys[size_t(Family::FixedVertex)] == 0);
    CHECK(counts.keys[size_t(Family::Stage)] == 0);
    CHECK(counts.written == 6);
    CHECK(counts.draws == 1);
    CHECK(counts.frames == 1);
}

TEST_CASE("GXM identities: a second identical frame writes nothing new, and nothing is rewritten") {
    TempFolder folder;
    std::string err;
    {
        GxmIdentityCollector collector(folder.path(), 0);
        REQUIRE_MESSAGE(collector.observe(make_frame(1, true, [](FrameList& f) { f.draw(nv2a_draw(f, true)); }), err), err);
        REQUIRE(collector.counts().written == 6);   // with the two vertex twins
        // The same draw again, twice in one frame: no key is new.
        REQUIRE_MESSAGE(collector.observe(make_frame(2, false, [](FrameList& f) {
            f.draw(nv2a_draw(f, true));
            f.draw(nv2a_draw(f, true));
        }), err), err);
        CHECK(collector.counts().written == 6);
        CHECK(collector.counts().draws == 3);
        CHECK(read_folder(folder.path()).size() == 6);
    }
    // Mark every file, then run the same frames through a new collector on the same folder (a later run of the route):
    // the files stay as they are.
    std::map<fs::path, std::string> before;
    for (const auto& entry : fs::directory_iterator(folder.path())) {
        write_text(entry.path(), read_text(entry.path()) + "# marker\n");
        before[entry.path()] = read_text(entry.path());
    }
    GxmIdentityCollector later(folder.path(), 0);
    REQUIRE_MESSAGE(later.observe(make_frame(1, true, [](FrameList& f) { f.draw(nv2a_draw(f, true)); }), err), err);
    CHECK(later.counts().written == 0);
    CHECK(later.counts().already_present == 6);
    CHECK(later.counts().keys[size_t(Family::Nv2aVertex)] == 4);   // still counted as keys of the run
    for (const auto& [path, text] : before) CHECK(read_text(path) == text);
    // A different program is new.
    REQUIRE_MESSAGE(later.observe(make_frame(2, false, [](FrameList& f) { f.draw(nv2a_draw(f, true, 1)); }), err), err);
    CHECK(later.counts().written >= 2);   // another bounded and strict vertex program (its fragment key is old)
    CHECK(read_folder(folder.path()).size() > 6);
}

TEST_CASE("GXM identities: fixed-function vertex and stage keys are written") {
    TempFolder folder;
    GxmIdentityCollector collector(folder.path(), 0);
    std::string err;
    const FrameList frame = make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); });
    REQUIRE(validate(frame).empty());
    REQUIRE_MESSAGE(collector.observe(frame, err), err);
    const auto files = read_folder(folder.path());
    // The fixed-function key in the normal state and its GLES2-arithmetic twin in the compat state (M17-D1; an NV2A key
    // has one too, "nv2a twins" below).
    CHECK(count_family(files, Family::FixedVertex) == 2);
    CHECK(count_family(files, Family::Stage) >= 1);
    CHECK(count_family(files, Family::Nv2aVertex) == 0);
    CHECK(count_family(files, Family::Combiner) == 0);
    int twins = 0;
    for (const auto& [name, file] : files) {
        CHECK(file.fast_vertex_lowering == 0);
        if (file.family != Family::FixedVertex) continue;
        CHECK(file.description.find("fixed-function") != std::string::npos);
        const bool twin = file.description.find("GLES2 arithmetic") != std::string::npos;
        twins += twin;
        CHECK(file.state == (twin ? IdentityState::Compat : IdentityState::Normal));
    }
    CHECK(twins == 1);
}

TEST_CASE("GXM identities: a file and a miss-file entry name a key by the same hex") {
    TempFolder folder;
    GxmIdentityCollector collector(folder.path(), 0);
    std::string err;
    const FrameList frame = make_frame(1, true, [](FrameList& f) {
        f.draw(nv2a_draw(f, true));
        f.draw(stage_draw(f));
    });
    REQUIRE_MESSAGE(collector.observe(frame, err), err);
    KeyDeriver deriver;
    std::set<std::string> miss_texts;
    deriver.walk(frame, [&](const DrawCall& draw) {
        for (const bool compat : {false, true}) {
            const DrawKeys keys = deriver.derive(frame, draw, compat);
            miss_texts.insert(key_text(keys.vertex));
            if (keys.strict_fallback) miss_texts.insert(key_text(*keys.strict_fallback));
            miss_texts.insert(key_text(keys.fragment));
        }
    });
    // A miss file feeds the bank builder: read every identity file's key as a miss-file line and it is one of them.
    std::set<std::string> identity_texts;
    for (const auto& [name, file] : read_folder(folder.path())) {
        const bool vertex = file.family == Family::Nv2aVertex || file.family == Family::FixedVertex;
        identity_texts.insert(std::string(vertex ? "vertex " : "fragment ") + key_hex(file.key_bytes));
        // The file is named by the hash of those bytes.
        CHECK(name == identity_file_name(file.key_bytes));
        // And the hex in the file text is the miss hex.
        const std::string text = read_text(folder.path() / name);
        CHECK(text.find("\nkey: " + key_hex(file.key_bytes) + "\n") != std::string::npos);
    }
    CHECK(identity_texts == miss_texts);
}

TEST_CASE("GXM identities: a file whose name matches but whose key does not is a collision error") {
    TempFolder folder;
    std::string err;
    // Write the file the collector would write, then change the key inside it.
    {
        GxmIdentityCollector collector(folder.path(), 0);
        REQUIRE_MESSAGE(collector.observe(make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); }), err), err);
    }
    for (const auto& entry : fs::directory_iterator(folder.path())) {
        std::string text = read_text(entry.path());
        const size_t at = text.find("\nkey: ");
        REQUIRE(at != std::string::npos);
        text[at + 6] = text[at + 6] == '0' ? '1' : '0';
        write_text(entry.path(), text);
    }
    GxmIdentityCollector other(folder.path(), 0);
    CHECK_FALSE(other.observe(make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); }), err));
    CHECK(err.find("collision") != std::string::npos);
}

TEST_CASE("GXM identities: no temporary files are left and a missing folder is an error") {
    TempFolder folder;
    std::string err;
    GxmIdentityCollector collector(folder.path(), 0);
    REQUIRE_MESSAGE(collector.observe(make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); }), err), err);
    for (const auto& entry : fs::directory_iterator(folder.path()))
        CHECK_MESSAGE(entry.path().extension() == ".gxmkey", entry.path().filename().string());

    GxmIdentityCollector missing(folder.path() / "no" / "such" / "folder", 0);
    CHECK_FALSE(missing.observe(make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); }), err));
    CHECK(err.find("cannot write") != std::string::npos);
}

TEST_CASE("GXM identities: folders inside the repository are refused") {
    CHECK(path_is_inside_repository(fs::path(__FILE__).parent_path()));   // this source file's own folder
    CHECK(path_is_inside_repository(fs::path(__FILE__).parent_path() / "no_such_subfolder"));

    TempFolder outside;
    CHECK_FALSE(path_is_inside_repository(outside.path()));

    // A work tree's root has a .git directory, a linked worktree's a .git file, and a source archive neither: AGENTS.md
    // beside CMakePresets.json then marks the root.
    TempFolder tree;
    fs::create_directories(tree.path() / "a" / "b");
    CHECK_FALSE(path_is_inside_repository(tree.path() / "a" / "b"));
    write_text(tree.path() / ".git", "gitdir: elsewhere\n");
    CHECK(path_is_inside_repository(tree.path() / "a" / "b"));
    CHECK(path_is_inside_repository(tree.path()));
    fs::remove(tree.path() / ".git");
    fs::create_directories(tree.path() / ".git");
    CHECK(path_is_inside_repository(tree.path() / "a"));
    fs::remove_all(tree.path() / ".git");
    CHECK_FALSE(path_is_inside_repository(tree.path() / "a"));
    write_text(tree.path() / "AGENTS.md", "x");
    CHECK_FALSE(path_is_inside_repository(tree.path() / "a"));   // one marker alone is not a root
    write_text(tree.path() / "CMakePresets.json", "{}");
    CHECK(path_is_inside_repository(tree.path() / "a"));

    // The backend factory applies the rule, so a folder the command line check did not see is refused too.
    std::string err;
    CHECK_FALSE(create_gxm_identity_backend(tree.path() / "a" / "b", err));
    CHECK(err.find("inside the repository") != std::string::npos);
    auto backend = create_gxm_identity_backend(outside.path(), err);
    REQUIRE_MESSAGE(bool(backend), err);
    CHECK(std::string(backend->name()) == "null-gxm-identities");
}

TEST_CASE("GXM identities: the backend validates a frame, observes it and reports counts") {
    TempFolder folder;
    std::string err;
    auto backend = create_gxm_identity_backend(folder.path(), err);
    REQUIRE_MESSAGE(bool(backend), err);
    CHECK(backend->execute(make_frame(1, true, [](FrameList& f) { f.draw(stage_draw(f)); }), err));
    CHECK_FALSE(read_folder(folder.path()).empty());

    // An invalid frame (a draw outside any pass) is the null backend's failure.
    FrameList broken;
    broken.begin_frame(2);
    broken.draw(stage_draw(broken));
    broken.present();
    CHECK_FALSE(backend->execute(broken, err));
    CHECK_FALSE(err.empty());
    backend->report_statistics();   // logs one line; must not crash
}

// ---------------------------------------------------------------------------------------------------------------
// The renderer's texture order (renderer_vita.cpp execute(), steps 2-5 and 9; KeyDeriver::apply_uploads).

namespace {

// The M16 opaque two-texture material (opaque_stage_material): modulate-by-diffuse stage 0, modulate-by-current stage 1,
// UV0/UV1, ALPHA Greater with a reference of at most 0.5, no lighting, an identity transform and opaque vertex alpha.
// With both textures opaque the certificate holds and the stage key's alpha compare is Always.
DrawCall opaque_stage_draw(FrameList& frame) {
    struct Vertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Greater;
    draw.program.tex_source[1] = TexSource::UV1;
    for (int i = 0; i < 2; ++i) {
        auto& stage = draw.program.stages[i];
        stage.color_op = stage.alpha_op = StageOp::Modulate;
        stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
        stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
    }
    draw.pixel_uniforms.alpha_ref = 0.25f;
    for (int i = 0; i < 4; ++i) draw.vertex_uniforms.world_view_proj[i * 5] = 1.0f;
    draw.layout.stride = sizeof(Vertex); draw.layout.count = 4;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float2, 16};
    draw.layout.attributes[3] = {AttribSlot::Tex1, AttribType::Float2, 24};
    const Vertex vertices[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                                {{1, -1, 0}, {60, 40, 20, 255}, {{1, 0}, {1, 0}}},
                                {{0, 1, 0}, {40, 20, 60, 255}, {{0.5f, 1}, {0.5f, 1}}}};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    draw.textures[0].texture = 1;
    draw.textures[1].texture = 2;
    return draw;
}

// Two 2x2 RGBA8 textures, every texel's alpha `alpha`.
void create_flat_textures(FrameList& frame, uint8_t alpha) {
    const uint8_t texels[4][4] = {{10, 20, 30, alpha}, {40, 50, 60, alpha}, {70, 80, 90, alpha}, {100, 110, 120, alpha}};
    for (TextureId id : {TextureId(1), TextureId(2)}) {
        frame.create_texture(id, TextureDesc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled});
        frame.update_texture(id, 0, texels, sizeof texels);
    }
}

// The stage keys of `folder`, by certified alpha compare.
std::set<CompareFunc> certified_alphas(const fs::path& folder) {
    std::set<CompareFunc> alphas;
    for (const auto& [name, file] : read_folder(folder)) {
        if (file.family != Family::Stage) continue;
        FragmentProgramKey key;
        REQUIRE(decode_key(file.key_bytes, key));
        alphas.insert(key.certified_alpha);
    }
    return alphas;
}

}  // namespace

TEST_CASE("GXM identities: keys follow the renderer's texture order, not the command order") {
    // Frame 1 makes both textures opaque. Frame 2 draws with them and, AFTER the draw, replaces texture 2 with a
    // translucent one. The renderer applies every upload of a frame before its first draw (apply_uploads), so it keys
    // the draw by the translucent texture: no certificate, the program keeps the alpha compare Greater. A walk in
    // command order would key the draw by the opaque texture and write Always, a key the device never looks up.
    TempFolder folder;
    std::string err;
    GxmIdentityCollector collector(folder.path(), 0);
    FrameList first;
    first.begin_frame(1);
    create_flat_textures(first, 255);
    first.begin_pass(Target::Backbuffer, ClearOp{});
    first.draw(opaque_stage_draw(first));
    first.end_pass();
    first.present();
    REQUIRE(validate(first).empty());
    REQUIRE_MESSAGE(collector.observe(first, err), err);
    // The control: with both textures opaque the certificate holds.
    REQUIRE(certified_alphas(folder.path()) == std::set<CompareFunc>{CompareFunc::Always});

    FrameList second;
    second.begin_frame(2);
    second.begin_pass(Target::Backbuffer, ClearOp{});
    second.draw(opaque_stage_draw(second));
    const uint8_t translucent[4][4] = {{10, 20, 30, 128}, {40, 50, 60, 128}, {70, 80, 90, 128}, {100, 110, 120, 128}};
    second.update_texture(2, 0, translucent, sizeof translucent);
    second.end_pass();
    second.present();
    REQUIRE(validate(second).empty());
    REQUIRE_MESSAGE(collector.observe(second, err), err);
    CHECK(certified_alphas(folder.path()) == std::set<CompareFunc>{CompareFunc::Always, CompareFunc::Greater});
}

TEST_CASE("GXM identities: a destroy takes effect after the frame's draws, as in the renderer") {
    // A texture destroyed in the frame that last draws with it is still keyed by its texels for that draw. Its id may be
    // created again by a later frame; the deriver must not carry the old texels over.
    TempFolder folder;
    std::string err;
    GxmIdentityCollector collector(folder.path(), 0);
    FrameList first;
    first.begin_frame(1);
    create_flat_textures(first, 255);
    first.begin_pass(Target::Backbuffer, ClearOp{});
    first.draw(opaque_stage_draw(first));
    first.destroy_texture(1);
    first.destroy_texture(2);
    first.end_pass();
    first.present();
    REQUIRE(validate(first).empty());
    REQUIRE_MESSAGE(collector.observe(first, err), err);
    CHECK(certified_alphas(folder.path()) == std::set<CompareFunc>{CompareFunc::Always});
    FrameList second;
    second.begin_frame(2);
    create_flat_textures(second, 128);
    second.begin_pass(Target::Backbuffer, ClearOp{});
    second.draw(opaque_stage_draw(second));
    second.end_pass();
    second.present();
    REQUIRE(validate(second).empty());
    REQUIRE_MESSAGE(collector.observe(second, err), err);
    CHECK(certified_alphas(folder.path()) == std::set<CompareFunc>{CompareFunc::Always, CompareFunc::Greater});
}

TEST_CASE("GXM identities: a collector told to derive only the normal state writes no compat-only key") {
    // The smoke fixtures run the renderer without --gxm-gles2-compat (apps/gxm_smoke/main.cpp), so their bank holds the
    // normal keys. make_frame's texture 1 is the game's partial chain (512 squared, 8 of 10 levels) and nv2a_draw biases it
    // by -0.8: compat samples level 0 only, which changes the sampler words and so the combiner fragment key (the NV2A
    // test above asserts the two keys differ).
    TempFolder both_folder, normal_folder;
    std::string err;
    GxmIdentityCollector both(both_folder.path(), 0);
    GxmIdentityCollector normal(normal_folder.path(), 0, CompatStates::NormalOnly);
    const auto make = [] {
        return make_frame(1, true, [](FrameList& f) { f.draw(nv2a_draw(f, true)); });
    };
    REQUIRE_MESSAGE(both.observe(make(), err), err);
    REQUIRE_MESSAGE(normal.observe(make(), err), err);
    const auto both_files = read_folder(both_folder.path());
    const auto normal_files = read_folder(normal_folder.path());
    bool both_has_compat = false;
    for (const auto& [name, file] : both_files) both_has_compat = both_has_compat || file.state == IdentityState::Compat;
    REQUIRE_MESSAGE(both_has_compat, "the partial chain should give a compat-only fragment key");
    CHECK(both_files.size() == 6);      // bounded and strict vertex, their twins, normal and compat fragment
    CHECK(normal_files.size() == 3);    // the same without the twins and the compat fragment
    for (const auto& [name, file] : normal_files) CHECK(file.state != IdentityState::Compat);
    for (const auto& [name, file] : normal_files) CHECK(both_files.count(name) == 1);
}
