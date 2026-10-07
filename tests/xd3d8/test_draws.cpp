// Draws are validated, counted and logged once per kind; nothing is drawn in M3a (spec M3a §4.3, §5.4).
#include <doctest/doctest.h>

#include "d3d_fixture.h"

using namespace xd3d8;

TEST_CASE("each draw kind is counted and logged once") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_DrawVertices(5 /*triangle list*/, 0, 300);
    D3DDevice_DrawVertices(6 /*strip*/, 0, 10);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    D3DDevice_DrawIndexedVertices(5, 6, g_as<uint16_t>(indices));
    const float verts[12] = {};
    D3DDevice_DrawVerticesUP(8 /*quad list*/, 4, g_as<BYTE>(verts), 12);
    D3DDevice_DrawIndexedVerticesUP(5, 6, g_as<uint16_t>(indices), g_as<BYTE>(verts), 12);
    D3DDevice_Begin(8);
    D3DDevice_SetVertexData2f(0, 0.0f, 0.0f);
    D3DDevice_SetVertexData4f(1, 0.0f, 0.0f, 0.0f, 1.0f);
    D3DDevice_End();
    CHECK(count_log_lines_starting_with("d3d: first DrawVertices (prim 5, 300)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawVertices (") == 1);   // the second call logs nothing; the trailing " (" keeps DrawVerticesUP out
    CHECK(count_log_lines_starting_with("d3d: first DrawIndexedVertices (prim 5, 6)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawVerticesUP (prim 8, 4)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first DrawIndexedVerticesUP (prim 5, 6)") == 1);
    CHECK(count_log_lines_starting_with("d3d: first Begin/End (prim 8, 2)") == 1);
    const detail::DrawCounters& c = detail::device().draws;
    CHECK(c.by_kind[detail::kDrawVertices] == 2);
    CHECK(c.by_kind[detail::kDrawBeginEnd] == 1);
    CHECK(c.vertices == 300 + 10 + 6 + 4 + 6 + 2);
}

TEST_CASE("a draw with an unknown primitive type warns and draws nothing") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_DrawVertices(42, 0, 3);
    CHECK(count_log_lines_starting_with("D3DDevice_DrawVertices") == 1);   // warn_once
    CHECK(detail::device().draws.by_kind[detail::kDrawVertices] == 0);
}

TEST_CASE("End without Begin warns; SetVertexData outside Begin/End warns") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_End();
    D3DDevice_SetVertexData4f(0, 0, 0, 0, 0);
    CHECK(count_log_lines_starting_with("D3DDevice_End") == 1);
    CHECK(count_log_lines_starting_with("D3DDevice_SetVertexData4f") == 1);
}
