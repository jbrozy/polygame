/* aethran.h - deterministic Phase 1 prototype of the AETHRAN language.
 *
 * The prototype deliberately exposes a small, composable language instead of
 * a spell table: scalar expressions over named world properties, predicates,
 * and guarded state transformations. The ASCII spelling is used by the first
 * in-game editor; the mathematical operators map directly to the specification.
 */
#ifndef PG_AETHRAN_H
#define PG_AETHRAN_H

#include "sim.h"

typedef enum AethranStatus {
    AETHRAN_OK = 0,
    AETHRAN_ERR_EMPTY,
    AETHRAN_ERR_LEX,
    AETHRAN_ERR_PARSE,
    AETHRAN_ERR_TYPE,
    AETHRAN_ERR_SEMANTIC,
    AETHRAN_ERR_RESOURCE,
    AETHRAN_ERR_LIMIT,
} AethranStatus;

typedef enum AethranKnowledge {
    AETHRAN_UNKNOWN = 0,
    AETHRAN_OBSERVED,
    AETHRAN_SUSPECTED,
    AETHRAN_CONFIRMED,
    AETHRAN_PROVEN,
} AethranKnowledge;

typedef struct AethranError {
    AethranStatus status;
    u32 offset;
    char message[128];
} AethranError;

typedef struct AethranResources {
    u32 energy;
} AethranResources;

typedef struct AethranProgram AethranProgram;

typedef struct AethranPreview {
    bool has_action;
    bool has_guard;
    u8   spell_shape;
    u32  cost;
    u32  depth;
} AethranPreview;

/* Parses, type-checks and semantically validates one bounded transformation. */
AethranStatus aethran_compile(const char *source, AethranProgram **out, AethranError *error);
void          aethran_free(AethranProgram *program);

/* Executes atomically against the deterministic simulation state. */
AethranStatus aethran_execute(const AethranProgram *program, SimState *sim,
                              AethranResources *resources, AethranError *error);

const char *aethran_status_string(AethranStatus status);
u32         aethran_cost(const AethranProgram *program);
u32         aethran_max_depth(const AethranProgram *program);
bool        aethran_preview(const AethranProgram *program, AethranPreview *preview);

#endif
