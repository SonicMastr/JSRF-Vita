#include "rhi/vertex_reuse.h"

#include <algorithm>
#include <cmath>

namespace rhi {

uint32_t shaded_vertices(const uint16_t* indices, size_t count) {
    uint16_t fifo[kVertexReuseEntries];
    uint32_t held = 0, oldest = 0, shaded = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint16_t index = indices[i];
        bool hit = false;
        for (uint32_t k = 0; k < held; ++k)
            if (fifo[k] == index) {
                hit = true;
                break;
            }
        if (hit) continue;
        ++shaded;
        if (held < kVertexReuseEntries) {
            fifo[held++] = index;
        } else {
            fifo[oldest] = index;   // the oldest entry leaves
            oldest = (oldest + 1) % kVertexReuseEntries;
        }
    }
    return shaded;
}

std::vector<uint16_t> strip_to_list(const uint16_t* strip, size_t count) {
    std::vector<uint16_t> list;
    if (count < 3) return list;
    list.reserve((count - 2) * 3);
    for (size_t i = 0; i + 2 < count; ++i) {
        uint16_t a = strip[i], b = strip[i + 1];
        const uint16_t c = strip[i + 2];
        if (i % 2 != 0) std::swap(a, b);
        if (a == b || b == c || a == c) continue;
        list.push_back(a);
        list.push_back(b);
        list.push_back(c);
    }
    return list;
}

namespace {

// Forsyth's scores (the paper's constants, with the cache size the FIFO's).
constexpr float kLastTriangleScore = 0.75f;
constexpr float kCacheDecayPower = 1.5f;
constexpr float kValenceBoostScale = 2.0f;
constexpr float kValenceBoostPower = 0.5f;
constexpr int kModelCache = int(kVertexReuseEntries);

float vertex_score(int cache_position, uint32_t live_triangles) {
    if (live_triangles == 0) return -1.0f;   // nothing left to draw from this vertex
    float score = 0.0f;
    if (cache_position >= 0) {
        if (cache_position < 3) {
            score = kLastTriangleScore;   // the last triangle's vertices: no bonus for choosing it again
        } else {
            const float scaler = 1.0f / float(kModelCache - 3);
            score = std::pow(1.0f - float(cache_position - 3) * scaler, kCacheDecayPower);
        }
    }
    // Vertices with few triangles left get a boost, so a mesh is finished rather than left with stragglers.
    score += kValenceBoostScale * std::pow(float(live_triangles), -kValenceBoostPower);
    return score;
}

}  // namespace

void optimize_for_reuse(uint16_t* indices, size_t count) {
    const size_t triangles = count / 3;
    if (triangles < 2) return;
    uint32_t vertices = 0;
    for (size_t i = 0; i < triangles * 3; ++i) vertices = std::max<uint32_t>(vertices, uint32_t(indices[i]) + 1);

    // Each vertex's triangles (offsets into one array), and how many are not drawn yet.
    std::vector<uint32_t> live(vertices, 0), first(vertices + 1, 0);
    for (size_t i = 0; i < triangles * 3; ++i) ++live[indices[i]];
    for (uint32_t v = 0; v < vertices; ++v) first[v + 1] = first[v] + live[v];
    std::vector<uint32_t> adjacency(triangles * 3), fill(first.begin(), first.end() - 1);
    for (size_t t = 0; t < triangles; ++t)
        for (int k = 0; k < 3; ++k) adjacency[fill[indices[t * 3 + k]]++] = uint32_t(t);

    std::vector<int> position(vertices, -1);   // in the modelled cache, -1 when out of it
    std::vector<float> score(vertices);
    for (uint32_t v = 0; v < vertices; ++v) score[v] = vertex_score(-1, live[v]);
    std::vector<float> triangle_score(triangles);
    std::vector<uint8_t> drawn(triangles, 0);
    for (size_t t = 0; t < triangles; ++t)
        triangle_score[t] = score[indices[t * 3]] + score[indices[t * 3 + 1]] + score[indices[t * 3 + 2]];

    std::vector<uint16_t> out;
    out.reserve(triangles * 3);
    // The modelled cache, most recent first, three longer than the FIFO so a triangle's vertices push the others out
    // in order.
    std::vector<uint32_t> cache, next_cache;
    cache.reserve(kModelCache + 3);
    size_t scan = 0;   // where the search for an undrawn triangle resumes when the cache offers none
    int64_t best = -1;
    for (size_t t = 0; t < triangles; ++t)
        if (best < 0 || triangle_score[t] > triangle_score[size_t(best)]) best = int64_t(t);

    for (size_t done = 0; done < triangles; ++done) {
        if (best < 0) {
            while (scan < triangles && drawn[scan]) ++scan;
            best = int64_t(scan);
        }
        const size_t t = size_t(best);
        drawn[t] = 1;
        const uint16_t tri[3] = {indices[t * 3], indices[t * 3 + 1], indices[t * 3 + 2]};
        out.insert(out.end(), tri, tri + 3);

        // The triangle leaves its vertices' lists.
        for (const uint16_t v : tri) {
            uint32_t* begin = adjacency.data() + first[v];
            uint32_t* end = begin + live[v];
            uint32_t* found = std::find(begin, end, uint32_t(t));
            if (found != end) {
                *found = *(end - 1);
                --live[v];
            }
        }
        // Its vertices go to the front of the cache, the rest follow in order; those pushed past the end leave it.
        next_cache.assign(tri, tri + 3);
        for (const uint32_t v : cache)
            if (v != tri[0] && v != tri[1] && v != tri[2]) next_cache.push_back(v);
        for (size_t i = 0; i < next_cache.size(); ++i) {
            const uint32_t v = next_cache[i];
            position[v] = i < size_t(kModelCache) ? int(i) : -1;
            score[v] = vertex_score(position[v], live[v]);
        }
        if (next_cache.size() > size_t(kModelCache)) next_cache.resize(size_t(kModelCache));
        cache.swap(next_cache);

        // The next triangle: the best one that touches the cache (their scores are the ones that changed).
        best = -1;
        float best_score = -1.0f;
        for (const uint32_t v : cache) {
            const uint32_t* begin = adjacency.data() + first[v];
            for (uint32_t k = 0; k < live[v]; ++k) {
                const uint32_t candidate = begin[k];
                const float s = score[indices[candidate * 3]] + score[indices[candidate * 3 + 1]] +
                                score[indices[candidate * 3 + 2]];
                triangle_score[candidate] = s;
                if (s > best_score) {
                    best_score = s;
                    best = int64_t(candidate);
                }
            }
        }
    }
    std::copy(out.begin(), out.end(), indices);
}

}  // namespace rhi
