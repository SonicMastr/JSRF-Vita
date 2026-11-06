// The PC half of the M17 bank builder (spec M17-D10; plan Task 24; tools/gxmbank/gxmbank.py runs it).
//
// The builder is Python, but everything that decides what a program's Cg is lives in C++: the key encoding, the four
// emitters and the build identity the device checks a bank against. This executable is linked against the same
// generated gxm_build_identity.h as the Vita binary, so the identity it prints is the identity the bank header must
// carry, and the Cg it writes is the Cg the current emitters write. The builder never recomputes either in Python.
//
// Commands (one line of text per fact on stdout, errors on stderr, exit 0 only on success):
//
//   --identity                      emitter-sha256 <64 hex>, format <n>, fast-vertex-lowering <0|1>, cg-options-mask <n>
//   --synthetic-list                one line per repository-source program: <name> <path> <profile>
//   --emit <key> <out.cg>           writes the Cg of the key; stdout: family <name>, profile <psp2cgc profile>
//   --describe <key>                what the compiled program must expose, for the builder's reflection check:
//                                     family <name>, profile <p>,
//                                     uniform <name> <byte offset> <byte size>  (fragment and fixed-function blocks),
//                                     attributes-read <mask>                      (fixed-function vertex)
//   --scan-xbe <xbe> <out> [--lowering strict|both]
//                                   every NV2A program in the XBE as vertex keys, one "vertex <hex>" line each
//                                   (strict and points variants; with both, the bounded lowering too), written to <out>
//   --synthetic-keys <outdir>       writes identity files (the .gxmkey format) of a few synthetic keys, one or more per
//                                   family, built from hand-encoded microcode and draws: the bank builder's own tests
//                                   run the whole pipeline on them (no game data)
//   --check-bank <bank> <keys>      opens <bank> with BankView against this build's identity, looks up every key of
//                                   <keys> ("vertex <hex>" / "fragment <hex>" lines) and the five synthetic programs
//
// <key> is a .gxmkey identity file (host_common/gxm_identities.h: the "key:" line is read) or the key's canonical bytes
// as hex (program_keys.h key_hex). The identity-file parsing here is the one line; the builder checks the rest of the
// file's fields itself.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>

#include "gxm/m17/bank_format.h"
#include "gxm/m17/fixed_vertex_cg.h"
#include "gxm/m17/native_cg_fragment.h"
#include "gxm/m17/nv2a_vertex_cg.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/stage_cg.h"
#include "gxm/m17/uniform_plan.h"

namespace {

using namespace rhi::gxm::m17;
using Bytes = std::vector<uint8_t>;

struct Failure {
    std::string what;
};

[[noreturn]] void fail(const std::string& what) { throw Failure{what}; }

Bytes read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) fail("cannot read " + path.string());
    return Bytes(std::istreambuf_iterator<char>(input), {});
}

void write_file(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output.write(text.data(), std::streamsize(text.size()))) fail("cannot write " + path.string());
}

std::string trim(const std::string& text) {
    size_t begin = 0, end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

// A key argument: an existing file is an identity file (its "key:" line), anything else is the key's hex.
Bytes key_bytes_of(const std::string& argument) {
    std::string hex = argument;
    std::error_code error;
    if (std::filesystem::is_regular_file(argument, error)) {
        const Bytes content = read_file(argument);
        std::istringstream lines(std::string(content.begin(), content.end()));
        std::string line;
        hex.clear();
        while (std::getline(lines, line)) {
            line = trim(line);
            if (line.rfind("key:", 0) == 0) { hex = trim(line.substr(4)); break; }
        }
        if (hex.empty()) fail(argument + ": no key: line");
    }
    Bytes bytes;
    if (!parse_key_hex(hex, bytes) || bytes.empty()) fail("not a key in hex: " + hex.substr(0, 40));
    return bytes;
}

bool is_vertex_family(uint8_t family) {
    return family == uint8_t(Family::Nv2aVertex) || family == uint8_t(Family::FixedVertex);
}

const char* family_name(uint8_t family) {
    switch (family) {
        case uint8_t(Family::Nv2aVertex): return "nv2a-vertex";
        case uint8_t(Family::FixedVertex): return "fixed-vertex";
        case uint8_t(Family::Combiner): return "combiner";
        case uint8_t(Family::Stage): return "stage";
    }
    return "unknown";
}

// The snapshot build_nv2a_vertex_cg reads the program from. The Cg wrapper declares all sixteen inputs and the whole
// constant file whatever the limits say (nv2a_vertex_cg.cpp), so these are the limits of xd3d8's creation path
// (libs/xd3d8/src/shaders.cpp) without a declaration.
std::shared_ptr<const rhi::VertexProgramSnapshot> snapshot_of(const std::vector<uint32_t>& words) {
    xshader::VertexGlslLimits limits;
    limits.constants = 192;
    limits.relative_constants = true;
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    if (!snapshot) fail("vertex program: " + (reason.empty() ? std::string("not supported") : reason));
    return snapshot;
}

struct Emitted {
    std::string source;
    std::string profile;
    std::string family;
};

Emitted emit_key(const Bytes& bytes) {
    if (bytes.empty()) fail("empty key");
    Emitted out;
    out.family = family_name(bytes[0]);
    if (is_vertex_family(bytes[0])) {
        VertexProgramKey key;
        if (!decode_key(bytes, key)) fail("not a complete vertex key");
        out.profile = "sce_vp_psp2";
        if (key.family == Family::FixedVertex) {
            out.source = build_fixed_vertex_cg(key.fixed);
        } else {
            std::string reason;
            const auto snapshot = snapshot_of(key.xvs);
            // The key's lowering is the emitter's arithmetic (Native: spec M27-D2).
            const xshader::VertexArithmetic arithmetic =
                key.lowering == Lowering::Native ? xshader::VertexArithmetic::Native :
                key.lowering == Lowering::Bounded ? xshader::VertexArithmetic::Bounded : xshader::VertexArithmetic::Strict;
            out.source = build_nv2a_vertex_cg(*snapshot, arithmetic, key.points, reason);
            if (out.source.empty()) fail("NV2A vertex Cg: " + (reason.empty() ? std::string("empty") : reason));
        }
        if (out.source.empty()) fail("the emitter wrote nothing for this key");
        return out;
    }
    FragmentProgramKey key;
    if (!decode_key(bytes, key)) fail("not a complete fragment key");
    out.profile = "sce_fp_psp2";
    std::string reason;
    if (key.family == Family::Combiner) {
        out.source = build_native_cg_fragment(key, &reason);
    } else {
        build_native_cg_stage(key, out.source, reason);
    }
    if (out.source.empty()) fail(std::string(family_name(bytes[0])) + " Cg: " + (reason.empty() ? "empty" : reason));
    return out;
}

// ---- commands ----

int command_identity() {
    const BuildIdentity identity = current_build_identity();
    std::printf("emitter-sha256 %s\nformat %u\nfast-vertex-lowering %u\ncg-options-mask %u\n",
                digest_hex(identity.emitter_sha256).c_str(), identity.format, identity.fast_vertex_lowering,
                identity.cg_options_mask);
    return 0;
}

int command_synthetic_list() {
    for (size_t i = 0; i < kSyntheticProgramCount; ++i) {
        const auto program = SyntheticProgram(i);
        const SyntheticSource source = synthetic_source(program);
        std::printf("%s %s %s\n", synthetic_name(program), source.path, source.profile);
    }
    return 0;
}

int command_emit(const std::string& key_argument, const std::string& out_path) {
    const Emitted emitted = emit_key(key_bytes_of(key_argument));
    write_file(out_path, emitted.source);
    std::printf("family %s\nprofile %s\n", emitted.family.c_str(), emitted.profile.c_str());
    return 0;
}

int command_describe(const std::string& key_argument) {
    const Bytes bytes = key_bytes_of(key_argument);
    const Emitted emitted = emit_key(bytes);   // refuses a key that has no program
    std::printf("family %s\nprofile %s\n", emitted.family.c_str(), emitted.profile.c_str());
    if (is_vertex_family(bytes[0])) {
        VertexProgramKey key;
        decode_key(bytes, key);
        if (key.family == Family::FixedVertex) {
            // The block the program declares is the prefix of VertexUniforms it reads (fixed_vertex_cg.h); the
            // reflection check compares every uniform the compiler kept with these offsets. A pre-transformed
            // program has no uniforms.
            if (key.fixed.mode == rhi::VertexMode::FixedFunction)
                for (const VertexUniformField& field : vertex_uniform_fields())
                    std::printf("uniform %s %zu %u\n", field.name, field.offset, field.rows * 16);
            std::printf("attributes-read %u\n", fixed_vertex_attributes_read(key.fixed));
        }
        return 0;
    }
    FragmentProgramKey key;
    decode_key(bytes, key);
    const std::vector<FieldRef> layout = fragment_layout(key);
    for (const FieldRef& field : layout)
        std::printf("uniform %s %u %u\n", field_name(field).c_str(), unsigned(field.offset), unsigned(field.size));
    std::printf("block-bytes %zu\n", fragment_layout_bytes(layout));
    return 0;
}

uint32_t word_at(const Bytes& bytes, size_t at) {
    return uint32_t(bytes[at]) | uint32_t(bytes[at + 1]) << 8 | uint32_t(bytes[at + 2]) << 16 |
           uint32_t(bytes[at + 3]) << 24;
}

// The XVS scan of tools/gxm/vertex_bank_tool.cpp (M16-D8): every dword-aligned word whose low half is 0x2078 and whose
// high half is a non-zero instruction count starts a candidate of 1 + 4 * count words. A candidate is kept when the
// M17 emitter takes it (strict, so a program the game can draw has its bank entry); the rest are other data that
// happens to look like a header, or a program the emitter cannot lower. Each is counted and named on stderr.
int command_scan_xbe(const std::string& xbe_path, const std::string& out_path, bool both_lowerings) {
    const Bytes bytes = read_file(xbe_path);
    if (bytes.size() < 4 || std::string(bytes.begin(), bytes.begin() + 4) != "XBEH") fail("input is not an XBE");
    std::set<std::vector<uint32_t>> seen;
    std::ostringstream keys;
    size_t programs = 0, rejected = 0, variants_refused = 0;
    for (size_t at = 4; at + 4 <= bytes.size(); at += 4) {
        const uint32_t header = word_at(bytes, at);
        if ((header & 0xFFFF) != 0x2078 || !(header >> 16)) continue;
        const size_t length = 1 + 4 * size_t(header >> 16);
        if (length > (bytes.size() - at) / 4) continue;
        std::vector<uint32_t> words(length);
        for (size_t i = 0; i < length; ++i) words[i] = word_at(bytes, at + i * 4);
        if (!seen.insert(words).second) continue;

        std::shared_ptr<const rhi::VertexProgramSnapshot> snapshot;
        std::string reason;
        xshader::VertexGlslLimits limits;
        limits.constants = 192;
        limits.relative_constants = true;
        snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
        if (snapshot) build_nv2a_vertex_cg(*snapshot, xshader::VertexArithmetic::Strict, false, reason);
        if (!snapshot || !reason.empty()) {
            ++rejected;
            std::fprintf(stderr, "xbe scan: candidate at file offset 0x%zx (%zu words) rejected: %s\n", at, length,
                         reason.c_str());
            continue;
        }
        ++programs;
        for (const Lowering lowering : {Lowering::Strict, Lowering::Bounded}) {
            if (lowering == Lowering::Bounded && !both_lowerings) continue;
            for (const bool points : {false, true}) {
                std::string variant_reason;
                const std::string cg = build_nv2a_vertex_cg(
                    *snapshot, lowering == Lowering::Bounded ? xshader::VertexArithmetic::Bounded : xshader::VertexArithmetic::Strict,
                    points, variant_reason);
                if (cg.empty()) {
                    // A variant the emitter refuses is not in the bank; the builder's log and this count say so.
                    ++variants_refused;
                    std::fprintf(stderr, "xbe scan: program at file offset 0x%zx: %s%s variant refused: %s\n", at,
                                 lowering == Lowering::Bounded ? "bounded" : "strict", points ? " points" : "",
                                 variant_reason.c_str());
                    continue;
                }
                VertexProgramKey key;
                key.family = Family::Nv2aVertex;
                key.xvs = words;
                key.lowering = lowering;
                key.points = points;
                keys << "vertex " << key_hex(encode_key(key)) << '\n';
            }
        }
    }
    if (!programs) fail("no supported XVS programs found");
    write_file(out_path, keys.str());
    std::fprintf(stderr, "xbe scan: %zu distinct programs, %zu candidates rejected, %zu variants refused\n",
                 programs, rejected, variants_refused);
    std::printf("programs %zu\nrejected %zu\nvariants-refused %zu\n", programs, rejected, variants_refused);
    return 0;
}

// ---- synthetic keys ----

// The text of an identity file (host_common/gxm_identities.h, version 1) for `bytes`, as GxmIdentityCollector writes it.
std::string identity_text(const Bytes& bytes, const std::string& description) {
    std::ostringstream text;
    text << "jsrf-gxm-identity 1\n"
         << "family: " << family_name(bytes[0]) << '\n'
         << "key: " << key_hex(bytes) << '\n'
         << "state: both\n"
         << "fast-vertex-lowering: " << current_build_identity().fast_vertex_lowering << '\n'
         << "levers:\n"
         << "description: " << description << '\n';
    return text.str();
}

// XVS programs encoded by hand with the field layout of tests/xshader/microcode_builder.h (facts note section 3). They
// are not game microcode.
//   static:    mov oD0, c1 ; mov oT0.xy, v2 ; mov oPos, v0 (END)
//   relative:  arl a0, v15 ; mov oD0, c[a0 + 0] ; mov oPos, v0 (END)
const std::vector<uint32_t> kStaticProgram = {
    0x00032078, 0x00000000, 0x002C201B, 0x0C36086C, 0x1000FF98, 0x00000000, 0x0020041B, 0x0836086C,
    0x1000CFC8, 0x00000000, 0x0020001B, 0x0836086C, 0x1000FF81};
const std::vector<uint32_t> kRelativeProgram = {
    0x00032078, 0x00000000, 0x01A01E1B, 0x0836086C, 0x10000FF8, 0x00000000, 0x002C001B, 0x0C36086C,
    0x1000FF9A, 0x00000000, 0x0020001B, 0x0836086C, 0x1000FF81};

int command_synthetic_keys(const std::string& out_dir) {
    std::filesystem::create_directories(out_dir);
    std::vector<std::pair<Bytes, std::string>> keys;
    const auto nv2a = [&](const std::vector<uint32_t>& words, Lowering lowering, bool points, const char* what) {
        VertexProgramKey key;
        key.family = Family::Nv2aVertex;
        key.xvs = words;
        key.lowering = lowering;
        key.points = points;
        keys.emplace_back(encode_key(key), what);
    };
    nv2a(kStaticProgram, Lowering::Strict, false, "synthetic NV2A program, static constants, strict");
    nv2a(kStaticProgram, Lowering::Strict, true, "synthetic NV2A program, static constants, strict, points");
    nv2a(kStaticProgram, Lowering::Bounded, false, "synthetic NV2A program, static constants, bounded");
    nv2a(kRelativeProgram, Lowering::Strict, false, "synthetic NV2A program, relative addressing, strict");

    VertexProgramKey fixed;
    fixed.family = Family::FixedVertex;
    fixed.fixed.mode = rhi::VertexMode::FixedFunction;
    fixed.fixed.lighting = true;
    fixed.fixed.tex_source[1] = rhi::TexSource::UV1;
    fixed.fixed.tex_matrix[0] = true;
    keys.emplace_back(encode_key(fixed), "synthetic fixed-function program, lit, texture matrix");
    fixed.fixed = FixedVertexKey{};
    fixed.fixed.mode = rhi::VertexMode::PreTransformed;
    keys.emplace_back(encode_key(fixed), "synthetic pre-transformed program");

    // One combiner stage: texture 0 times c0 into R0, as tests/rhi/test_gxm_native_cg_fragment.cpp's textured().
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.program.combiner_textures = 1;
    draw.combiner.stage_count = 1;
    draw.combiner.texture_modes[0] = 1;
    draw.combiner.rgb_inputs[0] = 0x08010000;
    draw.combiner.rgb_outputs[0] = 0x00000C00;
    draw.combiner.alpha_inputs[0] = 0x18100000;
    draw.combiner.alpha_outputs[0] = 0x00000C00;
    FragmentProgramKey combiner;
    combiner.family = Family::Combiner;
    combiner.combiner = rhi::gles2::make_combiner_key(draw);
    keys.emplace_back(encode_key(combiner), "synthetic combiner program, one textured stage");

    // The stage family: texture * diffuse, with and without a certified alpha compare.
    rhi::ProgramKey program;
    program.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                         rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    for (const rhi::CompareFunc alpha : {rhi::CompareFunc::Always, rhi::CompareFunc::Greater}) {
        FragmentProgramKey stage;
        stage.family = Family::Stage;
        stage.stage = rhi::gles2::make_stage_key(program);
        stage.certified_alpha = alpha;
        stage.stage.values.back() = uint8_t(alpha);
        keys.emplace_back(encode_key(stage), alpha == rhi::CompareFunc::Always
                                                 ? "synthetic stage program, texture times diffuse"
                                                 : "synthetic stage program, alpha test Greater");
    }

    for (const auto& [bytes, description] : keys) {
        char name[32];
        std::snprintf(name, sizeof name, "%016llx.gxmkey", static_cast<unsigned long long>(hash_bytes(bytes)));
        write_file(std::filesystem::path(out_dir) / name, identity_text(bytes, description));
        std::printf("%s %s\n", name, family_name(bytes[0]));
    }
    return 0;
}

int command_check_bank(const std::string& bank_path, const std::string& keys_path) {
    Bytes file = read_file(bank_path);
    // BankView needs the file 16-byte aligned in memory (bank_format.h): a vector of aligned blocks.
    std::vector<uint64_t> storage((file.size() + 7) / 8 + 2);
    uint8_t* aligned = reinterpret_cast<uint8_t*>(storage.data());
    while (reinterpret_cast<uintptr_t>(aligned) % kBankAlignment) ++aligned;
    std::copy(file.begin(), file.end(), aligned);
    std::string why;
    const auto view = BankView::open(ByteView{aligned, file.size()}, current_build_identity(), why);
    if (!view) fail("bank refused: " + why);

    const Bytes list = read_file(keys_path);
    std::istringstream lines(std::string(list.begin(), list.end()));
    std::string line;
    size_t found = 0;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (line.empty()) continue;
        const size_t space = line.find(' ');
        if (space == std::string::npos) fail("bad key line: " + line);
        const std::string kind = line.substr(0, space);
        Bytes key_bytes;
        if (!parse_key_hex(trim(line.substr(space + 1)), key_bytes)) fail("bad key hex: " + line);
        BankProgram program;
        if (kind == "vertex") {
            VertexProgramKey key;
            if (!decode_key(key_bytes, key)) fail("undecodable vertex key: " + line);
            program = view->lookup(key);
        } else if (kind == "fragment") {
            FragmentProgramKey key;
            if (!decode_key(key_bytes, key)) fail("undecodable fragment key: " + line);
            program = view->lookup(key);
        } else {
            fail("unknown key kind: " + kind);
        }
        if (!program.gxp || !program.size) fail("key not in the bank: " + line.substr(0, 60));
        if (reinterpret_cast<uintptr_t>(program.gxp) % kBankAlignment) fail("unaligned GXP: " + line.substr(0, 60));
        ++found;
    }
    for (size_t i = 0; i < kSyntheticProgramCount; ++i)
        if (!view->synthetic(SyntheticProgram(i))) fail(std::string("synthetic program missing: ") + synthetic_name(SyntheticProgram(i)));
    std::printf("bank ok\nentries %zu\nlooked-up %zu\n", view->entry_count(), found);
    return 0;
}

int usage() {
    std::fputs(
        "usage: gxm_emit_tool --identity\n"
        "       gxm_emit_tool --synthetic-list\n"
        "       gxm_emit_tool --emit <key-file|hex> <out.cg>\n"
        "       gxm_emit_tool --describe <key-file|hex>\n"
        "       gxm_emit_tool --scan-xbe <default.xbe> <out-keys> [--lowering strict|both]\n"
        "       gxm_emit_tool --synthetic-keys <outdir>\n"
        "       gxm_emit_tool --check-bank <bank> <keys-file>\n", stderr);
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty()) return usage();
    try {
        const std::string& command = args[0];
        if (command == "--identity" && args.size() == 1) return command_identity();
        if (command == "--synthetic-list" && args.size() == 1) return command_synthetic_list();
        if (command == "--emit" && args.size() == 3) return command_emit(args[1], args[2]);
        if (command == "--describe" && args.size() == 2) return command_describe(args[1]);
        if (command == "--scan-xbe" && (args.size() == 3 || args.size() == 5)) {
            bool both = false;
            if (args.size() == 5) {
                if (args[3] != "--lowering" || (args[4] != "strict" && args[4] != "both")) return usage();
                both = args[4] == "both";
            }
            return command_scan_xbe(args[1], args[2], both);
        }
        if (command == "--synthetic-keys" && args.size() == 2) return command_synthetic_keys(args[1]);
        if (command == "--check-bank" && args.size() == 3) return command_check_bank(args[1], args[2]);
        return usage();
    } catch (const Failure& failure) {
        std::fprintf(stderr, "%s\n", failure.what.c_str());
        return 1;
    }
}
