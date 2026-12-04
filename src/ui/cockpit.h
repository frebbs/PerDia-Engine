/* =============================================================================
 * ui/cockpit.h: a cockpit drawn over a 3D view: a canopy frame and dash gauges
 *
 * render3d/chase3d.h gives a rigid cockpit EYE (an offset that takes the
 * craft's turn at once); this draws what sits round that eye, in the
 * 1920 x 1080 screen's units, after the world:
 *   - the CANOPY FRAME: two struts from the dash up and out to the top
 *     corners, a bow across the top, the dash line along the bottom with a
 *     hump in its middle (the coaming), a dark dash panel under it and a
 *     tint over the glass between them;
 *   - the DASH GAUGES, built from neon lines: a speed tape (a scale that
 *     scrolls past a caret, with the speed in figures), a throttle bar
 *     filled to the throttle, and an attitude ball (a horizon and a ladder of
 *     rungs moved by the pitch and turned by the roll, round a fixed mark).
 *
 * The frame is bolted to the craft, so with a rigid eye it stays put while
 * the world turns. To make it SWAY against the world (a head that lags a
 * roll, a rumble at speed, a hit) the game passes a CockpitPose: a small
 * roll about the style's pivot and an offset. Every point of the frame and
 * the gauges goes through cockpit_point, so they lean and shake together.
 * The frame's ends reach 'overscan' units past the screen's edges, so a
 * lean of a few degrees shows no gap at a corner.
 *
 * Everything is described by a CockpitStyle: where the struts, bow and dash
 * are, how wide and how curved, the colours, and where the gauges sit and
 * how big they are. A width, a size or a colour's alpha of 0 leaves that
 * piece out, so an all-zero style draws nothing at all.
 *
 * Pure drawing: nothing is kept between frames, every input is passed in
 * and only read during the call. The words on the gauges are drawn with
 * the vector font, which does not turn: they follow the pose's lean in
 * place, upright (a lean is a few degrees; the lines carry the turn).
 *
 * Used by labs/ (the COCKPIT lab). The pattern: a style struct with an
 * engine default (cockpit_style_default), the game changing the fields it
 * wants; each frame, after the world, cockpit_draw_frame then
 * cockpit_draw_gauges with this frame's pose and readings.
 *
 * Example (from labs/game/lab_cockpit.c):
 *     const CockpitStyle style = look(s->style);   // cockpit_style_default(), some fields changed
 *     const float rumble = RUMBLE * s->throttle * s->throttle;
 *     const CockpitPose pose = {
 *         .roll = lerpf(s->prev_sway, s->sway, alpha),
 *         .offset = vec2(rumble * SDL_sinf(time * 53.0f), lerpf(s->prev_dip, s->dip, alpha) + rumble * SDL_sinf(time * 71.0f + 1.0f)),
 *     };
 *     const CockpitReadings read = { .speed = s->speed, .throttle = s->throttle, .pitch = s->pitch, .roll = s->roll };
 *     cockpit_draw_frame(r, &style, &pose);
 *     cockpit_draw_gauges(r, &style, &pose, &read);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"

/* The cockpit's shape and look, in screen units of the 1920 x 1080 picture
 * BEFORE the pose's lean. Read during each call only. Curves are drawn as
 * 'segments' straight pieces; a curve's amount is how far its MIDDLE moves
 * from the straight line between its ends. */
typedef struct CockpitStyle {
    /* ---- the frame ---- */
    Vec2  pivot;          /* the point the pose's roll turns everything about */
    float overscan;       /* how far past the screen's edges the dash and the struts' ends reach */
    int   segments;       /* straight pieces in each curve (below 1: 1) */
    float dash_y;         /* the dash line's height at the screen's sides */
    float dash_rise;      /* how far its middle rises above that (the coaming) */
    float strut_foot;     /* how far in from each side a strut stands on the dash */
    float strut_head;     /* how far in from each side it meets the bow (negative: past the edge) */
    float strut_curve;    /* how far a strut's middle bows outwards */
    float strut_width;    /* a strut's band across; 0: no struts */
    float bow_y;          /* the bow's height at its ends (the struts' heads) */
    float bow_curve;      /* how far its middle sags down */
    float bow_width;      /* the bow's band across; 0: no bow */
    float line_width;     /* the neon edges of the struts, the bow and the dash; 0: no edges */
    Color line;           /* their colour */
    Color fill;           /* the struts' and the bow's solid bands */
    Color dash_fill;      /* the dash panel under the dash line */
    Color glass;          /* the tint over the glass inside the frame (its alpha: how strong) */
    /* ---- the gauges (cockpit_draw_gauges; each piece left out at a size of 0) ---- */
    Color gauge;          /* the gauges' outlines and figures */
    Color gauge_dim;      /* their scales' ticks */
    Color gauge_hot;      /* the carets, the throttle's fill, the horizon */
    float gauge_width;    /* their lines */
    float text_size;      /* their figures and labels; 0: no words */
    Vec2  tape_at;        /* the speed tape's middle */
    float tape_width, tape_height;
    float tape_step;      /* speed between two ticks of the scale */
    int   tape_ticks;     /* ticks along the tape's height (below 2: 2) */
    int   tape_label_every; /* a figure on every this-many-th tick (below 1: 1) */
    Vec2  throttle_at;    /* the throttle bar's middle */
    float throttle_width, throttle_height;
    Vec2  attitude_at;    /* the attitude ball's middle */
    float attitude_radius;
    float attitude_scale; /* screen units the horizon moves for each radian of pitch */
    float attitude_step;  /* radians of pitch between two rungs of the ladder */
} CockpitStyle;

/* A fighter's canopy, returned by value: struts standing on the dash 330
 * in from each side and running out to 40 past the top corners, 46 across
 * and bowed out by 40; a bow 34 across at y 120, sagging 50; the dash at
 * y 850 with a 60 rise; cyan edges (0.3, 0.9, 1.0) 2.5 wide over a dark
 * blue band (0.02, 0.03, 0.07, 0.96), a dash panel a little lighter, and a
 * faint blue glass (0.2, 0.5, 0.9, 0.06). The speed tape left of the
 * middle on the dash, the attitude ball in the middle, the throttle bar
 * right of it; a 40 overscan and 16 pieces a curve. A game changes what
 * it wants:
 *     CockpitStyle style = cockpit_style_default();
 *     style.line = HUD_COLOR;
 *     style.tape_step = 50.0f; */
CockpitStyle cockpit_style_default(void);

/* How the cockpit leans this frame: 'roll' radians about the style's
 * pivot (positive: clockwise on the screen, its right side down, the way a
 * craft rolling right turns seen from a camera that stayed level), then
 * moved by 'offset' screen units. {0} is the frame as the style draws it. */
typedef struct CockpitPose {
    float roll;
    Vec2  offset;
} CockpitPose;

/* What the gauges show. 'speed' in the game's own units (the tape's scale
 * is 'tape_step' of them a tick); 'throttle' 0..1 (clamped); 'pitch' and
 * 'roll' in radians, by render3d/orient3d.h's signs: pitch positive with
 * the nose DOWN, roll positive banked RIGHT. */
typedef struct CockpitReadings {
    float speed;
    float throttle;
    float pitch;
    float roll;
} CockpitReadings;

/* Where the screen point 'p' (in the unleaned picture) lands under 'pose':
 * turned by pose->roll about style->pivot, then moved by pose->offset. A
 * game hangs its own instruments on the cockpit with it, so they sway
 * along. */
Vec2 cockpit_point(const CockpitStyle *style, const CockpitPose *pose, Vec2 p);

/* The canopy frame under 'pose': the glass tint, the dash panel, the
 * struts and the bow as solid bands, then their neon edges and the dash
 * line. Draw it after the world and before the HUD. */
void cockpit_draw_frame(Renderer *r, const CockpitStyle *style, const CockpitPose *pose);

/* All three gauges at the style's places, showing 'read'. */
void cockpit_draw_gauges(Renderer *r, const CockpitStyle *style, const CockpitPose *pose, const CockpitReadings *read);

/* The speed tape alone, its middle at 'at' (unleaned): a box, ticks every
 * style->tape_step that scroll as the speed changes (higher speeds above),
 * a figure on every tape_label_every-th tick, and a caret with the speed
 * at the middle. Nothing at a width or height of 0. */
void cockpit_speed_tape(Renderer *r, const CockpitStyle *style, const CockpitPose *pose, Vec2 at, float speed);

/* The throttle bar alone, its middle at 'at': an outline, a fill up to
 * 'throttle' (0..1, clamped) and ticks at each quarter. */
void cockpit_throttle(Renderer *r, const CockpitStyle *style, const CockpitPose *pose, Vec2 at, float throttle);

/* The attitude ball alone, round 'at': its rim, the horizon and the
 * ladder's rungs (every style->attitude_step of pitch, kept inside the
 * rim) moved by 'pitch' and turned by 'roll' (signs as CockpitReadings),
 * and the craft's fixed mark at the middle. */
void cockpit_attitude(Renderer *r, const CockpitStyle *style, const CockpitPose *pose, Vec2 at, float pitch, float roll);
