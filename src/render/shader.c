#include "shader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DESKTOP_HEADER "#version 330\n"
#ifdef __EMSCRIPTEN__
#define HEADER "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
#else
#define HEADER DESKTOP_HEADER
#endif

/* `source` with this platform's header, and `#define name` if there is one. */
static char *with_header(const char *source, const char *name)
{
    if (!source) return NULL;
    size_t skip = sizeof DESKTOP_HEADER - 1;
    if (strncmp(source, DESKTOP_HEADER, skip) != 0) skip = 0;
    const char *define = name ? "#define " : "", *end = name ? "\n" : "";
    if (!name) name = "";
    size_t size = sizeof HEADER + strlen(define) + strlen(name) + strlen(end) + strlen(source + skip);
    char *out = malloc(size);
    if (out) snprintf(out, size, "%s%s%s%s%s", HEADER, define, name, end, source + skip);
    return out;
}

Shader shader_load_as(const char *name, const char *vs, const char *fs)
{
    char *own_vs = with_header(vs, NULL), *own_fs = with_header(fs, name);
    Shader s = LoadShaderFromMemory(own_vs, own_fs);
    free(own_vs);
    free(own_fs);
    return s;
}

Shader shader_load(const char *vs, const char *fs) { return shader_load_as(NULL, vs, fs); }
