// The PC driver for vitaGL's GLSL-to-Cg translator (tools/shaderseed/build_translator.py builds it against an
// unchanged vitaGL ed51b21 checkout). One process translates one program pair, as the device does for each pair:
//
//   translate <vertex.glsl> <fragment.glsl> <vertex.cg> <fragment.cg>
//
// On the device (libs/rhi/src/gles2/programs.cpp compile_plan, context_vita.cpp begin_shader_pair) vitaGL runs in
// VGL_MODE_SHADER_PAIR: glCompileShader(vertex) translates the vertex source first, which assigns the varyings' Cg
// semantics, then glCompileShader(fragment) translates the fragment source against those bindings (vitaGL
// custom_shaders.c glCompileShader -> glsl_utils.c glsl_translator_process, which flips glsl_is_first_shader after each
// stage). glsl_translator_set_process with neither stage compiled makes the same two calls in the same order. The
// translated text is what vitaShaRK hands the compiler, so it is what psp2cgc must compile on the PC.
//
// Any translator diagnostic stops the process (the generated shared.h's vgl_log aborts), so a pair the device would
// translate differently, or refuse, is never compiled here.
#include "shared.h"
#include "utils/glsl_utils.h"

static char *read_source(const char *path) {
    FILE *input = fopen(path, "rb");
    if (!input || fseek(input, 0, SEEK_END)) abort();
    long size = ftell(input);
    // shader_plan.cpp bounds each source to kMaxProgramIdentityBytes (256 KiB).
    if (size <= 0 || size > 256 * 1024 || fseek(input, 0, SEEK_SET)) abort();
    char *bytes = vglMalloc((size_t)size + 1);
    if (fread(bytes, 1, (size_t)size, input) != (size_t)size || fclose(input)) abort();
    if (memchr(bytes, 0, (size_t)size)) abort();
    bytes[size] = 0;
    return bytes;
}

static void write_source(const char *path, const shader *stage) {
    FILE *out = fopen(path, "wb");
    if (!out) abort();
    if (fwrite(stage->source, 1, stage->size, out) != stage->size || fclose(out)) abort();
}

int main(int argc, char **argv) {
    // The translator's headers define these tables in every unit that includes them; this one uses none directly.
    (void)glsl_hdr;
    (void)glsl_precision_hdr;
    (void)glsl_ffp_hdr;
    if (argc != 5) {
        fputs("usage: translate <vertex.glsl> <fragment.glsl> <vertex.cg> <fragment.cg>\n", stderr);
        return 2;
    }
    shader vertex = {0}, fragment = {0};
    vertex.type = GL_VERTEX_SHADER;
    fragment.type = GL_FRAGMENT_SHADER;
    vertex.is_glsl = fragment.is_glsl = GL_TRUE;
    vertex.source = read_source(argv[1]);
    fragment.source = read_source(argv[2]);
    glsl_sema_mode = VGL_MODE_SHADER_PAIR;
    glsl_translator_set_process(&vertex, &fragment);
    // Both stages translated, and the toggle is back where the next pair starts.
    if (!glsl_is_first_shader || vertex.is_glsl || fragment.is_glsl || !vertex.size || !fragment.size) abort();
    write_source(argv[3], &vertex);
    write_source(argv[4], &fragment);
    free(vertex.source);
    free(fragment.source);
    return 0;
}
