/* sim_fingerprint.h - do two builds play by the same rules?
 *
 * SIM_VERSION only helps when it was bumped. The fingerprint is the hash of
 * two short scripted runs, so a client and a server built from different
 * sources notice it when they connect, not as a desync minutes later. It
 * does not cover every rule: equal fingerprints are a good sign, different
 * ones are proof.
 */
#ifndef PG_SIM_FINGERPRINT_H
#define PG_SIM_FINGERPRINT_H

#include "../core/base.h"

/* Simulates a few seconds of play; call it once and keep the result.
 * Returns 0 only if there is no memory. */
u64 sim_fingerprint(void);

#endif
