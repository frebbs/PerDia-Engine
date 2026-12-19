/* =============================================================================
 * render3d/props3d_controls.h: the CONTROLS of a level drawn into the lit
 * pass: a switch on a wall, and a lift's platform
 *
 * WHAT. Two shapes for the world toolset's usable things, in the manner of
 * render3d/props3d.h: a params struct from its *_default (a value: change
 * its colours and sizes), a draw call that reads it and adds faces to the
 * Depth3 (BORROWED: between depth3_begin and depth3_end). Vectors only, no
 * pictures; nothing allocates, owns memory or keeps state.
 *   a SWITCH: a plate on a wall, a lever thrown from down (off) to up (on),
 *     and a lamp on the plate red while off, green while on. Its state is
 *     systems/switches3d.h's (switches3_lever: 0 off .. 1 on, eased);
 *   a LIFT's PLATFORM: a deck over a box, edged with warning stripes and a
 *     glowing rim while it moves (systems/lifts3d.h's brush, at its offset).
 *
 * PLACED BY A FRAME (render3d/shape3d.h): a switch's frame is the middle of
 * its plate, the plate's face looking along the frame's z (frame3_yaw with
 * the switch's yaw). A platform is drawn from its box in the world.
 *
 * Example (from halls/game/scene_draw.c):
 *     const Switch3 *s = &w->switches.items[k];
 *     const Frame3 f = frame3_yaw(s->pos, s->yaw);
 *     props3_switch(d, &f, &look, switches3_lever(&w->switches, k, alpha));
 * ============================================================================= */
#pragma once

#include "render3d/props3d.h"

/* A SWITCH's look (props3_switch_default). */
typedef struct Props3Switch {
    float width, height, depth;   /* the plate's size, metres (x across, y up, z out of the wall) */
    float lever_length;           /* the lever's length from its pivot */
    float throw_angle;            /* radians the lever leans from straight out, down when off, up when on */
    Paint plate, lever, knob;
    Paint lamp_off, lamp_on;      /* the plate's lamp: its colour and glow off and on */
} Props3Switch;

/* The engine's switch: a 0.3 x 0.44 m plate, a 0.22 m lever thrown 40
 * degrees either way, a red lamp turning green. */
Props3Switch props3_switch_default(void);

/* Draws a switch on frame 'f' (the plate's middle, its face along f's z),
 * its lever 'lever' of the way thrown (0 off .. 1 on). Read only. */
void props3_switch(Depth3 *d, const Frame3 *f, const Props3Switch *s, float lever);

/* A LIFT PLATFORM's look (props3_platform_default). */
typedef struct Props3Platform {
    Paint deck, body, stripe;     /* the top, the sides, the warning stripes along the edges */
    Paint rim;                    /* the glowing rim drawn while it moves */
    float stripe_width;           /* metres */
} Props3Platform;

/* The engine's platform: a grey deck on a dark body, yellow stripes, an amber rim. */
Props3Platform props3_platform_default(void);

/* Draws the platform filling the box lo..hi (the lift's brush at its
 * offset now); 'moving' 0..1 lights its rim. Read only. */
void props3_platform(Depth3 *d, Vec3 lo, Vec3 hi, const Props3Platform *p, float moving);
