// M52 step 0's count (profile/m52_count.h, m52_shape.h): means a frame, the runs a batch would leave, and the mesh's
// shape as the game's draw functions go through it.
#include <string>
#include <vector>

#include "doctest.h"
#include "m52_count.h"
#include "m52_shape.h"

namespace {

struct Lines {
    std::vector<std::string> said;
    static void print(const char * line, void * context) { static_cast<Lines *>(context)->said.push_back(line); }
    bool has(size_t line, const char * text) const { return said.at(line).find(text) != std::string::npos; }
};

using jet2::profile::M52Count;

Jet2M52Shape one_part() {
    Jet2M52Shape shape = {};
    shape.nodes = 1;
    shape.parts = 1;
    shape.vertices = 4;
    shape.indices = 6;
    return shape;
}

}  // namespace

TEST_CASE("the report gives means a frame once a second has passed") {
    static M52Count count;
    Lines lines;
    CHECK_FALSE(count.end_frame(1000, Lines::print, &lines));   // the first frame only starts the second
    for (int frame = 0; frame < 2; frame++) {
        count.system(0, 10, 1);
        count.system(3, 3, 3);
        count.mesh_system(one_part());
        for (int i = 0; i < 3; i++) count.mesh_particle(i == 2, true, 1);
        CHECK(count.end_frame(1000 + 500000 * (frame + 1), Lines::print, &lines) == (frame == 1));
    }
    REQUIRE(lines.said.size() == 2);
    CHECK(lines.has(0, "frames 2"));
    CHECK(lines.has(0, "systems 1.0/0.0/0.0/1.0"));
    CHECK(lines.has(0, "particles 10.0/0.0/0.0/3.0"));
    CHECK(lines.has(0, "draws 1.0/0.0/0.0/3.0"));
    CHECK(lines.has(0, "mesh particles 3.0 draws 3.0"));
    CHECK(lines.has(0, "outside 1.0 (1.0 draws)"));
    CHECK(lines.has(0, "lit 3.0"));
    CHECK(lines.has(0, "batch runs 1.0"));   // one state for the whole system
    CHECK(lines.has(0, "vertices 4/4.0/4 indices 6/6.0/6"));
}

TEST_CASE("runs: parts of different state break a batch within and between particles") {
    static M52Count count;
    Lines lines;
    count.end_frame(0, Lines::print, &lines);
    Jet2M52Shape shape = one_part();
    shape.parts = 3;        // two states: A A B, so each particle changes once, and the next starts again at A
    shape.changes = 1;
    shape.wraps = 1;
    count.mesh_system(shape);
    for (int i = 0; i < 4; i++) count.mesh_particle(false, false, 3);
    shape.wraps = 0;        // A B A: the next particle goes on with A
    shape.changes = 2;
    count.mesh_system(shape);
    for (int i = 0; i < 4; i++) count.mesh_particle(false, false, 3);
    CHECK(count.end_frame(1000000, Lines::print, &lines));
    // 4 * 2 for the first; 1 + 4 * 2 for the second
    CHECK(lines.has(0, "batch runs 17.0"));
    CHECK(lines.has(0, "multimat 8.0"));
}

TEST_CASE("the mesh counts: animated, lit, multi-node, draw modes") {
    static M52Count count;
    Lines lines;
    count.end_frame(0, Lines::print, &lines);
    Jet2M52Shape shape = one_part();
    shape.animated = 1;
    shape.nodes = 2;
    shape.parts = 2;
    shape.draw_mode = 1;
    shape.flags = 0x50;     // flag 0x40: a vertex shader; 0x10: a second pass
    count.mesh_system(shape);
    count.mesh_particle(false, false, 3);
    count.mesh_particle(false, false, 3);
    CHECK(count.end_frame(1000000, Lines::print, &lines));
    CHECK(lines.has(0, "anim 2.0"));
    CHECK(lines.has(0, "lit 0.0"));
    CHECK(lines.has(0, "multinode 2.0"));
    CHECK(lines.has(0, "flat 2.0"));
    CHECK(lines.has(0, "shader 2.0"));
    CHECK(lines.has(0, "mode1 2.0"));
}

TEST_CASE("lists: a run goes on while the model and the list stay, and ends with the frame") {
    static M52Count count;
    Lines lines;
    int a = 0, b = 0;
    count.end_frame(0, Lines::print, &lines);
    count.listed(JET2_M52_PICKUPS, &a, 2);
    count.listed(JET2_M52_PICKUPS, &a, 2);
    count.listed(JET2_M52_PICKUPS, &b, 1);
    count.listed(JET2_M52_PICKUPS, &a, 2);      // a again: a new run, the same model
    count.listed(JET2_M52_BOUNCING, &a, 1);     // another list
    CHECK_FALSE(count.end_frame(10, Lines::print, &lines));
    count.listed(JET2_M52_BOUNCING, &a, 1);     // the next frame starts a new run
    CHECK(count.end_frame(1000000, Lines::print, &lines));
    CHECK(lines.has(1, "pickups objects 2.0 draws 3.5 runs 1.5 models 1.0"));
    CHECK(lines.has(1, "bouncing objects 1.0 draws 1.0 runs 1.0 models 1.0"));
    CHECK(lines.has(1, "falling objects 0.0"));
}

namespace {

struct Buffer { uint32_t vertexCount; };
struct Entry { Buffer * buffer; uint32_t flags; };
struct Part { uint32_t triangles, firstIndex, partTextureIndex; int texture; };
struct Mesh { Entry * entry; Part * parts; uint32_t partCount; };
struct Model {
    int drawMode;
    uint32_t flags, matrixCount;
    Mesh * meshes, * secondMesh;
    uint32_t * partTextures;
};

}  // namespace

TEST_CASE("the shape of a mesh tree and of a skinned mesh") {
    Buffer four{4}, eight{8};
    Entry list{&four, 0}, strip{&eight, 1};
    uint32_t textures[] = {2, 100, 200};
    Part first[] = {{2, 0, 0, 7}, {2, 6, 0, 7}}, second[] = {{3, 0, 1, 7}};
    Mesh meshes[] = {{&list, first, 2}, {nullptr, nullptr, 0}, {&strip, second, 1}};
    Mesh skin{&strip, second, 1};
    Model model{1, 0x40, 3, meshes, &skin, textures};

    const Jet2M52Shape tree = jet2_m52_shape(model, true);
    CHECK(tree.nodes == 2);
    CHECK(tree.parts == 3);
    CHECK(tree.vertices == 12);
    CHECK(tree.indices == 2 * 3 + 2 * 3 + 3 + 2);
    CHECK(tree.changes == 1);
    CHECK(tree.wraps == 1);
    CHECK(tree.animated == 1);
    CHECK(tree.draw_mode == 1);
    CHECK(tree.flags == 0x40);

    model.drawMode = 3;
    const Jet2M52Shape skinned = jet2_m52_shape(model, false);
    CHECK(skinned.nodes == 1);
    CHECK(skinned.parts == 1);
    CHECK(skinned.indices == 5);
    CHECK(skinned.wraps == 0);
}
