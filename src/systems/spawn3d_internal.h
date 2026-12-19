/* =============================================================================
 * systems/spawn3d_internal.h: what the spawner's two files share
 * (systems/spawn3d.c: the tick and the despawning; spawn3d_try.c: one attempt)
 *
 * Not for games: the public side is systems/spawn3d.h.
 * ============================================================================= */
#pragma once

#include "systems/spawn3d.h"
#include "core/hash.h"

/* The layers of the spawner's random numbers (a hash's 'salt'): each use
 * its own, so the numbers of one never repeat those of another. */
enum {
    SPAWN3_SALT_RATE = 1,     /* the extra attempt of a fractional rate */
    SPAWN3_SALT_SPOT = 2,     /* where in the band (two numbers a try) */
    SPAWN3_SALT_GROUP = 3,    /* the group's size */
    SPAWN3_SALT_MEMBER = 4,   /* where its members stand */
    SPAWN3_SALT_MAKE = 5,     /* the number 'make' is handed */
};

/* A number in 0 .. just under 1 for this tick, 'rule', 'index' and 'salt':
 * a hash of the spawner's seed and its tick count (core/hash.h), so the
 * same World gives the same numbers on every machine, and no state is
 * kept for them. */
static inline float spawn3_random01(const Spawn3 *s, int rule, int index, int salt)
{
    return hash_lattice01(s->seed ^ (s->tick * 0x9E3779B97F4A7C15ull), salt, rule, index);
}

/* Notes an outcome: core/why.h's log (when one is attached), the counts by
 * reason, and the ring (an outcome of a rule already in it raises that
 * note's repeats). */
void spawn3_note(Spawn3 *s, int rule, int choice, int reason, Vec3 at, float a, float b, float c);

/* Frees 'slot' (its rule's count, the pool's). */
void spawn3_free_slot(Spawn3 *s, int slot);

/* Despawns 'slot' for 'reason': noted, the game told (but for
 * SPAWN3_GONE_LOST: its thing is already gone), the slot freed. */
void spawn3_despawn(Spawn3 *s, const Spawn3Game *g, int slot, int reason, float a, float b, float c);

/* The squared distance from 'at' to the nearest of 'n' players, the
 * player's number in '*which' (may be NULL; -1 with no players: the
 * distance is then huge). */
float spawn3_nearest_sq(const Spawn3Player *players, int n, Vec3 at, int *which);

/* One attempt of rule 'rule' round player 'player' of 'n' (spawn3d_try.c). */
void spawn3_try(Spawn3 *s, const Spawn3Game *g, int rule, const Spawn3Player *players, int n, int player, float daylight);
