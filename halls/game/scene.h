/* =============================================================================
 * game/scene.h: the 3D scene of PerDia Halls (game/scene_draw.c) and its HUD
 * (game/hud_draw.c), drawn by world_draw (game/world_draw.c)
 *
 * Drawing only READS the World. The level's brushes, the props, the doors,
 * pickups, barrels and walkers all go into one lit Depth3 pass
 * (render3d/depth3d.h) through the world toolset's shapes (render3d/props3d.h).
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "game/world.h"

enum { SCENE_MAX_LAMPS = 8 };

/* Everything of the world into the pass, seen from 'eye' (the lamp posts'
 * lights into 'lamps', at most SCENE_MAX_LAMPS; returns how many). */
int scene_draw_world(Depth3 *d, const World *w, Vec3 eye, float alpha, Depth3Light *lamps);
/* The gun in the player's hands (after depth3_end_casters: it casts no shadow). */
void scene_draw_gun(Depth3 *d, const World *w, Vec3 eye, float yaw, float pitch);
/* The HUD over it all. */
void hud_draw(const World *w, Renderer *r);
