"""Builds vitaGL's GLSL-to-Cg translator as a PC program, for preparing the Vita's shader cache offline.

    python tools/shaderseed/build_translator.py --vitagl <vitaGL checkout> --out <folder outside the repository>
        [--cc gcc] [--cxx g++]

<vitaGL checkout> is the source scripts/build_vitagl.sh fetched (its <out-dir>/source): vitaGL ed51b21, the revision
of the production archive. The translator's files must be byte-identical to that revision's; this script checks their
SHA-256 below before building, so a translator that would translate differently from the device is never built. The
patches build_vitagl.sh applies touch neither these files nor the translation.

The translator is plain C and C++ (utils/glsl_utils.c, utils/preprocessor/), but its headers reach into vitaGL's
shared.h and vitaGL.h, which pull in the Vita SDK. The script copies the translator's files unchanged and writes a
small host shared.h in their place with exactly what the translator uses: GL's scalar types and enums, vitaGL's
semantic-mode enums and binds_map (copied from the checkout's own headers), a shader record holding only the fields
the translator touches, and allocation and logging that abort on any diagnostic. The device build compiles
glsl_utils.c with -DSKIP_ERROR_HANDLING (scripts/build_vitagl.sh's production profile; its other defines,
TEXTURE_UPLOADS_SPEEDHACK and HAVE_SCRATCH_MEMORY, are not read by these files), and so does this one.

Writes <out>/translate.exe (or <out>/translate on a POSIX host) and <out>/build.json. vitaGL is LGPL; nothing it
holds is committed.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

REVISION = "ed51b21c2882724e81ec77dc053a7927266922c6"
# SHA-256 of each file at vitaGL ed51b21, as scripts/build_vitagl.sh checks it out (patches applied; they touch none).
TRANSLATOR_FILES = {
    "source/utils/glsl_utils.c": "f9cd411f8ebbd49f46196a0d4a95978599efb12fbb26368ed7a56b94a3ad34da",
    "source/utils/glsl_utils.h": "b48d65b5a66e6050a3ca66c4004628b1717d47fcab4c987d1a149521317013ae",
    "source/utils/debug_utils.h": "2adcdd0e36d06b3a6e26592e4560f711277262ed1fb22e16453bad5f694ef273",
    "source/shaders/glsl_translator_hdr.h": "793143e5953454b82fea1c58c0618aabedc9a1f454a66cb2ca3b2121314901e6",
    "source/utils/preprocessor/preprocessor.cpp": "d71eb22c1b04aefa76cbf43bb9f52343c43e12f34e62f55978d29f9fd5684c5d",
    "source/utils/preprocessor/expression.cpp": "2a9f949ce9f4115dd38711e7f2d3bf5828939f28a1554ff43268431f0d39d97a",
    "source/utils/preprocessor/const.h": "a411ed95aeb812729e397840349eecadb3af4e49b40868209f5ca40421d8d4f9",
    "source/utils/preprocessor/expression.h": "963356238d153c56f5f5b0bcacf5a941d4713c1051bdd542b9e8af694a511271",
    "source/utils/preprocessor/preprocessor_c.h": "05fe94fb219f15e135c34edd6cf10145424d8a9f66ded25c43556fbc07eda9c7",
}
# Read for the declarations the host shared.h copies.
DECLARATION_FILES = {
    "source/shared.h": "d26c15aec71f8c8af978f045f4b9ca6f93778bc92c391004c13aa15381769d57",
    "source/vitaGL.h": "671151d8b3653307ed287baea428e26c24b19e4063c74a878942f884ec063760",
}
DEFINES = ["-DSKIP_ERROR_HANDLING"]

HOST_SHARED_TAIL = r'''
// The shader record, reduced to the fields glsl_utils.c reads and writes. It never leaves the process.
typedef struct {
    GLenum type;
    GLboolean is_glsl;
    binds_map semantics;
    const void *prog;
    uint32_t size;
    char *source;
} shader;
#define min(a, b) ((a) < (b) ? (a) : (b))
#define vgl_fast_memcpy memcpy
#define vgl_memset memset
#define vgl_free free
#ifdef _WIN32
// MinGW's C library has no strcasestr. The translator searches ASCII shader text case-insensitively.
static inline char *strcasestr(const char *text, const char *needle) {
    size_t size = strlen(needle);
    if (!size) return (char *)text;
    for (; *text; ++text)
        if (!strncasecmp(text, needle, size)) return (char *)text;
    return NULL;
}
#endif
static inline void *vglMalloc(size_t count) {
    // The device's sources are at most 256 KiB (shader_plan.cpp); the translator's buffers stay below 4 MiB.
    if (!count || count > (4u << 20)) { fputs("translator allocation out of bounds\n", stderr); abort(); }
    void *p = malloc(count);
    if (!p) abort();
    return p;
}
static inline void vgl_log(const char *format, ...) {
    // Any diagnostic (an unexpected varying, an unsupported construct) means the pair is not one to prepare.
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    abort();
}
static inline void vglAddSemanticBinding(const char *name, int idx, vglSemanticType kind) {
    // JSRF registers no custom semantic bindings (glsl_custom_bindings_num stays 0 on the device).
    (void)name; (void)idx; (void)kind;
    fputs("unexpected custom semantic binding\n", stderr);
    abort();
}
'''


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def checked(checkout, table):
    out = {}
    for relative, expected in table.items():
        data = (checkout / relative).read_bytes()
        if sha256(data) != expected:
            sys.exit("build_translator: %s is not vitaGL %s's (SHA-256 %s)" % (relative, REVISION[:7], sha256(data)))
        out[relative] = data
    return out


def host_shared_h(shared_text, vitagl_text):
    """The host shared.h: GL types and enums and vitaGL's binding declarations, taken from the checkout."""
    binds = shared_text[shared_text.index("#define MAX_CG_TEXCOORD_ID"):shared_text.index("} binds_map;") + 12]
    enums = "".join(re.search(r"typedef enum \{[^}]+\} %s;" % name, vitagl_text).group() + "\n"
                    for name in ("vglSemanticType", "vglSemanticMode"))
    types = "\n".join(re.search(r"^#define %s\s+[^\n]+" % name, vitagl_text, re.M).group()
                      for name in ("GLenum", "GLboolean", "GLsizei", "GL_FALSE", "GL_TRUE", "GL_VERTEX_SHADER",
                                   "GL_FRAGMENT_SHADER"))
    head = ("// Generated by tools/shaderseed/build_translator.py: the host side of vitaGL's translator.\n"
            "#pragma once\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <stdarg.h>\n"
            "#include <string.h>\n#include <strings.h>\n")
    return head + types + "\n" + enums + binds + "\n" + HOST_SHARED_TAIL


def run(command):
    result = subprocess.run(command, capture_output=True, text=True)
    output = (result.stdout + result.stderr).strip()
    if result.returncode or output:
        sys.exit("build_translator: %s\n%s" % (" ".join(command), output or "exit %d" % result.returncode))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--vitagl", required=True, type=Path, help="vitaGL ed51b21 checkout (build_vitagl.sh source)")
    parser.add_argument("--out", required=True, type=Path, help="output folder, outside the repository")
    parser.add_argument("--cc", default="gcc")
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    repository = Path(__file__).resolve().parents[2]
    out = args.out.resolve()
    if out == repository or repository in out.parents:
        sys.exit("build_translator: --out must be outside the repository")
    files = checked(args.vitagl, TRANSLATOR_FILES)
    declarations = checked(args.vitagl, DECLARATION_FILES)
    snapshot = out / "snapshot"
    for relative, data in files.items():
        target = snapshot / relative[len("source/"):]
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    (snapshot / "shared.h").write_text(host_shared_h(declarations["source/shared.h"].decode(),
                                                     declarations["source/vitaGL.h"].decode()), encoding="ascii")
    # preprocessor.cpp includes vitasdk.h only for debug_utils.h's integer types.
    (snapshot / "vitasdk.h").write_text("#pragma once\n#include <stdint.h>\n", encoding="ascii")
    units = [("utils/glsl_utils.c", args.cc, []),
             ("utils/preprocessor/preprocessor.cpp", args.cxx, ["-std=gnu++11", "-Wno-write-strings"]),
             ("utils/preprocessor/expression.cpp", args.cxx, ["-std=gnu++11"]),
             (str(Path(__file__).with_name("translator_main.c")), args.cc, ["-Wall", "-Wextra", "-Werror"])]
    objects, commands = [], []
    for index, (source, compiler, extra) in enumerate(units):
        path = Path(source) if os.path.isabs(source) else snapshot / source
        obj = out / ("unit-%d.o" % index)
        command = [compiler, "-O1", "-I", str(snapshot), *extra, *DEFINES, "-c", str(path), "-o", str(obj)]
        run(command)
        commands.append(command)
        objects.append(str(obj))
    executable = out / ("translate.exe" if os.name == "nt" else "translate")
    # Static: a MinGW program otherwise loads whichever libstdc++ DLL is first on PATH (Git ships another one).
    command = [args.cxx, "-static", *objects, "-o", str(executable)]
    run(command)
    commands.append(command)
    (out / "build.json").write_text(json.dumps({
        "vitagl_revision": REVISION, "files": {**TRANSLATOR_FILES, **DECLARATION_FILES}, "defines": DEFINES,
        "commands": commands, "translator_sha256": sha256(executable.read_bytes())}, indent=2) + "\n")
    print("build_translator: %s" % executable)


if __name__ == "__main__":
    main()
