/* =============================================================================
 * render3d/billboard.h: upright pictures standing in a 3D view
 *
 * A BILLBOARD is a flat picture that always faces the camera, standing
 * upright at a point of the world: a tree, a post, a puff of smoke. Seen
 * from the side it would vanish, so it simply never is: it turns with the
 * view. A View3 never rolls (render3d/view3d.h), so "upright" stays upright
 * on the screen. A camera that rolls (View3R, render3d/orient3d.h) has its
 * own form, billboard3_draw_roll: the picture still stands upright in the
 * WORLD, so on the screen it leans as the horizon does.
 *
 * The picture can be part of an atlas: (uv0, uv1) are its top left and
 * bottom right corners in the texture (each 0..1). Its bottom edge stands
 * on 'base'; its size is in world units, so it shrinks with distance.
 *
 * DEPRECATED FOR 3D GAMES (engine 0.32): pictures in a 3D world are kept
 * for the games that use them, and nothing is removed, but a new 3D game
 * draws vector shapes and meshes (render3d/mesh3d.h, the lit pass's
 * render3d/depth3d_mesh.h) instead; a better 3D picture path may come later.
 * Sprites stay what a 2D game draws with.
 *
 * Used by no example game yet (orbit/ ships vectors only); a tree drawn as
 * a picture from the atlas is the kind of thing it is for. A pure drawing
 * call: nothing is kept between calls; the view and the texture are only
 * read during it.
 *
 * Example (from tests/test_render3d.c; through a camera rolled a quarter turn):
 *     billboard3_draw_roll(r, &rolled, &tex, vec3(0.0f, 0.0f, 100.0f), 20.0f, 100.0f,
 *                          vec2(0.25f, 0.0f), vec2(0.5f, 0.5f), (Color){ 1, 1, 1, 1 });
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"
#include "render/texture.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

/* Draws 'tex' (the part from uv0 to uv1) 'width' x 'height' world units,
 * standing on 'base', times 'tint'. False (nothing drawn) if the base or
 * the top is nearer than the near plane, or 'tex' is NULL or not loaded.
 * The texture and the view are borrowed: only read during the call. */
bool billboard3_draw(Renderer *r, const View3 *v, const Texture *tex, Vec3 base, float width, float height,
                     Vec2 uv0, Vec2 uv1, Color tint);

/* The same picture through a camera that can roll ('v', borrowed). Its
 * bottom and top are projected through the rolled camera, and its width
 * runs along the world's level direction across the view (the un-rolled
 * camera's right), so the picture leans with the horizon. With no roll it
 * draws what billboard3_draw draws through &v->base. False as
 * billboard3_draw. */
bool billboard3_draw_roll(Renderer *r, const View3R *v, const Texture *tex, Vec3 base, float width, float height,
                          Vec2 uv0, Vec2 uv1, Color tint);
