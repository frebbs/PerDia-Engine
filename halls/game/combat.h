/* =============================================================================
 * game/combat.h: the gun, and the engine's systems wired to the World
 *
 * The parts of a tick that turn the engine's events into the game's: what a
 * pickup gives, what a door says, a walker's blow, a blast's damage, the
 * score. Rules only (inside world_update); see game/combat.c.
 * ============================================================================= */
#pragma once

#include "game/world.h"

/* FIRE held: a shot along the view when the gun is ready (hitscan: the
 * nearest wall, door, walker or barrel on its line takes it). */
void combat_fire(World *w, const Input *in, float dt);
/* The pool's tick, and the player collecting what it touches. */
void combat_pickups(World *w, float dt);
/* The doors' tick with every body near them, and what they say. */
void combat_doors(World *w, float dt);
/* The walkers' tick, their blows on the player, keeping bodies apart. */
void combat_walkers(World *w, float dt);
/* The barrels' tick: fuses, blasts and their damage. */
void combat_hazards(World *w, float dt);
/* game/respond.c: the lifts' tick with every body (first in a tick: the player's carry into
 * w->carry, the walkers' added to their feet); the switches' tick and the player's USE;
 * the areas, the lamps and the links (last in a tick), and the walking map relinked. */
void combat_lifts(World *w, float dt);
void combat_use(World *w, const Input *in, float dt);
void combat_links(World *w, float dt);
/* Points, times the difficulty's; may earn an extra life. */
void combat_add_score(World *w, int points, Vec3 at);
/* 'amount' damage to the player (a death at none left). */
void combat_hurt_player(World *w, int amount, Vec3 from);
