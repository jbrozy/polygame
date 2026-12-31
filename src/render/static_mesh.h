/* static_mesh.h - geometry that never changes, packed small for the GPU and
 * drawn in the parts that can be seen.
 *
 * A Raylib mesh of the voxel world spends six vertices of 36 to 44 bytes on
 * every block face, and keeps a second copy in main memory. Packed, a face
 * is four vertices of 20 bytes, and only the GPU has it.
 *
 * Packing also sorts the faces into parts: by the ground square they stand
 * on ('cells') and by the way they look. A part is skipped when the culler
 * (cull.h) says its box is out of sight, or when all its faces look away
 * from the eye, which is true of nearly half of a world made of blocks.
 */
#ifndef PG_STATIC_MESH_H
#define PG_STATIC_MESH_H

#include "cull.h"

#include <raylib.h>

typedef struct StaticPack StaticPack;   /* packed, in main memory */
typedef struct StaticMesh StaticMesh;   /* on the GPU */

/* The squares a mesh is split into: 'cells' x 'cells' of 'size' metres from
 * (x0, z0). A face belongs where its texcoords2 say, or, without, where its
 * middle lies. */
typedef struct StaticGrid {
    float x0, z0, size;
    int   cells;
    float block, vary;   /* made of blocks this big, in the mesh's own space: the shader gives each its shade (BLOCK_TONE_GLSL) */
    bool  lamps;
} StaticGrid;

/* For a shader that draws such meshes: call blockTonePlace() in the vertex
 * shader, multiply the colour with blockTone() in the fragment shader. */
#define BLOCK_TONE_VS_GLSL \
    "uniform vec2 blockTones;\n"      /* metres, how much; 0: no blocks */ \
    "out vec3 blockPlace;\n" \
    "void blockTonePlace(vec3 at, vec3 normal) { blockPlace = blockTones.x > 0.0 ? at / blockTones.x - normal * 0.5 : vec3(0.0); }\n"
#define BLOCK_TONE_FS_GLSL \
    "uniform vec2 blockTones;\n" \
    "in vec3 blockPlace;\n" \
    "float blockTone() {\n" \
    "    if (blockTones.x <= 0.0) return 1.0;\n" \
    "    float r = fract(sin(dot(floor(blockPlace + 0.001), vec3(127.1, 311.7, 74.7))) * 43758.5453);\n" \
    "    return 1.0 + (2.0 * r - 1.0) * blockTones.y;\n" \
    "}\n"

/* For a vertex shader that draws meshes with bones (static_mesh_draw_skinned):
 * call skinned(place) and skinnedTurn(normal), which change nothing in others. */
#define STATIC_MESH_BONES 43       /* three rows each: WebGL gives a vertex shader 256 */
#define SKIN_VS_GLSL \
    "in vec4 vertexBoneIndices;\n" \
    "in vec4 vertexBoneWeights;\n" \
    "uniform vec4 boneRows[129];\n" \
    "uniform float boned;\n" \
    "vec3 byBone(float bone, vec4 at) { int i = int(bone) * 3; return vec3(dot(boneRows[i], at), dot(boneRows[i + 1], at), dot(boneRows[i + 2], at)); }\n" \
    "vec3 byBones(vec4 at) {\n" \
    "    vec3 sum = byBone(vertexBoneIndices.x, at) * vertexBoneWeights.x;\n" \
    "    if (vertexBoneWeights.y > 0.0) sum += byBone(vertexBoneIndices.y, at) * vertexBoneWeights.y;\n" \
    "    if (vertexBoneWeights.z > 0.0) sum += byBone(vertexBoneIndices.z, at) * vertexBoneWeights.z;\n" \
    "    if (vertexBoneWeights.w > 0.0) sum += byBone(vertexBoneIndices.w, at) * vertexBoneWeights.w;\n" \
    "    return sum;\n" \
    "}\n" \
    "vec3 skinned(vec3 p) { return boned > 0.5 ? byBones(vec4(p, 1.0)) : p; }\n" \
    "vec3 skinnedTurn(vec3 n) { return boned > 0.5 ? normalize(byBones(vec4(n, 0.0))) : n; }\n"

/* Any thread. Takes the arrays of a mesh that was never uploaded and frees
 * them. Uses positions, normals and colours, and of a grid with `lamps` the
 * first texture coordinate: how much of its light a corner has from the sky,
 * the rest being lamps (skyShare in the fog shader). With boneIndices and
 * boneWeights it is a body that moves. NULL for an empty mesh. */
StaticPack *static_mesh_pack(Mesh *mesh, StaticGrid grid);
void        static_mesh_discard(StaticPack *p);

/* The rest is for the main thread. Uploads and frees the pack. */
StaticMesh *static_mesh_upload(StaticPack *p);
void        static_mesh_free(StaticMesh *m);
BoundingBox static_mesh_bounds(const StaticMesh *m);

/* Between begin and end every draw uses one shader and texture; uniforms of
 * that shader may be set in between, nothing else may draw. */
void static_mesh_begin(Shader shader, Texture2D texture);
void static_mesh_end(void);

/* A cell to leave out: bit (z * cells + x) of 'skip'. */
void static_mesh_draw(const StaticMesh *m, const Culler *c, u32 skip);
/* The whole mesh somewhere else (a tree); the caller has asked the culler. */
void static_mesh_draw_at(const StaticMesh *m, const Culler *c, Matrix transform, Color tint);

/* Where the bones of a body are, for the draws of meshes with bones that
 * follow: STATIC_MESH_BONES matrices from the rest to the pose. */
void static_mesh_pose(const Matrix *bones);
/* A mesh with bones, in that pose. The caller has asked the culler. */
void static_mesh_draw_skinned(const StaticMesh *m, Matrix transform, Color tint);

#endif
