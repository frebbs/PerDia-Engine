/* =============================================================================
 * systems/rack.h: a rack of weapons (or tools, or spells) with ammo and levels
 *
 * Up to RACK_MAX slots, numbered by the game (its own enum of weapons):
 * each has rounds left and a most it holds, a level (1 .. max_level), and
 * may be UNLIMITED (it never runs out: the standard gun). One slot is in
 * hand. Choosing skips slots that cannot be used; spending the last round
 * puts the FALLBACK slot in hand. What a weapon does, its numbers and its
 * names are the game's; this is only the bookkeeping, so any game with
 * collected weapons can use it.
 *
 * A plain struct, owned by the game (in its World), no allocation. No
 * events: each call returns what changed, and the game emits its own.
 * rack_init sets the shape; then each slot's capacity and whether it is
 * unlimited are given with rack_set_slot (or written into capacity[] and
 * unlimited[] directly, as orbit does: the same thing). There is no params
 * struct. Used by orbit's weapons.
 *
 * Example (from orbit/game/arms.c and loot.c, with rack_set_slot):
 *     rack_init(r, WEAPON_COUNT, tune.weapon_levels, WEAPON_PULSE);
 *     for (int k = 0; k < WEAPON_COUNT; k++) rack_set_slot(r, k, tune.weapon_capacity[k], k == WEAPON_PULSE);
 *     const int took = rack_add(&w->rack, (int)p->weapon, tune.crate_rounds[p->weapon]);
 *     if (took == 0) rack_upgrade(&w->rack, (int)p->weapon);
 *     if (weapon != WEAPON_PULSE) rack_spend(&w->rack);
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The most slots a rack has: the size of its arrays. */
enum { RACK_MAX = 8 };

/* The slots, by the game's own numbers, as parallel arrays (slot s is
 * ammo[s], capacity[s], level[s], unlimited[s]). */
typedef struct Rack {
    int  count;                 /* slots in use: 0 .. count-1 */
    int  ammo[RACK_MAX];        /* rounds left (an unlimited slot's is not used) */
    int  capacity[RACK_MAX];    /* the most rounds a slot holds */
    int  level[RACK_MAX];       /* 1 .. max_level */
    bool unlimited[RACK_MAX];   /* never runs out */
    int  max_level;
    int  selected;              /* the slot in hand */
    int  fallback;              /* the slot taken when the one in hand runs out (unlimited, as a rule) */
} Rack;

/* 'count' slots (clamped to 0 .. RACK_MAX), all at level 1 with no rounds,
 * room for nothing, none unlimited; 'fallback' in hand (0 if out of range).
 * 'max_level' is at least 1. Every field is written. */
void rack_init(Rack *r, int count, int max_level, int fallback);

/* Slot 's' holds at most 'capacity' rounds (0 or more) and never runs out
 * if 'unlimited'; its rounds and level are not touched. Call it for each
 * slot after rack_init. A slot outside 0 .. count-1 is ignored. */
void rack_set_slot(Rack *r, int s, int capacity, bool unlimited);

/* True if slot 's' can be used now (unlimited, or with rounds). */
bool rack_ready(const Rack *r, int s);

/* Takes slot 's' in hand if it is ready; false if not. */
bool rack_select(Rack *r, int s);

/* Takes the next ready slot after the one in hand ('step' +1) or before it
 * (-1), wrapping round. Nothing changes if no other slot is ready. */
void rack_cycle(Rack *r, int step);

/* Adds rounds to slot 's', up to its capacity; returns how many were taken
 * (0 for an unlimited slot, a slot out of range, or a full one). */
int rack_add(Rack *r, int s, int rounds);

/* Raises slot 's' one level; false (nothing changed) at the top. */
bool rack_upgrade(Rack *r, int s);

/* Spends a round of the slot in hand (an unlimited one spends nothing and
 * returns false). True if that emptied it, and the fallback is now in hand. */
bool rack_spend(Rack *r);
