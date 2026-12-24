// CBufferEntryList::DrawEntryRange of the game, without and with the edit of jet2/port/game/mesh_patches.py
// (test_mesh_draw.py writes both and the buffer class's own methods it calls): the same calls of Direct3D, with the same
// counts, index pointers and performance counters, whether jet2_draw_mesh takes a mesh or leaves it to the game.
#include <stdio.h>

#include <string>
#include <vector>

#define __stdcall

typedef unsigned long DWORD;
typedef unsigned int UINT;
typedef unsigned short WORD;
typedef long HRESULT;
enum D3DPRIMITIVETYPE { D3DPT_TRIANGLELIST = 5, D3DPT_TRIANGLESTRIP = 6 };
struct D3DMATRIX {};
struct D3DVertexBuffer {};
struct D3DIndexBuffer {
    WORD indices[64];
};

static std::vector<std::string> s_calls;
static void note(const std::string& call) { s_calls.push_back(call); }
static std::string address(const void* pointer) { return std::to_string(reinterpret_cast<size_t>(pointer)); }

WORD* D3D__IndexData = nullptr;
#define MGL_INDEX_DATA (D3D__IndexData)

static void D3DDevice_SetStreamSource(UINT stream, D3DVertexBuffer* buffer, UINT stride) {
    note("SetStreamSource " + std::to_string(stream) + " " + address(buffer) + " " + std::to_string(stride));
}
static void D3DDevice_SetVertexShader(DWORD handle) { note("SetVertexShader " + std::to_string(handle)); }
static void D3DDevice_SetIndices(D3DIndexBuffer* indices, UINT base) {
    D3D__IndexData = indices->indices;
    note("SetIndices " + address(indices) + " " + std::to_string(base));
}
static void D3DDevice_DrawIndexedVertices(D3DPRIMITIVETYPE type, UINT count, const WORD* indices) {
    note("DrawIndexedVertices " + std::to_string(type) + " " + std::to_string(count) + " " + address(indices));
}

// what jet2_draw_mesh does when it takes a mesh (calls/entry_points.h), and whether it does
static bool s_takes = false;
static int s_offered = 0;
extern "C" bool jet2_draw_mesh(void* vertices, void* indices, DWORD stride, DWORD type, UINT count, UINT firstIndex) {
    s_offered++;
    if (!s_takes) return false;
    D3DDevice_SetStreamSource(0, static_cast<D3DVertexBuffer*>(vertices), static_cast<UINT>(stride));
    D3DDevice_SetIndices(static_cast<D3DIndexBuffer*>(indices), 0);
    D3DDevice_DrawIndexedVertices(static_cast<D3DPRIMITIVETYPE>(type), count, D3D__IndexData + firstIndex);
    return true;
}

static DWORD g_selectedShader_MAYBE = 0;
static DWORD g_currentShader_MAYBE = 0;
struct SGraphicsPerformanceCounters {
    UINT frameTriangleCnt = 0, drawCallCount = 0;
};
static SGraphicsPerformanceCounters s_counters;
static SGraphicsPerformanceCounters* g_perfCounters = &s_counters;

struct CBufferBase {
    D3DVertexBuffer* vertexBuffer;
    D3DIndexBuffer* indexBuffer;
    DWORD vertexFormat;
    DWORD vertexSize;
    HRESULT SetStreamSource(UINT stream);
    HRESULT SelectVertexShader();
    HRESULT DrawIndexedTriangleList(UINT triangles, UINT firstIndex);
    HRESULT DrawIndexedTriangleStrip(UINT triangles, UINT firstIndex);
};
typedef CBufferBase CVertexBuffer;
#include "methods.inc"

struct BufferEntry {
    CVertexBuffer* buffer;
    DWORD flags;
};
struct Graphics {
    UINT setTransform(UINT type, D3DMATRIX* matrix) {
        note("setTransform " + std::to_string(type) + " " + address(matrix));
        return 0;
    }
};
static Graphics s_graphics;
static Graphics* g_drawGraphics = &s_graphics;

struct Original {
    static void DrawEntryRange(BufferEntry* entry, DWORD triangles, DWORD firstIndex);
};
struct Patched {
    static void DrawEntryRange(BufferEntry* entry, DWORD triangles, DWORD firstIndex);
};
#include "original.inc"
#include "patched.inc"

namespace {

struct Run {
    std::vector<std::string> calls;
    UINT triangles, draws;
};

// outside run(): each of its instances would have its own, at its own addresses
D3DVertexBuffer vertices_a, vertices_b;
D3DIndexBuffer indices_a, indices_b;

// A list and a strip of two buffers of different formats and strides, one with a program selected over its format.
template <class List>
Run run(bool takes) {
    CVertexBuffer a{&vertices_a, &indices_a, 0x152, 32};
    CVertexBuffer b{&vertices_b, &indices_b, 0x112, 24};
    BufferEntry list{&a, 0}, strip{&b, 1}, strip_a{&a, 3};
    s_takes = takes;
    s_calls.clear();
    s_counters = {};
    g_currentShader_MAYBE = 0;
    g_selectedShader_MAYBE = 0;
    D3D__IndexData = nullptr;
    List::DrawEntryRange(&list, 4, 0);
    List::DrawEntryRange(&list, 2, 12);
    List::DrawEntryRange(&strip, 7, 3);
    List::DrawEntryRange(&strip_a, 1, 9);
    g_selectedShader_MAYBE = 5;   // a program is selected: the formats are left alone
    List::DrawEntryRange(&strip, 5, 0);
    note("index data " + address(D3D__IndexData));
    return {s_calls, s_counters.frameTriangleCnt, s_counters.drawCallCount};
}

bool same(const Run& a, const Run& b, const char* what) {
    if (a.calls == b.calls && a.triangles == b.triangles && a.draws == b.draws) return true;
    printf("%s differs: %zu calls against %zu, %u triangles against %u, %u draws against %u\n", what, a.calls.size(),
           b.calls.size(), a.triangles, b.triangles, a.draws, b.draws);
    for (size_t i = 0; i < a.calls.size() || i < b.calls.size(); i++) {
        printf("  %-60s | %s\n", i < a.calls.size() ? a.calls[i].c_str() : "", i < b.calls.size() ? b.calls[i].c_str() : "");
    }
    return false;
}

}  // namespace

int main() {
    const Run original = run<Original>(false);
    s_offered = 0;
    const Run taken = run<Patched>(true);
    const int offered_taking = s_offered;
    s_offered = 0;
    const Run left = run<Patched>(false);
    bool ok = same(original, taken, "a mesh the port takes");
    ok = same(original, left, "a mesh the port leaves to the game") && ok;
    if (offered_taking != 5 || s_offered != 5) {
        printf("jet2_draw_mesh was offered %d and %d meshes of 5\n", offered_taking, s_offered);
        ok = false;
    }
    if (original.draws != 5 || original.triangles != 4 + 2 + 7 + 1 + 5) {
        printf("the game's own counts: %u draws, %u triangles\n", original.draws, original.triangles);
        ok = false;
    }
    printf("mesh draw: %s\n", ok ? "OK" : "FAILED");
    return ok ? 0 : 1;
}
