// M52 step 0: what the particle systems and the three object lists draw, counted in the game's own draw code
// (env JET2_M52_COUNT=1), one report a second in means a frame. game/particle_count_patches.py puts the calls into the
// game's copy; m52_count_vita.cpp gives it the switch, the clock and the log. Plain C for the game's units; the counting
// itself is plain C++, tested on the PC (tests/profile).
#pragma once

#include <stdint.h>

// What one particle's mesh is made of: the nodes and parts its draw function goes through (m52_shape.h).
typedef struct Jet2M52Shape {
    uint32_t nodes;             // drawn meshes of the tree
    uint32_t parts;             // parts of those meshes: D3D draws a particle makes without a second pass
    uint32_t vertices;          // of those meshes' vertex buffers
    uint32_t indices;           // drawn by those parts
    uint32_t changes;           // parts whose texture or material differs from the part before, within one particle
    uint32_t wraps;             // the last part differs from the first: the next particle's first draw starts a run
    uint32_t draw_mode;         // Progress::drawMode
    uint32_t flags;             // Progress::flags
    uint32_t animated;          // meshFrames
} Jet2M52Shape;

enum { JET2_M52_PICKUPS, JET2_M52_BOUNCING, JET2_M52_FALLING, JET2_M52_LISTS };

#ifdef __cplusplus
extern "C" {
#endif

extern int jet2_m52_on;                 // set at the first frame
// A system of `kind` (0 to 3) with `particles` in view of the depth test, drawn with `draws` D3D draws.
void jet2_m52_system(int kind, uint32_t particles, uint32_t draws);
void jet2_m52_mesh_system(const Jet2M52Shape * shape);   // a system of kind 3, before its particles
// A particle of that system: whether no drawn node is in the view, whether it was lit, and its D3D draws.
void jet2_m52_mesh_particle(int outside, int lit, uint32_t draws);
// An object of one of the lists drew `model` with `draws` D3D draws.
void jet2_m52_listed(int list, const void * model, uint32_t draws);
void jet2_m52_frame(void);              // each frame the game presents
uint32_t jet2_m52_draws(void);          // the game's own count of its D3D draws (game/particle_count_patches.py)

// `draw`, a call of the game that draws one object of a list, with its D3D draws counted for `model`.
#define JET2_M52_LISTED(list, model, draw) \
    do { \
        if (jet2_m52_on) { \
            const uint32_t jet2_before = jet2_m52_draws(); \
            draw; \
            jet2_m52_listed(list, model, jet2_m52_draws() - jet2_before); \
        } else { \
            draw; \
        } \
    } while (0)

#ifdef __cplusplus
}

namespace jet2::profile {

class M52Count {
public:
    void system(int kind, uint32_t particles, uint32_t draws);
    void mesh_system(const Jet2M52Shape & shape);
    void mesh_particle(bool outside, bool lit, uint32_t draws);
    void listed(int list, const void * model, uint32_t draws);
    // True when a second has passed: print() has had the report (two lines) and the counts restart.
    bool end_frame(uint32_t now_us, void (*print)(const char * line, void * context), void * context);

private:
    static constexpr int KINDS = 4;
    static constexpr int MODES = 8;
    static constexpr int MODELS = 64;   // distinct models a list a frame; more are not counted as new

    struct Kind3 {
        uint32_t systems = 0, particles = 0, draws = 0, outside = 0, outside_draws = 0, runs = 0;
        uint32_t animated = 0, lit = 0, multi_node = 0, multi_material = 0, flat = 0, vertex_shader = 0;
        uint32_t modes[MODES] = {};
        uint32_t min_vertices = 0, max_vertices = 0, min_indices = 0, max_indices = 0;
        uint64_t vertices = 0, indices = 0;
    };
    struct List {
        uint32_t objects = 0, draws = 0, runs = 0, models = 0;
    };

    void report(void (*print)(const char * line, void * context), void * context) const;
    void reset_counts();

    uint32_t systems_[KINDS] = {}, particles_[KINDS] = {}, draws_[KINDS] = {};
    Kind3 mesh_;
    Jet2M52Shape shape_ = {};           // of the system being drawn
    bool first_of_system_ = false;
    List lists_[JET2_M52_LISTS];
    int last_list_ = -1;                // of the object before: a run goes on while list and model stay
    const void * last_model_ = nullptr;
    const void * seen_[JET2_M52_LISTS][MODELS] = {};
    uint32_t seen_count_[JET2_M52_LISTS] = {};
    uint32_t frames_ = 0, start_us_ = 0;
    bool started_ = false;
};

}  // namespace jet2::profile
#endif
