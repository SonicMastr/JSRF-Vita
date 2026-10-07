// rhi's fixed vertex program in GLSL ES 1.00, for the GLES2 backend (spec M13 section 3, M15). It is the HLSL program
// libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl (spec M3b section 4.4) line for line, plus the conversion from D3D's clip space
// to GL's at the end. One program serves every draw: the ProgramKey arrives as the small block vertex_key0/1 and the
// program branches on it, so every vertex of a draw takes the same path.
//   FixedFunction:  position x WORLD*VIEW*PROJECTION; for stages 0 and 1, UVs from UV set 0 or 1 or from
//                   camera-space-normal texgen, optionally x the stage's texture matrix; stages 2 and 3 (read only by
//                   the combiner program) take UV sets 2 and 3 as they are (spec M5-D5); D3D lighting with one
//                   directional light.
//   PreTransformed: clip-space position, colours and UVs pass through. These are XYZRHW vertices and the
//                   interpreter's output, both already in clip space (plan rulings R5, R7).
//
// The backend puts "#version 100" and shaders/common.glsl in front (gles2/programs.cpp). Names avoid what vitaGL's GLSL
// translator rewrites (the single letters s and t, sampler, matrix) and Cg's keywords, because on the Vita this source
// is translated to Cg (gles2/context_vita.cpp).

// One attribute per rhi::AttribSlot, bound to location = the slot's value (gles2/programs.cpp). An attribute the draw's
// layout lacks is a constant the backend sets to D3D's default: position (0,0,0,1), normal 0, diffuse opaque white,
// specular 0, UVs (0,0,0,1). GL widens narrower formats to (x,0,0,1), (x,y,0,1) or (x,y,z,1), as D3D does.
attribute vec4 in_position;
attribute vec4 in_normal;
attribute vec4 in_diffuse;
attribute vec4 in_specular;
attribute vec4 in_uv0;
attribute vec4 in_uv1;
attribute vec4 in_uv2;
attribute vec4 in_uv3;

// rhi::VertexUniforms. The matrices are D3D's (row-major, multiplying row vectors: v * M), uploaded as they are.
uniform mat4 world_view_proj;      // object space to clip space
uniform mat4 world_view;           // the normal matrix: camera-space normal = (n, 0) * world_view
uniform mat4 tex_matrix0;          // stage 0's texture matrix
uniform mat4 tex_matrix1;          // stage 1's
uniform vec4 light_direction;      // light 0, camera space, normalised, pointing away from the light
uniform vec4 light_diffuse;        // light 0's Diffuse
uniform vec4 light_ambient;        // light 0's Ambient x material Ambient
uniform vec4 material_diffuse;     // material Diffuse; its alpha is the lit alpha
uniform vec4 material_emissive;    // material Emissive
uniform vec4 ambient;              // render state AMBIENT x material Ambient

// rhi::detail::VertexKeyUniforms, as floats holding small integers (exact; gles2/program_inputs.cpp).
uniform vec4 vertex_key0;   // x vertex mode, y lighting (0/1), z stage 0's TexSource, w stage 1's TexSource
uniform vec4 vertex_key1;   // x stage 0 uses its texture matrix, y stage 1 does, z diffuse is a D3DCOLOR, w specular is

// D3D's v * M with M uploaded unchanged: GL reads the 16 floats column by column, so the GLSL matrix is M's transpose,
// and transpose(M) * v is D3D's row vector v times M.
vec4 d3d_transform(vec4 v, mat4 m) {
    return m * v;
}

// A D3DCOLOR is stored as bytes B, G, R, A; read as normalised unsigned bytes it arrives as (x = B, y = G, z = R, w = A).
vec4 vertex_color(vec4 value, float is_d3dcolor) {
    return is_d3dcolor != 0.0 ? value.zyxw : value;
}

// D3D's lit diffuse colour for one directional light (spec M3b section 4.4, facts section 8):
//   saturate(Emissive + AMBIENT*Ma + La*Ma + max(0, N . -L) * Ld * Md), alpha = Md.a.
// The products that do not depend on the vertex arrive precomputed in `ambient` and `light_ambient`.
// NORMALIZENORMALS is 0 in this game (facts section 8), so the normal is used as transformed, as D3D does.
vec4 lit_diffuse(vec3 camera_normal) {
    float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));
    vec3 rgb = material_emissive.rgb + ambient.rgb + light_ambient.rgb
             + n_dot_l * light_diffuse.rgb * material_diffuse.rgb;
    return vec4(clamp(rgb, 0.0, 1.0), clamp(material_diffuse.a, 0.0, 1.0));
}

// One fixed-function stage's texture coordinates. Camera-space-normal texgen gives (nx, ny, nz, 1). With a texture
// matrix, D3D treats 2D coordinates as (u, v, 1, 0), so the matrix's third row translates them (the D3D convention
// wined3d also models; this game uses texture matrices only with texgen, facts section 8). The stage reads two coordinates
// (D3DTTFF_COUNT2, the only count the game uses: facts section 7).
vec4 stage_coordinates(float source, float use_matrix, mat4 stage_matrix, vec3 camera_normal) {
    vec4 coordinates;
    if (source == TEX_SOURCE_CAMERA_SPACE_NORMAL) {
        coordinates = vec4(camera_normal, 1.0);
    } else {
        vec4 uv = source == TEX_SOURCE_UV1 ? in_uv1 : in_uv0;
        coordinates = use_matrix != 0.0 ? vec4(uv.xy, 1.0, 0.0) : uv;
    }
    if (use_matrix != 0.0) coordinates = d3d_transform(coordinates, stage_matrix);
    return coordinates;
}

// A pre-transformed stage's coordinates: the UV set its key names. The recorders put stage n's coordinates in set n
// and key {UV0, UV1} (plan ruling R8), so this is a pass-through for every draw xd3d8 records.
vec4 pre_transformed_uv(float source) {
    return source == TEX_SOURCE_UV1 ? in_uv1 : in_uv0;
}

// D3D's clip space to GL's (gles2/gles2_backend.cpp, "Orientation"):
//   - y is negated, so the image lands in memory top row first, as in D3D and in the textures the game uploads; the
//     backend passes D3D's top-left viewport to glViewport unchanged and turns the winding rule round to match;
//   - z goes from D3D's [0, w] to GL's [-w, w], so the depth GL stores, (z_gl / w + 1) / 2, is D3D's z / w.
vec4 to_gl_clip_space(vec4 d3d) {
    return vec4(d3d.x, -d3d.y, 2.0 * d3d.z - d3d.w, d3d.w);
}

void main() {
    bool pre_transformed = vertex_key0.x == VERTEX_MODE_PRE_TRANSFORMED;
    // Only fixed-function vertices are lit (vertex_key_uniforms already clears the flag for pre-transformed ones). A lit
    // vertex's specular is 0, because SPECULARENABLE is 0 on every lit draw (facts section 8).
    bool lit = !pre_transformed && vertex_key0.y != 0.0;
    vec3 camera_normal = d3d_transform(vec4(in_normal.xyz, 0.0), world_view).xyz;
    vec4 d3d_position = pre_transformed ? in_position : d3d_transform(vec4(in_position.xyz, 1.0), world_view_proj);

    frag_diffuse = lit ? lit_diffuse(camera_normal) : vertex_color(in_diffuse, vertex_key1.z);
    frag_specular = lit ? vec4(0.0) : vertex_color(in_specular, vertex_key1.w);
    if (pre_transformed) {
        frag_uv0 = pre_transformed_uv(vertex_key0.z);
        frag_uv1 = pre_transformed_uv(vertex_key0.w);
    } else {
        frag_uv0 = stage_coordinates(vertex_key0.z, vertex_key1.x, tex_matrix0, camera_normal);
        frag_uv1 = stage_coordinates(vertex_key0.w, vertex_key1.y, tex_matrix1, camera_normal);
    }
    frag_uv2 = in_uv2;   // stages 2 and 3 always use their own set (spec M5-D5)
    frag_uv3 = in_uv3;
    gl_Position = to_gl_clip_space(d3d_position);
    gl_PointSize = 1.0;   // GLSL ES leaves a point's size undefined unless the vertex program writes it
}
