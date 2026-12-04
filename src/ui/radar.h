/* =============================================================================
 * ui/radar.h: a round radar centred on the player's craft, for a 3D game
 *
 * The craft is at the middle with its nose up the screen. Each thing is
 * placed by where it is from the craft IN THE CRAFT'S OWN AXES (a Basis3,
 * render3d/orient3d.h: basis3_to_local): to its right is right on the
 * radar, ahead is up. A STALK from the blip shows how far above or below
 * the craft it is. Things beyond the radar's range sit on its rim, in
 * their direction, so nothing is lost off the edge.
 *
 * The parts, drawn in the order the game calls them:
 *   radar_begin    a dark glow behind it, the rim and a ring at half range
 *   radar_segment  a line of the world (a station's ring, a coast), drawn
 *                  where both ends are inside
 *   radar_blips    the things (ui/blip.h), with their stalks
 *   radar_marker   the craft's arrowhead at the middle
 * The look (colours, widths, ring segments) is the game's RadarStyle; the
 * size and range come from its numbers.
 *
 * A Radar is a small value made by radar_begin each frame (where it is,
 * the craft's place and axes, copied); nothing is kept between frames.
 * The orbit example's radar made general, vertex for vertex.
 *
 * Used by orbit/ (its fighter's radar, game/hud_draw.c). The pattern: a
 * style struct with an engine default (radar_style_default: orbit's look),
 * the game changing the fields it wants, and a per-frame value from
 * radar_begin that the other calls read. Drawing only: no state, nothing
 * kept.
 *
 * Example (from orbit/game/hud_draw.c):
 *     const RadarStyle style = { .radius = tune.radar_size, .range = tune.radar_range,
 *                                .rim = HUD_DIM, .rim_width = 1.5f, .rim_segments = 40,
 *                                .marker = HUD_COLOR, .marker_width = 2.0f, .marker_nose = 9.0f, .marker_wing = 6.0f };
 *     const Basis3 b = flight_basis_at(f, alpha);
 *     Radar radar;
 *     radar_begin(&radar, r, c, vec3_lerp(f->prev_pos, f->pos, alpha), &b, &style);
 *     radar_segment(&radar, r, ring_a, ring_b, 1.5f, color_scale(HUD_COLOR, 0.5f));
 *     radar_blips(&radar, r, blips, count, &style);   // a local HudBlip array
 *     radar_marker(&radar, r, &style);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"
#include "render3d/orient3d.h"
#include "ui/blip.h"

/* The radar's size, range and look, filled by the game (often from its
 * tuning) and read during each call. */
typedef struct RadarStyle {
    float radius;          /* screen units */
    float range;           /* world units at the rim */
    Color back;            /* the glow behind, 'back_scale' x radius wide */
    float back_scale;      /* the glow's radius, times 'radius' */
    Color rim;             /* the outer ring */
    float rim_width;
    int   rim_segments;    /* straight lines making the ring (more: rounder) */
    Color inner;           /* the ring at half the range */
    float inner_width;
    int   inner_segments;
    float stalk_width;     /* a blip's stalk: its blip's colour times 'stalk_dim' */
    float stalk_dim;       /* 0..1: its share of its blip's colour */
    float stalk_max;       /* the longest stalk, a share of the radius */
    Color marker;          /* the craft's arrowhead: a nose 'marker_nose' up, wings 'marker_wing' out and down */
    float marker_width;
    float marker_nose, marker_wing;
} RadarStyle;

/* The orbit example's radar (its game/hud_draw.c and data/tuning.cfg),
 * returned by value: 110 units across the middle to the rim, 2400 world
 * units to the rim; a dark blue glow 1.1 x the radius; a dim blue rim
 * (0.3, 0.6, 0.8, 0.8) 1.5 wide in 40 lines, and the half-range ring at
 * half that brightness, 1 wide in 28; stalks 1.5 wide at 0.6 of their
 * blip's colour, at most half the radius; a cyan arrowhead (0.3, 0.9, 1.0)
 * 2 wide, its nose 9 up and its wings 6 out. A game sets its own size and
 * range:
 *     RadarStyle style = radar_style_default();
 *     style.radius = tune.radar_size;
 *     style.range = tune.radar_range; */
RadarStyle radar_style_default(void);

/* One frame's radar, set by radar_begin and read by the calls after it. A
 * small value: keep it on the stack for the frame. */
typedef struct Radar {
    Vec2   centre;
    float  radius;
    float  scale;    /* screen units per world unit: radius / range */
    Vec3   pos;      /* the craft */
    Basis3 basis;    /* its axes (a copy) */
} Radar;

/* Sets '*rd' (out) up at 'centre' for a craft at 'pos' turned as '*basis'
 * (copied) and draws the glow and the rings. 'style' (read during the call
 * only, not NULL) gives the radius and range too. A range of 0 or less
 * counts as a tiny one (everything off the centre sits on the rim), never a
 * division by zero. */
void radar_begin(Radar *rd, Renderer *r, Vec2 centre, Vec3 pos, const Basis3 *basis, const RadarStyle *style);

/* Where the world point 'p' is on the radar, not kept inside the rim; its
 * place in the craft's axes goes to '*local' (may be NULL). */
Vec2 radar_point(const Radar *rd, Vec3 p, Vec3 *local);

/* The world segment a..b as a line on the radar, if both ends are inside
 * the rim (else nothing: a long line is cut into short ones by the game). */
void radar_segment(const Radar *rd, Renderer *r, Vec3 a, Vec3 b, float width, Color color);

/* The blips: each a square at its place (on the rim if beyond the range),
 * with its stalk drawn first. 'blips' (count of them) is only read during
 * the call. */
void radar_blips(const Radar *rd, Renderer *r, const HudBlip *blips, int count, const RadarStyle *style);

/* The craft's arrowhead at the middle. */
void radar_marker(const Radar *rd, Renderer *r, const RadarStyle *style);
