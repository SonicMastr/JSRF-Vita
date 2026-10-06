// rhi's fixed vertex program (spec M3b §4.4, M3b-D3). One program serves every draw: the ProgramKey arrives as the
// small integer block VertexKey and the program branches on it. The branches depend only on uniforms, so every vertex
// of a draw takes the same path.
//   FixedFunction:  position x WORLD·VIEW·PROJECTION; for stages 0 and 1, UVs from UV set 0 or 1 or from
//                   camera-space-normal texgen, optionally x the stage's texture matrix; stages 2 and 3 (read only by
//                   the combiner path) take UV sets 2 and 3 as they are (spec M5-D5); D3D lighting with one
//                   directional light.
//   PreTransformed: clip-space position, colours and UVs pass through. These are XYZRHW vertices and the
//                   interpreter's output, both already in clip space (plan rulings R5, R7).
#include "fixed_common.hlsli"

// Mirrors rhi::VertexUniforms. row_major: D3D matrices are row-major and multiply row vectors (v * M).
cbuffer VertexUniforms : register(b0, space1) {
    row_major float4x4 world_view_proj;   // object space to clip space
    row_major float4x4 world_view;        // the normal matrix: camera-space normal = (n, 0) * world_view
    row_major float4x4 tex_matrix[2];     // stage n's texture matrix
    float4 light_direction;               // light 0, camera space, normalised, pointing away from the light
    float4 light_diffuse;                 // light 0's Diffuse
    float4 light_ambient;                 // light 0's Ambient x material Ambient
    float4 material_diffuse;              // material Diffuse; its alpha is the lit alpha
    float4 material_emissive;             // material Emissive
    float4 ambient;                       // render state AMBIENT x material Ambient
};

// Mirrors rhi::detail::VertexKeyUniforms.
cbuffer VertexKey : register(b1, space1) {
    int4 vertex_key0;   // x vertex mode, y lighting (0/1), z stage 0's TexSource, w stage 1's TexSource
    int4 vertex_key1;   // x stage 0 uses its texture matrix, y stage 1 does, z diffuse is a D3DCOLOR, w specular is
};

// One input per rhi::AttribSlot, at location = the slot's value. SDL's Direct3D 12 backend names every vertex input
// TEXCOORD<location> (SDL_gpu.h, SDL_CreateGPUShader). The sdlgpu backend feeds an attribute the draw's layout lacks
// from a one-element buffer of defaults: position (0,0,0,1), normal 0, diffuse opaque white, specular 0, UVs (0,0,0,1).
// The input assembler widens narrower formats to (x,0,0,1), (x,y,0,1) or (x,y,z,1).
struct VertexInput {
    float4 position : TEXCOORD0;
    float4 normal : TEXCOORD1;
    float4 diffuse : TEXCOORD2;
    float4 specular : TEXCOORD3;
    float4 uv0 : TEXCOORD4;
    float4 uv1 : TEXCOORD5;
    float4 uv2 : TEXCOORD6;
    float4 uv3 : TEXCOORD7;
};

// A D3DCOLOR is stored as bytes B, G, R, A; read as UBYTE4_NORM it arrives as (x = B, y = G, z = R, w = A).
float4 vertex_color(float4 value, int is_d3dcolor) {
    return is_d3dcolor != 0 ? value.zyxw : value;
}

// D3D's lit diffuse colour for one directional light (spec M3b §4.4, facts §8):
//   saturate(Emissive + AMBIENT*Ma + La*Ma + max(0, N . -L) * Ld * Md), alpha = Md.a.
// The products that do not depend on the vertex arrive precomputed in `ambient` and `light_ambient`.
// NORMALIZENORMALS is 0 in this game (facts §8), so the normal is used as transformed, as D3D does.
float4 lit_diffuse(float3 camera_normal) {
    float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));
    float3 rgb = material_emissive.rgb + ambient.rgb + light_ambient.rgb
               + n_dot_l * light_diffuse.rgb * material_diffuse.rgb;
    return float4(saturate(rgb), saturate(material_diffuse.a));
}

// One stage's texture coordinates. Camera-space-normal texgen gives (nx, ny, nz, 1). With a texture matrix, D3D
// treats 2D coordinates as (u, v, 1, 0), so the matrix's third row translates them (the D3D convention wined3d also
// models; this game uses texture matrices only with texgen, facts §8). xd3d8 passes the stage's texture matrix as the
// game set it. The stage reads two coordinates (D3DTTFF_COUNT2, the only count the game uses: facts §7).
float4 stage_coordinates(int source, int use_matrix, float4x4 stage_matrix, VertexInput input, float3 camera_normal) {
    float4 coordinates;
    if (source == TEX_SOURCE_CAMERA_SPACE_NORMAL) {
        coordinates = float4(camera_normal, 1.0);
    } else {
        float4 uv = source == TEX_SOURCE_UV1 ? input.uv1 : input.uv0;
        coordinates = use_matrix != 0 ? float4(uv.xy, 1.0, 0.0) : uv;
    }
    if (use_matrix != 0) coordinates = mul(coordinates, stage_matrix);
    return coordinates;
}

// A pre-transformed stage's coordinates: the UV set its key names. The recorders put stage n's coordinates in set n
// and key {UV0, UV1} (plan ruling R8), so this is a pass-through for every draw xd3d8 records.
float4 pre_transformed_uv(int source, VertexInput input) {
    return source == TEX_SOURCE_UV1 ? input.uv1 : input.uv0;
}

// Pre-transformed vertices are already in clip space, with their final colours and UVs.
Interpolants pre_transformed(VertexInput input) {
    Interpolants output;
    output.position = input.position;
    output.diffuse = vertex_color(input.diffuse, vertex_key1.z);
    output.specular = vertex_color(input.specular, vertex_key1.w);
    output.uv0 = pre_transformed_uv(vertex_key0.z, input);
    output.uv1 = pre_transformed_uv(vertex_key0.w, input);
    output.uv2 = input.uv2;   // stages 2 and 3 always use their own set (spec M5-D5)
    output.uv3 = input.uv3;
    return output;
}

Interpolants fixed_function(VertexInput input) {
    Interpolants output;
    float3 camera_normal = mul(float4(input.normal.xyz, 0.0), world_view).xyz;
    output.position = mul(float4(input.position.xyz, 1.0), world_view_proj);
    // A lit vertex takes the lit diffuse; its specular is 0, because SPECULARENABLE is 0 on every lit draw (facts §8).
    bool lit = vertex_key0.y != 0;
    output.diffuse = lit ? lit_diffuse(camera_normal) : vertex_color(input.diffuse, vertex_key1.z);
    output.specular = lit ? float4(0.0, 0.0, 0.0, 0.0) : vertex_color(input.specular, vertex_key1.w);
    output.uv0 = stage_coordinates(vertex_key0.z, vertex_key1.x, tex_matrix[0], input, camera_normal);
    output.uv1 = stage_coordinates(vertex_key0.w, vertex_key1.y, tex_matrix[1], input, camera_normal);
    output.uv2 = input.uv2;
    output.uv3 = input.uv3;
    return output;
}

Interpolants main(VertexInput input) {
    Interpolants output;
    if (vertex_key0.x == VERTEX_MODE_PRE_TRANSFORMED) {
        output = pre_transformed(input);
    } else {
        output = fixed_function(input);
    }
    return output;
}
