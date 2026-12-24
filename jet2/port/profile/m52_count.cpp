// M52 step 0's count (m52_count.h).
#include "m52_count.h"

#include <stdio.h>

namespace jet2::profile {

void M52Count::system(int kind, uint32_t particles, uint32_t draws) {
    if (kind < 0 || kind >= KINDS) return;
    systems_[kind]++;
    particles_[kind] += particles;
    draws_[kind] += draws;
}

void M52Count::mesh_system(const Jet2M52Shape & shape) {
    shape_ = shape;
    first_of_system_ = true;
    mesh_.systems++;
}

void M52Count::mesh_particle(bool outside, bool lit, uint32_t draws) {
    Kind3 & m = mesh_;
    const uint32_t before = m.particles++;
    m.draws += draws;
    if (outside) {
        m.outside++;
        m.outside_draws += draws;
    }
    // A batch can go on from one draw to the next while texture and material stay (matrix and alpha go into the
    // vertices): a run starts at a system's first draw and at every change.
    if (shape_.parts != 0) m.runs += shape_.changes + (first_of_system_ ? 1 : shape_.wraps);
    first_of_system_ = false;
    if (shape_.animated) m.animated++;
    if (lit) m.lit++;
    if (shape_.nodes > 1) m.multi_node++;
    if (shape_.changes != 0) m.multi_material++;
    if (shape_.flags & 0x10) m.flat++;
    if (shape_.flags & 0x40) m.vertex_shader++;
    m.modes[shape_.draw_mode < MODES ? shape_.draw_mode : MODES - 1]++;
    if (before == 0 || shape_.vertices < m.min_vertices) m.min_vertices = shape_.vertices;
    if (before == 0 || shape_.indices < m.min_indices) m.min_indices = shape_.indices;
    if (shape_.vertices > m.max_vertices) m.max_vertices = shape_.vertices;
    if (shape_.indices > m.max_indices) m.max_indices = shape_.indices;
    m.vertices += shape_.vertices;
    m.indices += shape_.indices;
}

void M52Count::listed(int list, const void * model, uint32_t draws) {
    if (list < 0 || list >= JET2_M52_LISTS) return;
    List & l = lists_[list];
    l.objects++;
    l.draws += draws;
    if (list != last_list_ || model != last_model_) l.runs++;
    last_list_ = list;
    last_model_ = model;
    uint32_t i = 0;
    while (i < seen_count_[list] && seen_[list][i] != model) i++;
    if (i == seen_count_[list] && i < MODELS) {
        seen_[list][seen_count_[list]++] = model;
        l.models++;
    }
}

bool M52Count::end_frame(uint32_t now_us, void (*print)(const char * line, void * context), void * context) {
    last_list_ = -1;
    last_model_ = nullptr;
    for (uint32_t & count : seen_count_) count = 0;
    if (!started_) {
        started_ = true;
        start_us_ = now_us;
        return false;
    }
    frames_++;
    if (now_us - start_us_ < 1000000) return false;
    report(print, context);
    reset_counts();
    start_us_ = now_us;
    return true;
}

void M52Count::report(void (*print)(const char * line, void * context), void * context) const {
    const double frames = frames_;
    const auto mean = [frames](uint64_t total) { return double(total) / frames; };
    const Kind3 & m = mesh_;
    char line[700];
    int at = snprintf(line, sizeof line,
                      "m52 particles: frames %u; kinds 0/1/2/3 a frame: systems %.1f/%.1f/%.1f/%.1f particles "
                      "%.1f/%.1f/%.1f/%.1f draws %.1f/%.1f/%.1f/%.1f; ",
                      frames_, mean(systems_[0]), mean(systems_[1]), mean(systems_[2]), mean(systems_[3]),
                      mean(particles_[0]), mean(particles_[1]), mean(particles_[2]), mean(particles_[3]),
                      mean(draws_[0]), mean(draws_[1]), mean(draws_[2]), mean(draws_[3]));
    at += snprintf(line + at, sizeof line - at,
                   "mesh particles %.1f draws %.1f outside %.1f (%.1f draws) batch runs %.1f anim %.1f lit %.1f "
                   "multinode %.1f multimat %.1f flat %.1f shader %.1f",
                   mean(m.particles), mean(m.draws), mean(m.outside), mean(m.outside_draws), mean(m.runs),
                   mean(m.animated), mean(m.lit), mean(m.multi_node), mean(m.multi_material), mean(m.flat),
                   mean(m.vertex_shader));
    for (int i = 0; i < MODES; i++) {
        if (m.modes[i]) at += snprintf(line + at, sizeof line - at, " mode%d %.1f", i, mean(m.modes[i]));
    }
    if (m.particles) {
        snprintf(line + at, sizeof line - at, "; vertices %u/%.1f/%u indices %u/%.1f/%u", m.min_vertices,
                 double(m.vertices) / m.particles, m.max_vertices, m.min_indices, double(m.indices) / m.particles,
                 m.max_indices);
    }
    print(line, context);

    static const char * const NAMES[JET2_M52_LISTS] = {"pickups", "bouncing", "falling"};
    at = snprintf(line, sizeof line, "m52 lists a frame:");
    for (int i = 0; i < JET2_M52_LISTS; i++) {
        const List & l = lists_[i];
        at += snprintf(line + at, sizeof line - at, "%s %s objects %.1f draws %.1f runs %.1f models %.1f",
                       i ? ";" : "", NAMES[i], mean(l.objects), mean(l.draws), mean(l.runs), mean(l.models));
    }
    print(line, context);
}

void M52Count::reset_counts() {
    for (int i = 0; i < KINDS; i++) systems_[i] = particles_[i] = draws_[i] = 0;
    mesh_ = Kind3{};
    for (List & l : lists_) l = List{};
    frames_ = 0;
}

}  // namespace jet2::profile
