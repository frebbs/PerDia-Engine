/* =============================================================================
 * physics/shots2d.h: shots in 2D, in a fixed pool of slots
 *
 * Shots appear and vanish all the time. Calling malloc and free for each
 * would be slow and risk leaks, so a Shots2D reserves SHOTS2D_MAX slots
 * once, inside itself, and flags each one alive or not: firing takes the
 * FIRST free slot (always the first, so a replay fires into the same slots
 * and visits them in the same order), and a shot that dies just clears
 * its flag. Each tick a shot moves by its velocity and remembers where it
 * was ('prev_pos'), so it can be drawn smoothly between ticks.
 *
 * What a shot IS stays the game's: 'kind' holds the game's own enum,
 * 'user' a number of its own (how many enemies a bolt may still pierce),
 * 'last_hit' the last thing it went through (-1: none) and 'flags' bits of
 * its own (counts as a miss when it leaves the screen).
 *
 * Drawing: a STREAK (a short bar along the flight), a HOT streak (a wide
 * coloured body with a white-hot core, for shots that must stand out from
 * any background), and an ARROW pointing the way it flies, for the colour
 * aid (render/renderer.h's style.colour_aid): enemy shots then differ from
 * the player's by shape, not only by colour.
 *
 * Ownership: plain data (no malloc), about 5 KB: embed it in the World.
 * A pointer to a slot (shots2d_spawn) stays valid as long as the pool, but
 * the slot is reused once its shot dies: don't keep it across ticks. No
 * events go out: the game tests its shots against its own things.
 *
 * Example (from tests/test_parts.c; no example game uses it yet):
 *     static Shots2D pool;
 *     shots2d_clear(&pool);
 *     Shot2D *s = shots2d_spawn(&pool, muzzle, vec2(0.0f, -600.0f));
 *     if (s != NULL) s->kind = SHOT_PLAYER;           // the game's own enum
 *     shots2d_update(&pool, dt, vec2(1920.0f, 1080.0f), 64.0f);
 *     // drawing:
 *     const Shot2DLook look = { .scale = 0.7f, .width = 4.0f, .length = 28.0f, .color = { 1.0f, 0.5f, 0.2f, 1.0f } };
 *     shots2d_draw(&pool, r, alpha, &look, SHOT2D_STREAK);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint32 */
#include "core/math.h"
#include "render/renderer.h"

/* How many shots a pool holds at once. */
enum { SHOTS2D_MAX = 128 };

/* One slot of the pool: a shot, alive or not. The game reads and writes its
 * fields directly (set alive = false to end it). */
typedef struct Shot2D {
    Vec2   pos;        /* this tick                                    */
    Vec2   prev_pos;   /* last tick (for drawing between ticks)        */
    Vec2   vel;        /* units per second                             */
    bool   alive;
    int    kind;       /* the game's own (0 when fired)                */
    int    user;       /* the game's own number (0 when fired)         */
    int    last_hit;   /* the game's index of what it last hit, -1 none */
    Uint32 flags;      /* the game's own bits (0 when fired)           */
} Shot2D;

/* The pool: SHOTS2D_MAX slots, owned by whoever embeds it. */
typedef struct Shots2D {
    Shot2D items[SHOTS2D_MAX];   /* the whole array lives INSIDE the struct */
} Shots2D;

/* Every slot free. */
void shots2d_clear(Shots2D *pool);

/* A new shot in the first free slot, or NULL if all are in use (the shot
 * simply does not happen). The returned pointer is into the pool (borrowed:
 * set kind, user, flags through it now). Every field is reset: prev_pos
 * starts at pos, so its first drawn frame does not slide in from wherever
 * the slot's last shot was, and last_hit is -1. */
Shot2D *shots2d_spawn(Shots2D *pool, Vec2 pos, Vec2 vel);

/* How many shots are alive, and how many of them have kind 'kind'. */
int shots2d_count(const Shots2D *pool);                 /* live shots */
int shots2d_count_kind(const Shots2D *pool, int kind);  /* live shots of one kind */

/* One tick: every live shot moves by vel * dt (prev_pos keeps where it
 * was); one more than 'margin' outside the area (0, 0)-(area.x, area.y) dies. */
void shots2d_update(Shots2D *pool, float dt, Vec2 area, float margin);

/* Where a shot is drawn, 'alpha' (0..1) of the way from last tick to this. */
static inline Vec2 shot2d_at(const Shot2D *s, float alpha)
{
    return vec2_lerp(s->prev_pos, s->pos, alpha);
}

/* How a shot is drawn: filled in by the game, passed by const pointer. All
 * sizes are design sizes, drawn at 'scale' round the shot
 * (renderer_push_scale: inside a camera its zoom still applies). 'color'
 * may be HDR (above 1) to glow. Start from shot2d_look_default; in a
 * designated initialiser of your own a field left out is 0, so then set
 * 'scale' (1 = design size) and every size the style uses. */
typedef struct Shot2DLook {
    float scale;
    float width, length;             /* the streak; the hot shot's body */
    float core_width, core_length;   /* the hot shot's core             */
    Color color, core;
} Shot2DLook;

/* A plain 2D shot, returned by value: at design size (scale 1), a streak
 * 4 wide and 24 long in a glowing cyan (0.3, 0.9, 1.0 times 1.6); for the
 * hot style a white-hot core (2, 2, 2) 2 wide and 20 long. A game changes
 * what it tunes:
 *     Shot2DLook look = shot2d_look_default();
 *     look.length = tune.shot_length; */
Shot2DLook shot2d_look_default(void);

/* Which of the three drawings shots2d_draw uses for every shot. */
typedef enum Shot2DStyle { SHOT2D_STREAK, SHOT2D_HOT, SHOT2D_ARROW } Shot2DStyle;

/* A bar 'width' x 'length': upright when the shot flies straight up or down
 * (vel.x 0), else a line of that length along its flight. */
void shot2d_draw_streak(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look);

/* The body ('color') then the thinner, shorter core ('core') on top, along
 * its flight (straight down if it has no speed), so a rim shows all round. */
void shot2d_draw_hot(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look);

/* An arrow 28 design units long pointing the way it flies (none if it has
 * no speed), in look->color at look->scale. */
void shot2d_draw_arrow(Renderer *r, const Shot2D *s, float alpha, const Shot2DLook *look);

/* Every live shot of the pool in one style. */
void shots2d_draw(const Shots2D *pool, Renderer *r, float alpha, const Shot2DLook *look, Shot2DStyle style);
