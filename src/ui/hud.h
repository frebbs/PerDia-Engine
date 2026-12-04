/* =============================================================================
 * ui/hud.h: putting things on the screen's edges and corners
 *
 * A game's HUD (score, lives, a map, a weapon, a message) sits at places
 * that differ from game to game: one wants the score top-left, another
 * bottom-centre. Instead of writing pixel positions, a game names an ANCHOR
 * (one of nine: the four corners, the four edge middles, the centre) and a
 * margin, and asks where that is. Text is lined up to match: left-aligned
 * at a left anchor, right-aligned at a right one, centred in the middle.
 *
 * Anchors are numbers 0..8, so a game can keep them in its tuning file and
 * move its HUD about without a rebuild:
 *
 *     0 top-left      1 top-centre      2 top-right
 *     3 middle-left   4 centre          5 middle-right
 *     6 bottom-left   7 bottom-centre   8 bottom-right
 *
 * Everything is in game units on the 1920 x 1080 screen (not the world:
 * draw the HUD after camera_end).
 *
 * Pure functions of their arguments (no state of their own); the drawing
 * calls write into the Renderer handed in and keep no pointer to anything.
 * Used by arena, sample, rooms and orbit for their HUDs, and by the
 * engine's inventory bar (ui/inventory.h).
 *
 * Example (from arena/game/world_draw.c):
 *     const float m = tune.hud_margin, top = tune.hud_text_y;
 *     const float size = hud_size(r, tune.hud_text_size, tune.hud_large_scale);
 *     const HudAnchor score = (HudAnchor)tune.hud_score_anchor;
 *     char text[96];
 *     snprintf(text, sizeof text, "%07d", w->score);
 *     hud_text(r, score, m, top, 0, text, size, HUD_COLOR);
 * ============================================================================= */
#pragma once

#include "core/math.h"
#include "render/font.h"
#include "render/renderer.h"

/* The nine anchors, numbered row by row (0..8, as in the table above), so
 * 'anchor % 3' is the column and 'anchor / 3' the row (hud_column and
 * hud_row do that sum, with the range checked). HUD_ANCHOR_COUNT is not an
 * anchor: it counts them. */
typedef enum HudAnchor {
    HUD_TOP_LEFT, HUD_TOP_CENTRE, HUD_TOP_RIGHT,
    HUD_MIDDLE_LEFT, HUD_CENTRE, HUD_MIDDLE_RIGHT,
    HUD_BOTTOM_LEFT, HUD_BOTTOM_CENTRE, HUD_BOTTOM_RIGHT,
    HUD_ANCHOR_COUNT
} HudAnchor;

/* The anchor's column: 0 left, 1 centre, 2 right. An anchor out of range
 * (a number from a tuning file that is not 0..8) counts as the top-left: 0. */
int hud_column(HudAnchor anchor);

/* The anchor's row: 0 top, 1 middle, 2 bottom; 0 for one out of range. */
int hud_row(HudAnchor anchor);

/* The point of the screen that 'anchor' names, 'margin_x' in from the side
 * edges and 'margin_y' in from the top or bottom. (A centre anchor ignores
 * the margin on the axis it is centred on. An anchor out of range is the
 * top-left.) */
Vec2 hud_place(HudAnchor anchor, float margin_x, float margin_y);

/* How text at that anchor lines up: left, centre or right. */
FontAlign hud_align(HudAnchor anchor);

/* Draws 'text' at the anchor, 'line' lines of 'size' further into the
 * screen (line 0 is at the margin; line 1 is the next line down from a top
 * anchor, the next line UP from a bottom one), lined up to suit the anchor.
 * A row of text 'size' tall always fits inside the margin. */
void hud_text(Renderer *r, HudAnchor anchor, float margin_x, float margin_y, int line, const char *text, float size, Color color);

/* ---- The large HUD (Settings > Accessibility > HUD SIZE) ---------------------
 * With HUD SIZE: LARGE the renderer's style has 'hud_large' set, and a
 * game draws its HUD 'large_scale' times bigger (its own tuned number,
 * usually tune.hud_large_scale). */

/* 'size' as the HUD draws it: size * large_scale with the large HUD on,
 * else 'size' itself. */
float hud_size(const Renderer *r, float size, float large_scale);

/* The scale itself: 'large_scale' with the large HUD on, else 1. */
float hud_size_scale(const Renderer *r, float large_scale);

/* Where a HUD position laid out at scale 1 goes at 'scale' when the piece
 * grows AWAY from the line 'origin' (a screen edge, the centre, a strip):
 * origin + (v - origin) * scale. A piece that hangs from the left edge
 * grows to the right, one at the right edge to the left, so nothing
 * slides off the screen. Works for x or y. */
float hud_grow(float v, float origin, float scale);

/* ---- A bar showing a share (health, fuel, shield, a boss's life) -------------
 * A filled part 'share' (0..1, clamped) of the bar's width, from the left,
 * with an optional box under it and an optional frame round it. The style
 * says what is drawn; zero fields draw nothing extra, so a style needs
 * only what it uses:
 *
 *     static const HudBarStyle FUEL = { .centred = true, .fill = { 0.3f, 0.9f, 1.0f, 1.0f },
 *         .fill_alpha = 0.8f, .frame = { 0.3f, 0.6f, 0.8f, 0.8f }, .frame_width = 1.5f };
 *     hud_bar(r, vec2(960.0f, 1040.0f), 360.0f, 20.0f, fuel_share, w->time, &FUEL);
 *
 * Optional LOW warning: below 'low_share' the fill takes the colour 'low'
 * and, if 'blink_period' is above 0, blinks: dimmed to 'blink_dim' of
 * itself for the first half of each period of 'time' (seconds). A player
 * who chose REDUCE FLASHING (renderer style) sees it steady. */
typedef struct HudBarStyle {
    bool  centred;       /* 'at' is the bar's middle (true) or the middle of its LEFT end (false) */
    Color fill;          /* the filled share's colour */
    float fill_alpha;    /* the fill's opacity in place of fill.a; 0 or less: fill.a as it is */
    Color back;          /* a box under the whole bar (alpha 0: none) */
    float back_grow;     /* how much wider and taller than the bar that box is (in all, not per side) */
    Color frame;         /* an outline round the bar (alpha 0 or frame_width 0: none) */
    float frame_width;
    float frame_pad;     /* the outline's distance outside the bar, each side */
    bool  frame_under;   /* draw the outline before the fill (under it) instead of after */
    float low_share;     /* below this share the fill is 'low' (0: never) */
    Color low;
    float blink_period;  /* seconds; 0: a low bar does not blink */
    float blink_dim;     /* the low colour's brightness in the dark half of a blink (color_scale) */
} HudBarStyle;

/* The orbit example's bar (its game/hud_draw.c), returned by value: 'at'
 * is the bar's left end; a cyan fill (0.3, 0.9, 1.0) at 0.75 opacity, in a
 * dim blue frame (0.3, 0.6, 0.8, 0.8) 1.5 wide; no box under it, no low
 * warning. A game changes what it needs:
 *     HudBarStyle fuel = hud_bar_style_default();
 *     fuel.centred = true;
 *     fuel.low_share = 0.2f;
 *     fuel.low = HUD_WARN; */
HudBarStyle hud_bar_style_default(void);

/* Draws the bar 'width' x 'height' at 'at' (see 'centred'), 'share' of it
 * filled. 'time' only matters for the blink. 'style' is borrowed: read
 * during the call, never kept, so a local or a static const both do. */
void hud_bar(Renderer *r, Vec2 at, float width, float height, float share, float time, const HudBarStyle *style);
