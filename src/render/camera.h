/* =============================================================================
 * render/camera.h: a view onto a world bigger than the screen
 *
 * A game's world has its own coordinates ("world units"), and it may be
 * much wider or taller than the 1920 x 1080 screen. The Camera says which
 * part of it is on screen: 'pos' is the world point shown at the centre of
 * the screen, 'zoom' how much bigger than life it is drawn (1 = one world
 * unit is one screen unit; 0.5 shows twice as much world each way).
 *
 * Draw the world between camera_begin and camera_end: everything drawn in
 * between is given in WORLD coordinates and lands in the right place. Draw
 * the HUD after camera_end, in screen coordinates, so it stays put.
 *
 * The camera moves in the game's fixed ticks, like everything else, so it
 * keeps where it was the tick before ('prev_pos') and camera_begin draws
 * from in between the two: scrolling is smooth at any frame rate.
 *
 * A Camera is a few floats: embed it in the World. A game with one screen
 * needs none. The functions move it (in the World's tick) or read it
 * through a const pointer (while drawing); nothing is allocated. Used by
 * arena and rooms.
 *
 * Example (from arena/game/world.c and arena/game/world_draw.c):
 *     camera_init(&w->camera, vec2(tune.player_start_x, (float)GAME_HEIGHT * 0.5f));
 *     camera_follow(&w->camera, vec2(p->body.pos.x + p->aim.x * tune.camera_lead, w->camera.pos.y), rate, dt);
 *     ...
 *     camera_begin(&w->camera, r, alpha, shake_offset(&w->shake, tune.shake_max, w->shake_strength, w->time));
 *     draw_enemies(w, r, art, alpha);   // in world coordinates
 *     camera_end(r);
 *     draw_hud(w, r);                   // in screen coordinates
 * ============================================================================= */
#pragma once

#include "core/math.h"
#include "render/renderer.h"

/* Where the view is and how big it draws; a plain value embedded in the World. */
typedef struct Camera {
    Vec2  pos, prev_pos;   /* the world point at the centre of the screen, now and one tick ago */
    float zoom;            /* 1 = life size; below 1 shows more of the world */
} Camera;

/* A camera looking at 'pos' at life size. */
void camera_init(Camera *c, Vec2 pos);

/* One tick of following: moves the camera towards 'target', covering the
 * share 'rate' x dt of the distance left (a high rate sticks to the target,
 * a low one drifts after it; rate x dt of 1 or more jumps straight there). */
void camera_follow(Camera *c, Vec2 target, float rate, float dt);

/* Keeps the VIEW inside the world's edges 'min' .. 'max' (world units): the
 * camera stops before the screen would show anything outside them. A world
 * smaller than the view is centred. Call after camera_follow. */
void camera_clamp(Camera *c, Vec2 min, Vec2 max);

/* The world coordinates of the view's top-left and bottom-right corners,
 * written through the two OUT pointers (neither may be NULL). */
void camera_view(const Camera *c, Vec2 *top_left, Vec2 *bottom_right);

/* A point in the world -> where it is on the screen, and the other way
 * (what the mouse is pointing at). Both use the camera's current 'pos'
 * (not the in-between one camera_begin draws from). */
Vec2 camera_to_screen(const Camera *c, Vec2 world);
Vec2 camera_to_world(const Camera *c, Vec2 screen);

/* Everything drawn from here to camera_end is in world coordinates (it sets
 * the renderer's scale and offset, so do not SET them yourself in between;
 * renderer_push_scale / renderer_pop_scale nest inside the zoom, as
 * particles_draw and shots2d_draw do). 'alpha'
 * (0..1) is how far the frame is between the last tick and the next;
 * 'shake' is added on screen (a screen-shake offset, or zero). */
void camera_begin(const Camera *c, Renderer *r, float alpha, Vec2 shake);

/* Back to screen coordinates (for the HUD). */
void camera_end(Renderer *r);
