// Which parts of a draw Prepare makes again (device/prepare_parts.h): every one of the 274 state words is named with
// the parts it touches, every kind of call record with how what it changes reaches Prepare, and the rule that a part is
// made again when a word of its marked it or an input of its other than the words differs.
#include <stdint.h>
#include <string.h>

#include <random>
#include <string>

#include "doctest.h"
#include "options.h"
#include "prepare_parts.h"
#include "../../calls/records.h"
#include "counters.h"

using namespace jet2::device;

namespace {

// What touches a word.
constexpr uint32_t KEY = kPartPixelKey, CONSTANTS = kPartPixelConstants, STATE = kPartFixedState, ALL = kAllParts;
constexpr uint32_t NONE = 0;   // read by what is made for every draw, or not at all

struct Named {
    const char * name;
    uint32_t parts;
};

// The render states by the numbers of Jet2's host/xd3d.h, in order. "unnamed": xd3d.h has no name for the number.
const Named kRender[] = {
    {"PSALPHAINPUTS0", KEY}, {"PSALPHAINPUTS1", KEY}, {"PSALPHAINPUTS2", KEY}, {"PSALPHAINPUTS3", KEY},
    {"PSALPHAINPUTS4", KEY}, {"PSALPHAINPUTS5", KEY}, {"PSALPHAINPUTS6", KEY}, {"PSALPHAINPUTS7", KEY},
    {"PSFINALABCD", KEY}, {"PSFINALEFG", KEY},
    {"PSCONSTANT0_0", CONSTANTS}, {"PSCONSTANT0_1", CONSTANTS}, {"PSCONSTANT0_2", CONSTANTS},
    {"PSCONSTANT0_3", CONSTANTS}, {"PSCONSTANT0_4", CONSTANTS}, {"PSCONSTANT0_5", CONSTANTS},
    {"PSCONSTANT0_6", CONSTANTS}, {"PSCONSTANT0_7", CONSTANTS},
    {"PSCONSTANT1_0", CONSTANTS}, {"PSCONSTANT1_1", CONSTANTS}, {"PSCONSTANT1_2", CONSTANTS},
    {"PSCONSTANT1_3", CONSTANTS}, {"PSCONSTANT1_4", CONSTANTS}, {"PSCONSTANT1_5", CONSTANTS},
    {"PSCONSTANT1_6", CONSTANTS}, {"PSCONSTANT1_7", CONSTANTS},
    {"PSALPHAOUTPUTS0", KEY}, {"PSALPHAOUTPUTS1", KEY}, {"PSALPHAOUTPUTS2", KEY}, {"PSALPHAOUTPUTS3", KEY},
    {"PSALPHAOUTPUTS4", KEY}, {"PSALPHAOUTPUTS5", KEY}, {"PSALPHAOUTPUTS6", KEY}, {"PSALPHAOUTPUTS7", KEY},
    {"PSRGBINPUTS0", KEY}, {"PSRGBINPUTS1", KEY}, {"PSRGBINPUTS2", KEY}, {"PSRGBINPUTS3", KEY},
    {"PSRGBINPUTS4", KEY}, {"PSRGBINPUTS5", KEY}, {"PSRGBINPUTS6", KEY}, {"PSRGBINPUTS7", KEY},
    {"unnamed42", ALL}, {"PSFINALCONSTANT0", CONSTANTS}, {"PSFINALCONSTANT1", CONSTANTS},
    {"PSRGBOUTPUTS0", KEY}, {"PSRGBOUTPUTS1", KEY}, {"PSRGBOUTPUTS2", KEY}, {"PSRGBOUTPUTS3", KEY},
    {"PSRGBOUTPUTS4", KEY}, {"PSRGBOUTPUTS5", KEY}, {"PSRGBOUTPUTS6", KEY}, {"PSRGBOUTPUTS7", KEY},
    {"PSCOMBINERCOUNT", KEY}, {"unnamed54", ALL}, {"PSDOTMAPPING", KEY}, {"PSINPUTTEXTURE", KEY},
    {"ZFUNC", STATE}, {"ALPHAFUNC", KEY}, {"ALPHABLENDENABLE", STATE}, {"ALPHATESTENABLE", KEY},
    {"ALPHAREF", CONSTANTS}, {"SRCBLEND", STATE}, {"DESTBLEND", STATE}, {"ZWRITEENABLE", STATE},
    {"DITHERENABLE", ALL}, {"SHADEMODE", ALL}, {"COLORWRITEENABLE", STATE}, {"STENCILZFAIL", STATE},
    {"STENCILPASS", STATE}, {"STENCILFUNC", STATE}, {"STENCILREF", STATE}, {"STENCILMASK", STATE},
    {"STENCILWRITEMASK", STATE}, {"BLENDOP", STATE}, {"BLENDCOLOR", STATE},
    {"unnamed76", ALL}, {"unnamed77", ALL}, {"unnamed78", ALL}, {"unnamed79", ALL}, {"unnamed80", ALL},
    {"unnamed81", ALL},
    {"FOGENABLE", KEY}, {"FOGTABLEMODE", KEY}, {"FOGSTART", CONSTANTS}, {"FOGEND", CONSTANTS},
    {"FOGDENSITY", CONSTANTS}, {"RANGEFOGENABLE", NONE},
    {"unnamed88", ALL}, {"unnamed89", ALL}, {"unnamed90", ALL}, {"unnamed91", ALL},
    {"LIGHTING", NONE}, {"SPECULARENABLE", KEY}, {"LOCALVIEWER", NONE}, {"COLORVERTEX", NONE},
    {"unnamed96", ALL}, {"unnamed97", ALL}, {"unnamed98", ALL}, {"unnamed99", ALL},
    {"SPECULARMATERIALSOURCE", NONE}, {"DIFFUSEMATERIALSOURCE", NONE}, {"AMBIENTMATERIALSOURCE", NONE},
    {"EMISSIVEMATERIALSOURCE", NONE}, {"unnamed104", ALL}, {"AMBIENT", NONE},
    {"unnamed106", ALL}, {"unnamed107", ALL}, {"unnamed108", ALL}, {"unnamed109", ALL}, {"unnamed110", ALL},
    {"unnamed111", ALL}, {"unnamed112", ALL}, {"unnamed113", ALL}, {"unnamed114", ALL}, {"unnamed115", ALL},
    {"unnamed116", ALL},
    {"PSTEXTUREMODES", KEY}, {"VERTEXBLEND", ALL}, {"FOGCOLOR", CONSTANTS}, {"FILLMODE", STATE},
    {"BACKFILLMODE", ALL}, {"TWOSIDEDLIGHTING", ALL}, {"NORMALIZENORMALS", NONE}, {"ZENABLE", STATE},
    {"STENCILENABLE", STATE}, {"STENCILFAIL", STATE}, {"FRONTFACE", ALL}, {"CULLMODE", STATE},
    {"TEXTUREFACTOR", CONSTANTS}, {"ZBIAS", NONE}, {"LOGICOP", ALL}, {"EDGEANTIALIAS", ALL},
    {"MULTISAMPLEANTIALIAS", ALL}, {"MULTISAMPLEMASK", ALL}, {"MULTISAMPLEMODE", ALL},
    {"MULTISAMPLERTMODE", ALL}, {"SHADOWFUNC", ALL}, {"LINEWIDTH", ALL}, {"DXT1NOISE", ALL},
    {"YUVENABLE", ALL}, {"OCCLUSIONCULL", ALL}, {"STENCILCULL", ALL}, {"ROPZCMPALWAYSREAD", ALL},
    {"ROPZREAD", ALL}, {"DONOTCULLUNCOMPRESSED", ALL},
};

// The texture stage states of one stage. SAMPLER stands for the stage's own sampler bit.
constexpr uint32_t SAMPLER = 0x10000;
const Named kStage[] = {
    {"ADDRESSU", SAMPLER}, {"ADDRESSV", SAMPLER}, {"ADDRESSW", SAMPLER}, {"MAGFILTER", SAMPLER},
    {"MINFILTER", SAMPLER}, {"MIPFILTER", SAMPLER}, {"MIPMAPLODBIAS", SAMPLER}, {"MAXMIPLEVEL", ALL},
    {"MAXANISOTROPY", SAMPLER}, {"COLORKEYOP", ALL}, {"COLORSIGN", ALL}, {"ALPHAKILL", KEY},
    {"COLOROP", KEY}, {"COLORARG0", KEY}, {"COLORARG1", KEY}, {"COLORARG2", KEY}, {"ALPHAOP", KEY},
    {"ALPHAARG0", KEY}, {"ALPHAARG1", KEY}, {"ALPHAARG2", KEY}, {"RESULTARG", KEY},
    {"TEXTURETRANSFORMFLAGS", KEY}, {"BUMPENVMAT00", CONSTANTS}, {"BUMPENVMAT01", CONSTANTS},
    {"BUMPENVMAT11", CONSTANTS}, {"BUMPENVMAT10", CONSTANTS}, {"BUMPENVLSCALE", CONSTANTS},
    {"BUMPENVLOFFSET", CONSTANTS}, {"TEXCOORDINDEX", NONE}, {"BORDERCOLOR", SAMPLER}, {"COLORKEYCOLOR", ALL},
    {"unnamed31", ALL},
};

}  // namespace

TEST_CASE("prepare parts: every state word is named with the parts it touches") {
    static_assert(sizeof kRender / sizeof *kRender == 146, "the render states");
    static_assert(sizeof kStage / sizeof *kStage == 32, "the states of a stage");
    for (uint32_t word = 0; word < 146; word++) {
        CAPTURE(kRender[word].name);
        CHECK(kWordParts[word] == kRender[word].parts);
    }
    for (uint32_t stage = 0; stage < 4; stage++)
        for (uint32_t state = 0; state < 32; state++) {
            CAPTURE(stage);
            CAPTURE(kStage[state].name);
            const uint32_t parts = kStage[state].parts;
            CHECK(kWordParts[146 + stage * 32 + state] == (parts == SAMPLER ? kPartSampler0 << stage : parts));
        }
}

TEST_CASE("prepare parts: every kind of call record says how what it changes reaches Prepare") {
    using jet2::calls::RecordType;
    enum Reach {
        kWords,        // the words it carries mark their parts (kWordParts)
        kCompared,     // Prepare compares what it changes with what a part was made from
        kEveryDraw,    // what it changes is read for every draw
        kMarks,        // it marks a part
        kNoInput,      // Prepare reads nothing it changes
    };
    const struct { RecordType type; const char * name; Reach reach; } kRecords[] = {
        {RecordType::kContext, "context", kEveryDraw},               // the overlays' action
        {RecordType::kDrawVertices, "draw vertices", kCompared},     // DrawPlaced's temporary fog: noFog
        {RecordType::kDrawIndexedVertices, "draw indexed", kCompared},
        {RecordType::kDrawVerticesUP, "draw vertices up", kCompared},
        {RecordType::kBegin, "begin", kNoInput},
        {RecordType::kVertexData2f, "vertex data 2f", kMarks},       // the header's vertex data
        {RecordType::kVertexData4f, "vertex data 4f", kMarks},
        {RecordType::kEnd, "end", kCompared},
        {RecordType::kSetTransform, "transform", kEveryDraw},
        {RecordType::kSetTexture, "texture", kEveryDraw},
        {RecordType::kSetStreamSource, "stream source", kEveryDraw},
        {RecordType::kSetIndices, "indices", kEveryDraw},
        {RecordType::kSetVertexShader, "vertex shader", kMarks},     // the fixed pipeline's default vertex data
        {RecordType::kSetVertexShaderConstant, "vertex constants", kEveryDraw},
        {RecordType::kSetShaderConstantMode, "constant mode", kEveryDraw},
        {RecordType::kSetLight, "light", kEveryDraw},
        {RecordType::kLightEnable, "light enable", kEveryDraw},
        {RecordType::kSetMaterial, "material", kEveryDraw},
        {RecordType::kSetViewport, "viewport", kCompared},
        {RecordType::kClear, "clear", kNoInput},
        {RecordType::kBackdrop, "backdrop", kCompared},
        {RecordType::kEndScene, "end scene", kCompared},             // the targets' epoch
        {RecordType::kPixelShader, "pixel shader", kCompared},       // and its words as state words
        {RecordType::kLockVertexBuffer, "lock", kNoInput},
        {RecordType::kDrawIndexedVerticesUP, "draw indexed up", kCompared},
        {RecordType::kBindTargets, "bind targets", kCompared},
        {RecordType::kPresentFrame, "present", kCompared},           // the targets' epoch
        {RecordType::kFrameFlags, "frame flags", kNoInput},
        {RecordType::kTicks, "ticks", kNoInput},
        {RecordType::kShrinkScene, "shrink scene", kEveryDraw},      // the target's jet2_blurred
        {RecordType::kBoostPicture, "boost picture", kCompared},     // a texture or target made for it
        {RecordType::kReleaseSurface, "release surface", kEveryDraw},   // a stage whose texture it was has none
        // M33's one record a flush: its word runs as state words, its texture runs as SetTexture (read every draw)
        {RecordType::kStateRuns, "state runs", kWords},
        // M48's mesh: its stream and indices as their own records, its draw as draw indexed
        {RecordType::kDrawMesh, "draw mesh", kCompared},
        // M73's repeats: the marks around a kept object change nothing; a repeat plays its records as those records, with
        // matrices of its own as transforms
        {RecordType::kKeepBegin, "keep begin", kNoInput},
        {RecordType::kKeepEnd, "keep end", kNoInput},
        {RecordType::kRepeat, "repeat", kEveryDraw},
    };
    static_assert(sizeof kRecords / sizeof *kRecords == jet2::calls::kRecordTypeCount - 1, "a record without its reach");
    uint64_t seen = 0;
    for (const auto & record : kRecords) {
        CAPTURE(record.name);
        const uint64_t bit = uint64_t(1) << static_cast<uint32_t>(record.type);
        CHECK_FALSE((seen & bit));   // each once
        seen |= bit;
    }
}

TEST_CASE("prepare parts: a run of changed words marks the parts its words touch, and only those") {
    PreparedParts parts;
    CHECK(parts.marked() == kAllParts);   // nothing was made yet
    parts.take_all();
    CHECK(parts.marked() == 0);
    parts.words_changed(62, 3);           // SRCBLEND, DESTBLEND, ZWRITEENABLE
    CHECK(parts.marked() == kPartFixedState);
    parts.words_changed(146 + 32 + 3, 1); // stage 1's MAGFILTER
    CHECK(parts.marked() == (kPartFixedState | (kPartSampler0 << 1)));
    parts.words_changed(92, 1);           // LIGHTING: made for every draw
    CHECK(parts.marked() == (kPartFixedState | (kPartSampler0 << 1)));
    parts.words_changed(61, 2);           // ALPHAREF, SRCBLEND
    CHECK(parts.marked() == (kPartPixelConstants | kPartFixedState | (kPartSampler0 << 1)));
    parts.take_all();
    parts.words_changed(0, 274);
    CHECK(parts.marked() == ((kPartPixelKey | kPartPixelConstants | kPartFixedState | (15 * kPartSampler0)) | kAllParts));
}

TEST_CASE("prepare parts: a part is made again when marked, or when an input other than the words differs") {
    PreparedParts parts;
    uint32_t key[6] = {1, 2, 0, 0, 0, 0};
    CHECK(parts.pixel_key(key));         // never made
    CHECK_FALSE(parts.pixel_key(key));   // the same
    parts.words_changed(53, 1);          // PSCOMBINERCOUNT
    CHECK(parts.pixel_key(key));         // marked
    CHECK_FALSE(parts.pixel_key(key));   // and the mark is taken
    key[5] = 1;
    CHECK(parts.pixel_key(key));         // an input differs
    CHECK_FALSE(parts.pixel_key(key));
    parts.pixel_key_failed();            // the shader could not be made: next time again
    CHECK(parts.pixel_key(key));

    uint32_t geometry[12] = {};
    CHECK(parts.geometry(geometry));
    CHECK_FALSE(parts.geometry(geometry));
    geometry[11] = 0x1000;               // the last word too
    CHECK(parts.geometry(geometry));
    CHECK_FALSE(parts.geometry(geometry));
    parts.changed(kPartGeometry);        // a scene target made or let go
    CHECK(parts.geometry(geometry));

    uint32_t scales[16] = {};
    CHECK(parts.pixel_constants(scales));
    CHECK_FALSE(parts.pixel_constants(scales));
    scales[15] = 0x3f800000;
    CHECK(parts.pixel_constants(scales));

    CHECK(parts.fixed_state(3));
    CHECK_FALSE(parts.fixed_state(3));
    CHECK(parts.fixed_state(7));
    parts.words_changed(146 + 3 * 32 + 3, 1);   // a sampler word of stage 3 does not touch it
    CHECK_FALSE(parts.fixed_state(7));

    // each stage by itself, and only when asked: a stage without a texture keeps its mark
    CHECK(parts.sampler(0, 1));
    CHECK_FALSE(parts.sampler(0, 1));
    CHECK(parts.sampler(0, 2));
    parts.words_changed(146 + 2 * 32 + 4, 1);   // stage 2's MINFILTER
    CHECK_FALSE(parts.sampler(0, 2));
    CHECK(parts.sampler(2, 0));
    CHECK_FALSE(parts.sampler(2, 0));
    CHECK(parts.sampler(3, 0));                 // marked since the start, asked only now
}

TEST_CASE("prepare parts: the header is copied to a constants buffer only when its part was made since") {
    PreparedParts parts;
    uint32_t geometry[12] = {};
    CHECK(parts.geometry(geometry));
    CHECK(parts.copy_screen(true));
    CHECK_FALSE(parts.copy_screen(true));
    CHECK(parts.copy_screen(false));      // the fixed pipeline's buffer has its own
    CHECK_FALSE(parts.copy_screen(false));
    geometry[0] = 1;
    CHECK(parts.geometry(geometry));
    CHECK(parts.copy_screen(false));
    CHECK(parts.copy_screen(true));

    CHECK(parts.copy_defaults(true));     // marked since the start
    CHECK_FALSE(parts.copy_defaults(true));
    CHECK(parts.copy_defaults(false));
    CHECK_FALSE(parts.copy_defaults(false));
    parts.changed(kPartDefaults);
    CHECK(parts.copy_defaults(false));    // the mark is taken here
    CHECK(parts.copy_defaults(true));     // and the other buffer still learns of it
    CHECK_FALSE(parts.copy_defaults(true));
}

TEST_CASE("prepare parts: the census counts the draws prepared and each part made again") {
    PreparedParts parts;
    const uint32_t key[6] = {}, geometry[12] = {}, scales[16] = {};
    for (int draw = 0; draw < 3; draw++) {
        parts.prepared_a_draw();
        parts.pixel_key(key);
        parts.pixel_constants(scales);
        parts.sampler(0, 0);
        parts.sampler(1, 0);
        parts.fixed_state(0);
        parts.geometry(geometry);
        parts.copy_defaults(true);
    }
    CHECK(parts.census.prepared == 3);
    CHECK(parts.census.made[kCensusPixelKey] == 1);
    CHECK(parts.census.made[kCensusPixelConstants] == 1);
    CHECK(parts.census.made[kCensusSamplers] == 2);
    CHECK(parts.census.made[kCensusFixedState] == 1);
    CHECK(parts.census.made[kCensusGeometry] == 1);
    CHECK(parts.census.made[kCensusDefaults] == 1);
}

TEST_CASE("prepare parts: the mode is the option --prepare, parts until it is named") {
    Options options;
    CHECK(options.prepare == PrepareMode::kParts);
    CHECK(apply_option(options, "--prepare", "full"));
    CHECK(options.prepare == PrepareMode::kFull);
    CHECK(apply_option(options, "--prepare", "check"));
    CHECK(options.prepare == PrepareMode::kCheck);
    CHECK_FALSE(apply_option(options, "--prepare", "yes"));
    CHECK(options.prepare == PrepareMode::kCheck);
    CHECK(apply_option(options, "--prepare", "parts"));
    CHECK(options.prepare == PrepareMode::kParts);
    CHECK(std::string(prepare_mode_name(PrepareMode::kCheck)) == "check");
}

namespace {

// gpu::Draw's members (Jet2's host/gpu.h), as far as the comparison looks at them.
struct FakeSampler {
    uint8_t filter[8];
    float values[6];
};
struct FakeState {
    uint8_t bytes[24];
};
struct FakeDraw {
    void * colour;
    void * depth;
    void * textures[4];
    FakeSampler samplers[4];
    float viewport[4];
    int32_t scissor[4];
    void * vertexShader, * pixelShader;
    FakeState state;
    float blendFactor[4];
    uint8_t stencilRef;
    const void * vertexConstants;
    uint32_t vertexConstantBytes;
    const void * pixelConstants;
    uint32_t pixelConstantBytes;
    uint32_t vertexConstantsGeneration, pixelConstantsGeneration;
};
struct FakeRecord {
    FakeDraw draw;
    void * copyTo, * copyFrom;
};

std::string differs(const FakeRecord & a, const FakeRecord & b) {
    const char * field = prepared_difference(a, b);
    return field ? field : "";
}

}  // namespace

TEST_CASE("prepare parts: the comparison names the first field of a prepared draw that differs") {
    FakeRecord a;
    memset(&a, 0, sizeof a);
    FakeRecord b = a;
    CHECK(differs(a, b) == "");
    int thing = 0;
    const auto one = [&](auto change) {
        b = a;
        change(b);
        return differs(a, b);
    };
    CHECK(one([&](FakeRecord & r) { r.copyTo = &thing; }) == "copyTo");
    CHECK(one([&](FakeRecord & r) { r.copyFrom = &thing; }) == "copyFrom");
    CHECK(one([&](FakeRecord & r) { r.draw.colour = &thing; }) == "colour");
    CHECK(one([&](FakeRecord & r) { r.draw.depth = &thing; }) == "depth");
    CHECK(one([&](FakeRecord & r) { r.draw.textures[3] = &thing; }) == "textures");
    CHECK(one([&](FakeRecord & r) { r.draw.samplers[2].values[5] = 1; }) == "samplers");
    CHECK(one([&](FakeRecord & r) { r.draw.viewport[3] = 1; }) == "viewport");
    CHECK(one([&](FakeRecord & r) { r.draw.scissor[2] = 1; }) == "scissor");
    CHECK(one([&](FakeRecord & r) { r.draw.vertexShader = &thing; }) == "vertexShader");
    CHECK(one([&](FakeRecord & r) { r.draw.pixelShader = &thing; }) == "pixelShader");
    CHECK(one([&](FakeRecord & r) { r.draw.state.bytes[23] = 1; }) == "state");
    CHECK(one([&](FakeRecord & r) { r.draw.blendFactor[0] = 1; }) == "blendFactor");
    CHECK(one([&](FakeRecord & r) { r.draw.stencilRef = 1; }) == "stencilRef");
    CHECK(one([&](FakeRecord & r) { r.draw.vertexConstants = &thing; }) == "vertexConstants");
    CHECK(one([&](FakeRecord & r) { r.draw.vertexConstantBytes = 1; }) == "vertexConstantBytes");
    CHECK(one([&](FakeRecord & r) { r.draw.pixelConstants = &thing; }) == "pixelConstants");
    CHECK(one([&](FakeRecord & r) { r.draw.pixelConstantBytes = 1; }) == "pixelConstantBytes");
    CHECK(one([&](FakeRecord & r) { r.draw.vertexConstantsGeneration = 1; }) == "vertexConstantsGeneration");
    CHECK(one([&](FakeRecord & r) { r.draw.pixelConstantsGeneration = 1; }) == "pixelConstantsGeneration");

    const uint8_t x[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    uint8_t y[9];
    memcpy(y, x, sizeof y);
    CHECK(first_differing_byte(x, y, sizeof y) == -1);
    y[7] = 0;
    CHECK(first_differing_byte(x, y, sizeof y) == 7);
    CHECK(first_differing_byte(x, y, 7) == -1);
}

TEST_CASE("prepare parts: check mode says once a second how many draws it compared and how many differed") {
    PreparedParts parts;
    char line[200];
    CHECK_FALSE(parts.check_line(1000000, line, sizeof line));   // the other modes compare nothing
    parts.mode = PrepareMode::kCheck;
    parts.compared = 700;
    parts.differing = 2;
    REQUIRE(parts.check_line(1000000, line, sizeof line));
    CHECK(std::string(line) == "device: prepare check since the start: 700 compared, 2 differing");
    CHECK_FALSE(parts.check_line(1999999, line, sizeof line));
    CHECK(parts.check_line(2000000, line, sizeof line));
}

TEST_CASE("prepare parts: the device line gives the draws prepared and the parts made again, per frame") {
    jet2::device::Counters counters;
    char line[900];
    CHECK_FALSE(counters.end_frame(1000000, line, sizeof line));
    jet2::device::PrepareCensus census;
    census.prepared = 1200;
    for (int i = 0; i < jet2::device::kCensusParts; i++) census.made[i] = 20 * (i + 1);
    counters.prepare_census.add(census);
    CHECK_FALSE(counters.end_frame(1500000, line, sizeof line));
    REQUIRE(counters.end_frame(2100000, line, sizeof line));
    CHECK(std::string(line).find("; prepared 600, made again: pixel key 10, pixel constants 20, samplers 30, fixed "
                                 "state 40, geometry 50, vertex data 60") != std::string::npos);
    CHECK(counters.prepare_census.prepared == 0);
}

// The change tests that read their inputs where they lie answer as the ones that build them.

namespace {

// A change of the marks, as words written, a part marked or everything changed.
template <class Both>
void some_marks(std::mt19937 & random, Both both) {
    const unsigned roll = random() % 8;
    if (roll == 0) both([](PreparedParts & p) { p.everything_changed(); });
    else if (roll == 1) both([](PreparedParts & p) { p.changed(kPartPixelConstants); });
    else if (roll == 2) both([](PreparedParts & p) { p.changed(kPartGeometry); });
    else if (roll == 3) {
        const uint32_t first = random() % 274;
        both([first](PreparedParts & p) { p.words_changed(first, 1); });
    }
}

}  // namespace

TEST_CASE("prepare parts: pixel constants left unbuilt for a default draw answer as building them does") {
    static const uint32_t kOne = 0x3F800000u;
    std::mt19937 random(56);
    PreparedParts quick, plain;
    unsigned unbuilt = 0;
    for (int i = 0; i < 20000; i++) {
        some_marks(random, [&](auto change) { change(quick), change(plain); });
        const bool scaled = random() % 4 == 0;
        uint32_t inputs[16] = { kOne, kOne, kOne, kOne, kOne, kOne, kOne, kOne };
        // a draw that says "scaled" may still have the default words
        if (scaled && random() % 2) inputs[random() % 16] = random() % 3;
        bool made;
        if (quick.pixel_constants_unchanged(scaled)) made = false, unbuilt++;
        else made = quick.pixel_constants(inputs, !scaled);
        REQUIRE(made == plain.pixel_constants(inputs));
        REQUIRE(quick.marked() == plain.marked());
    }
    CHECK(quick.census.made[kCensusPixelConstants] == plain.census.made[kCensusPixelConstants]);
    CHECK(unbuilt > 5000);
}

TEST_CASE("prepare parts: the viewport's inputs read where they lie answer as the array of them does") {
    std::mt19937 random(57);
    PreparedParts quick, plain;
    uint32_t inputs[12] = {};
    unsigned unbuilt = 0;
    for (int i = 0; i < 20000; i++) {
        some_marks(random, [&](auto change) { change(quick), change(plain); });
        if (random() % 3 == 0) inputs[random() % 12] ^= 1u << (random() % 32);
        const uint32_t * n = inputs;
        bool made;
        if (quick.geometry_unchanged(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], n[8], n[9], n[10], n[11]))
            made = false, unbuilt++;
        else made = quick.geometry(inputs);
        REQUIRE(made == plain.geometry(inputs));
        REQUIRE(quick.marked() == plain.marked());
    }
    CHECK(unbuilt > 5000);
}

TEST_CASE("prepare parts: the vertex constants' key compared from its sources as from the array of it") {
    std::mt19937 random(58);
    uint32_t last[22] = {};
    for (int i = 0; i < 20000; i++) {
        uint32_t now[12];
        memcpy(now, last, sizeof now);
        now[11] = 0;   // the header's sixth word is zero under the screen's serial
        if (random() % 2) now[random() % 11] ^= 1u << (random() % 32);
        float reverse[4];
        memcpy(reverse, &now[7], sizeof reverse);
        const bool same = memcmp(now, last, sizeof now) == 0;
        CHECK(vertex_key_unchanged(last, now[0], now[1], now[2], now[3], now[4], now[5], now[6], reverse) == same);
        memcpy(last, now, sizeof now);
        if (random() % 16 == 0) last[11] = 1;   // a sixth header word that is not zero is never equal
    }
}
