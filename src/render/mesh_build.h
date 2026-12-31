/* mesh_build.h - grows a flat-shaded, vertex-coloured mesh triangle by
 * triangle, for geometry made in code: ruined walls, towers, dungeons.
 * Colours are baked, like the vertex colours of the forest assets, so the
 * same fog shader draws everything. Render only. */
#ifndef PG_MESH_BUILD_H
#define PG_MESH_BUILD_H

#include <raylib.h>
#include <stdbool.h>

typedef struct MeshBuild {
    float         *pos;
    float         *normal;
    unsigned char *color;
    float         *uv;           /* NULL until mb_tri_uv: then -1 for untextured triangles */
    int            count, cap;   /* vertices */
} MeshBuild;

/* The same low sun the terrain is shaded with: 0.6 .. 1.0 by facing. */
Color mb_sunlit(Color c, Vector3 normal);

/* Counter-clockwise seen from the front. The colour is used as given. */
void  mb_tri(MeshBuild *b, Vector3 a, Vector3 c1, Vector3 c2, Color c);
void  mb_quad(MeshBuild *b, Vector3 a, Vector3 c1, Vector3 c2, Vector3 c3, Color c);

/* A triangle with its own normal, texture coordinates and colour per corner
 * (baked model geometry). Triangles added without uv get (-1, -1): the fog
 * shader leaves them untextured when it is not texturing by world position. */
void  mb_tri_uv(MeshBuild *b, const Vector3 p[3], Vector3 normal, const Vector2 uv[3], const Color c[3]);

/* A box standing on 'bottom' (centre of its base), turned by yaw (radians,
 * half_length along (sin yaw, cos yaw)), lit by the sun, with a little
 * variation per face. */
void  mb_box(MeshBuild *b, Vector3 bottom, float yaw, float half_length, float half_width, float height, Color c);

/* A cylinder (or frustum) standing on 'bottom', lit by the sun. */
void  mb_cylinder(MeshBuild *b, Vector3 bottom, float r_bottom, float r_top, float height, int sides, Color c);

/* Uploads the mesh and frees the build; an empty build gives an empty model. */
Model mb_finish(MeshBuild *b, Shader shader);

/* mb_finish in two halves, for builds made on a worker thread: take_mesh
 * (CPU, any thread) turns the build into a Raylib mesh and frees the build;
 * upload (main thread, owns the GPU) makes the model. A mesh never uploaded
 * is freed with mb_free_mesh. */
Mesh  mb_take_mesh(MeshBuild *b);
Model mb_upload(Mesh mesh, Shader shader);
/* mb_upload for geometry nobody reads again: main memory lets go of it. */
Model mb_upload_static(Mesh *mesh, Shader shader);
void  mb_free_mesh(Mesh *mesh);

#endif
