#include "gxm_identities.h"

#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

#include "gxm_build_identity.h"
#include "log.h"

namespace host {

namespace fs = std::filesystem;
using rhi::gxm::m17::Family;

namespace {

// ---------------------------------------------------------------------------------------------------------------
// Names in the file.

const char* family_name(Family family) {
    switch (family) {
        case Family::Nv2aVertex: return "nv2a-vertex";
        case Family::FixedVertex: return "fixed-vertex";
        case Family::Combiner: return "combiner";
        case Family::Stage: return "stage";
    }
    return "unknown";
}

std::optional<Family> parse_family(const std::string& text) {
    for (const Family family : {Family::Nv2aVertex, Family::FixedVertex, Family::Combiner, Family::Stage})
        if (text == family_name(family)) return family;
    return std::nullopt;
}

const char* state_name(IdentityState state) {
    switch (state) {
        case IdentityState::Normal: return "normal";
        case IdentityState::Compat: return "compat";
        case IdentityState::Both: return "both";
    }
    return "unknown";
}

std::optional<IdentityState> parse_state(const std::string& text) {
    for (const IdentityState state : {IdentityState::Normal, IdentityState::Compat, IdentityState::Both})
        if (text == state_name(state)) return state;
    return std::nullopt;
}

const char* compare_name(rhi::CompareFunc func) {
    static const char* const names[] = {"never", "less", "equal", "less-equal", "greater", "not-equal", "greater-equal",
                                        "always"};
    return names[unsigned(func) & 7];
}

const char* bias_name(rhi::gxm::m17::BiasForm form) {
    switch (form) {
        case rhi::gxm::m17::BiasForm::Dropped: return "no-bias";
        case rhi::gxm::m17::BiasForm::ControlWord: return "control-word-bias";
        case rhi::gxm::m17::BiasForm::ShaderBias: return "shader-bias";
    }
    return "unknown";
}

const char* source_name(rhi::TexSource source) {
    switch (source) {
        case rhi::TexSource::UV0: return "uv0";
        case rhi::TexSource::UV1: return "uv1";
        case rhi::TexSource::CameraSpaceNormal: return "camera-space-normal";
    }
    return "unknown";
}

// One line of text: a newline would end the field early.
std::string one_line(std::string text) {
    for (char& c : text)
        if (c == '\n' || c == '\r') c = ' ';
    return text;
}

// ---------------------------------------------------------------------------------------------------------------
// Parsing.

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        start = end + 1;
    }
    return lines;
}

// The value of a "name: value" line, with the blanks around it removed, or nullopt if the line is not that field.
std::optional<std::string> field_value(const std::string& line, const char* name) {
    const std::string prefix = std::string(name) + ":";
    if (line.compare(0, prefix.size(), prefix) != 0) return std::nullopt;
    size_t first = prefix.size();
    while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;
    size_t last = line.size();
    while (last > first && (line[last - 1] == ' ' || line[last - 1] == '\t')) --last;
    return line.substr(first, last - first);
}

// ---------------------------------------------------------------------------------------------------------------
// The text a person reads.

std::string fixed_stage_text(const rhi::gxm::m17::FixedVertexKey& fixed, int stage) {
    std::string text = "tex" + std::to_string(stage) + " " + source_name(fixed.tex_source[stage]);
    if (fixed.tex_matrix[stage]) text += " with matrix";
    return text;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Identity files.

std::string identity_file_name(const std::vector<uint8_t>& key_bytes) {
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.gxmkey",
                  static_cast<unsigned long long>(rhi::gxm::m17::hash_bytes(key_bytes)));
    return name;
}

std::string format_identity_file(const IdentityFile& file) {
    std::string text;
    text += kIdentityFormatLine;
    text += "\nfamily: ";
    text += family_name(file.family);
    text += "\nkey: ";
    text += rhi::gxm::m17::key_hex(file.key_bytes);
    text += "\nstate: ";
    text += state_name(file.state);
    text += "\nfast-vertex-lowering: ";
    text += std::to_string(file.fast_vertex_lowering);
    text += "\nlevers:";
    if (!file.levers.empty()) text += " " + one_line(file.levers);
    text += "\ndescription: ";
    text += one_line(file.description);
    text += "\n";
    return text;
}

bool parse_identity_file(const std::string& text, IdentityFile& file, std::string& err) {
    const std::vector<std::string> lines = split_lines(text);
    if (lines.empty() || lines[0].empty()) {
        err = "empty identity file";
        return false;
    }
    if (lines[0] != kIdentityFormatLine) {
        err = "unsupported identity file format line '" + lines[0] + "' (this build reads '" + kIdentityFormatLine + "')";
        return false;
    }
    // The fields, in the documented order. Whatever follows the description is ignored.
    static const char* const names[] = {"family", "key", "state", "fast-vertex-lowering", "levers", "description"};
    std::string values[6];
    for (size_t i = 0; i < 6; ++i) {
        const std::optional<std::string> value = i + 1 < lines.size() ? field_value(lines[i + 1], names[i]) : std::nullopt;
        if (!value) {
            err = std::string("identity file: expected the field '") + names[i] + "' on line " + std::to_string(i + 2);
            return false;
        }
        values[i] = *value;
    }
    IdentityFile parsed;
    const std::optional<Family> family = parse_family(values[0]);
    if (!family) {
        err = "identity file: unknown family '" + values[0] + "'";
        return false;
    }
    parsed.family = *family;
    if (!rhi::gxm::m17::parse_key_hex(values[1], parsed.key_bytes) || parsed.key_bytes.empty()) {
        err = "identity file: the key is not hexadecimal bytes";
        return false;
    }
    const std::optional<IdentityState> state = parse_state(values[2]);
    if (!state) {
        err = "identity file: unknown state '" + values[2] + "'";
        return false;
    }
    parsed.state = *state;
    if (values[3] != "0" && values[3] != "1") {
        err = "identity file: fast-vertex-lowering must be 0 or 1";
        return false;
    }
    parsed.fast_vertex_lowering = values[3] == "1" ? 1u : 0u;
    parsed.levers = values[4];
    parsed.description = values[5];
    file = std::move(parsed);
    return true;
}

std::string describe_key(const rhi::gxm::m17::VertexProgramKey& key) {
    using namespace rhi::gxm::m17;
    std::string text;
    if (key.family == Family::Nv2aVertex) {
        text = "NV2A vertex program, " + std::to_string(key.xvs.size()) + " words, " +
               (key.lowering == Lowering::Native ? "native" : key.lowering == Lowering::Bounded ? "bounded" : "strict") +
               " lowering";
        if (key.points) text += ", point list";
        if (key.gles2_arithmetic) text += ", GLES2 arithmetic (--gxm-gles2-compat)";
        return text;
    }
    const FixedVertexKey& fixed = key.fixed;
    text = fixed.mode == rhi::VertexMode::PreTransformed ? "pre-transformed vertex program" :
                                                           "fixed-function vertex program";
    if (fixed.lighting) text += ", lighting";
    text += ", " + fixed_stage_text(fixed, 0) + ", " + fixed_stage_text(fixed, 1);
    if (fixed.diffuse_d3dcolor) text += ", diffuse D3DCOLOR";
    if (fixed.specular_d3dcolor) text += ", specular D3DCOLOR";
    if (fixed.point_size_input) text += ", point size input";
    if (fixed.points) text += ", point list";
    if (fixed.stage_fragment) text += ", outputs for a stage fragment program";
    if (fixed.gles2_arithmetic) text += ", GLES2 arithmetic (--gxm-gles2-compat)";
    return text;
}

std::string describe_key(const rhi::gxm::m17::FragmentProgramKey& key) {
    using namespace rhi::gxm::m17;
    std::string text = key.family == Family::Stage ? "stage fragment program" : "combiner fragment program";
    text += std::string(", alpha compare ") + compare_name(key.certified_alpha);
    for (int stage = 0; stage < 4; ++stage) {
        const StageReadBits& bits = key.reads[stage];
        if (bits == StageReadBits{}) continue;
        text += ", stage " + std::to_string(stage) + " " + bias_name(bits.bias);
        if (bits.unit_q) text += " unit-q";
        if (bits.fold_u) text += " fold-u";
        if (bits.fold_v) text += " fold-v";
    }
    return text;
}

// ---------------------------------------------------------------------------------------------------------------
// The repository rule.

namespace {

bool is_repository_root(const fs::path& directory) {
    std::error_code ec;
    if (fs::exists(directory / ".git", ec)) return true;
    return fs::exists(directory / "AGENTS.md", ec) && fs::exists(directory / "CMakePresets.json", ec);
}

}  // namespace

bool path_is_inside_repository(const fs::path& path) {
    std::error_code ec;
    fs::path resolved = fs::weakly_canonical(fs::absolute(path, ec), ec);
    if (ec) resolved = fs::absolute(path).lexically_normal();
    for (fs::path directory = resolved; !directory.empty();) {
        if (is_repository_root(directory)) return true;
        const fs::path parent = directory.parent_path();
        if (parent == directory) break;
        directory = parent;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
// The collector.

GxmIdentityCollector::GxmIdentityCollector(fs::path folder, uint32_t fast_vertex_lowering, CompatStates compat_states)
    : folder_(std::move(folder)), fast_vertex_lowering_(fast_vertex_lowering), compat_states_(compat_states) {}

bool GxmIdentityCollector::write_file(const std::vector<uint8_t>& bytes, const IdentityFile& file, std::string& err) {
    const fs::path path = folder_ / identity_file_name(bytes);
    std::error_code ec;
    if (fs::exists(path, ec)) {
        // Named by the hash of the key: the file holds this key unless two keys share the 64-bit hash.
        std::ifstream in(path, std::ios::binary);
        std::stringstream content;
        content << in.rdbuf();
        IdentityFile existing;
        std::string parse_error;
        if (!parse_identity_file(content.str(), existing, parse_error)) {
            err = path.string() + ": " + parse_error;
            return false;
        }
        if (existing.key_bytes != bytes) {
            err = path.string() + ": hash collision, the file holds a different key than the one named by its hash";
            return false;
        }
        ++counts_.already_present;
        return true;
    }
    const fs::path temporary = fs::path(path.string() + ".tmp");
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        const std::string text = format_identity_file(file);
        out.write(text.data(), std::streamsize(text.size()));
        out.close();
        if (out.fail()) {
            fs::remove(temporary, ec);
            err = "cannot write " + temporary.string();
            return false;
        }
    }
    fs::rename(temporary, path, ec);
    if (ec) {
        fs::remove(temporary, ec);
        err = "cannot write " + path.string();
        return false;
    }
    ++counts_.written;
    return true;
}

template <class Key>
bool GxmIdentityCollector::record(const Key& key, IdentityState state, std::string& err) {
    const std::vector<uint8_t> bytes = rhi::gxm::m17::encode_key(key);
    if (!seen_.insert(std::string(bytes.begin(), bytes.end())).second) return true;
    ++counts_.keys[size_t(key.family)];
    IdentityFile file;
    file.family = key.family;
    file.key_bytes = bytes;
    file.state = state;
    file.fast_vertex_lowering = fast_vertex_lowering_;
    file.description = describe_key(key);
    return write_file(bytes, file, err);
}

bool GxmIdentityCollector::observe(const rhi::FrameList& frame, std::string& err) {
    using namespace rhi::gxm::m17;
    if (failed_) {
        err = "the identity collector stopped after an earlier error";
        return false;
    }
    ++counts_.frames;
    std::string error;
    // The renderer's order (renderer_vita.cpp execute()): every create and update of the frame before its first draw, so a
    // draw is keyed by the texels it will really sample, and the destroys after its last. KeyDeriver::walk keys a draw by
    // the texture state at its command position instead, which differs for a frame that updates a texture after a draw.
    deriver_.apply_uploads(frame);
    for (const rhi::DrawCall& draw : frame.draws()) {
        ++counts_.draws;
        const DrawKeys normal = deriver_.derive(frame, draw, false);
        const DrawKeys compat = deriver_.derive(frame, draw, true);
        // Under --gxm-gles2-compat a vertex key is its GLES2-arithmetic twin (M17-D1 "vertex arithmetic"), and so is a
        // bounded key's strict fallback; a pre-transformed key has no twin and is the same in both states.
        const auto record_vertex = [&](const VertexProgramKey& in_normal, const VertexProgramKey& in_compat) {
            if (in_normal == in_compat) return record(in_normal, IdentityState::Both, error);
            return record(in_normal, IdentityState::Normal, error) &&
                   (compat_states_ == CompatStates::NormalOnly || record(in_compat, IdentityState::Compat, error));
        };
        if (!record_vertex(normal.vertex, compat.vertex)) break;
        if (normal.strict_fallback && !record_vertex(*normal.strict_fallback, *compat.strict_fallback)) break;
        if (compat_states_ == CompatStates::NormalOnly) {
            if (!record(normal.fragment, IdentityState::Normal, error)) break;
            continue;
        }
        // Both states of every draw (M17-D10): --gxm-gles2-compat changes the texture reads and so the fragment key.
        if (normal.fragment == compat.fragment) {
            if (!record(normal.fragment, IdentityState::Both, error)) break;
        } else if (!record(normal.fragment, IdentityState::Normal, error) ||
                   !record(compat.fragment, IdentityState::Compat, error)) {
            break;
        }
    }
    deriver_.apply_destroys(frame);
    if (!error.empty()) {
        failed_ = true;
        err = error;
        return false;
    }
    return true;
}

std::string GxmIdentityCollector::summary() const {
    uint64_t total = 0;
    for (const uint64_t count : counts_.keys) total += count;
    std::string text = "gxm identities: " + folder_.string() + ": " + std::to_string(total) + " keys (";
    for (const Family family : {Family::Nv2aVertex, Family::FixedVertex, Family::Combiner, Family::Stage}) {
        if (family != Family::Nv2aVertex) text += ", ";
        text += std::string(family_name(family)) + " " + std::to_string(counts_.keys[size_t(family)]);
    }
    text += "), " + std::to_string(counts_.written) + " files written, " + std::to_string(counts_.already_present) +
            " already present, " + std::to_string(counts_.draws) + " draws in " + std::to_string(counts_.frames) +
            " frames";
    return text;
}

// ---------------------------------------------------------------------------------------------------------------
// The backend.

namespace {

class GxmIdentityBackend final : public rhi::Backend {
public:
    GxmIdentityBackend(const fs::path& folder)
        : null_(rhi::create_null_backend()),
          collector_(folder, rhi::gxm::m17::identity::kFastVertexLowering) {}

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        // The null backend validates the frame first, so the collector only sees frames a renderer would run.
        if (!null_->execute(frame, err)) return false;
        return collector_.observe(frame, err);
    }
    const char* name() const override { return "null-gxm-identities"; }
    void report_statistics() override {
        if (reported_) return;
        reported_ = true;
        log::write(log::Level::Info, "%s", collector_.summary().c_str());
    }

private:
    std::unique_ptr<rhi::NullBackend> null_;
    GxmIdentityCollector collector_;
    bool reported_ = false;
};

}  // namespace

std::unique_ptr<rhi::Backend> create_gxm_identity_backend(const fs::path& folder, std::string& err) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        err = "--gxm-identities: folder does not exist";
        return {};
    }
    if (path_is_inside_repository(folder)) {
        err = "--gxm-identities: the folder is inside the repository; it holds data derived from the game, keep it outside";
        return {};
    }
    return std::make_unique<GxmIdentityBackend>(folder);
}

}  // namespace host
