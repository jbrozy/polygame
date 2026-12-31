/* shader.h - one place that turns our GLSL into a shader.
 *
 * All shaders are written once, for desktop OpenGL ("#version 330"). A
 * browser speaks GLSL ES 3.00, which is the same language for everything we
 * use except the first line and the missing default precisions, so only those
 * are swapped. */
#ifndef PG_SHADER_H
#define PG_SHADER_H

#include <raylib.h>

/* vs or fs may be NULL for Raylib's default one. */
Shader shader_load(const char *vs, const char *fs);
/* The same with `#define name` in the fragment shader. */
Shader shader_load_as(const char *name, const char *vs, const char *fs);

#endif
