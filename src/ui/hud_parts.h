/* =============================================================================
 * ui/hud_parts.h: the PIECES of a drawn display: line drawings from a table of
 * strokes, plates, segmented bars, outlines, corner marks and tick boxes
 *
 * WHAT. A game's suit, dash or menu is built from a few shapes that are not
 * text: an ICON or a crosshair drawn as lines, a dark PLATE with one corner
 * cut, a SEGMENTED bar whose cells lean, a thin meter, an outline, the four
 * corner marks of a frame, a tick box. They sit beside the vector font
 * (render/font.h) and are drawn the same way, as lines and triangles of a
 * Renderer (render/renderer.h), so they glow in the bloom with the rest.
 * (ui/hud.h puts things at the screen's anchors and has a plain bar; this is
 * the set of parts a display is made of.)
 *
 * A STROKE TABLE is a line drawing as data: rows of four numbers, 'from
 * (x, y) to (x, y)' in a square from -1 to 1 (x to the right, y DOWN, as on
 * the screen). Drawing one scales the square to a size and centres it, so
 * an icon is a table and a call:
 *
 *     static const float CROSS[][4] = { { -1, 0, -0.35f, 0 }, { 0.35f, 0, 1, 0 }, { 0, -1, 0, -0.35f }, { 0, 0.35f, 0, 1 } };
 *     hud_strokes(r, CROSS, HUD_STROKES(CROSS), vec2(960, 540), 24.0f, hud_stroke_width(24.0f), colour);
 *
 * PATTERN: every function draws into the Renderer it is given and keeps
 * nothing; a table is the caller's (usually 'static const': built into the
 * program, never changed) and read only for the call. A box is a value
 * (HudBox) made on the spot. Pure but for the faces added to the Renderer:
 * a collecting renderer (renderer_begin_collect) lets a test count them.
 *
 * Example (from tests/test_hud_parts.c):
 *     const HudBox box = { 100.0f, 50.0f, 240.0f, 36.0f };
 *     hud_plate(&r, box, 14.0f, true, plate_colour, edge_colour);   // a dark plate, its left top corner cut
 *     hud_segment_bar(&r, box, health / 100.0f, 10, edge_colour);   // ten cells, the lit ones leaning to the right
 *     hud_outline(&r, box, 2.0f, edge_colour);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"

/* A box in the picture: its top-left corner, its width and its height
 * (game units, y growing down). */
typedef struct HudBox {
    float x, y, w, h;
} HudBox;

/* How many strokes a table has: its size in bytes over one row's. Only for
 * a real array in scope (a pointer to one has the size of a pointer):
 * 'static const float ICON[][4]' counts, a parameter of the same type does not. */
#define HUD_STROKES(table) ((int)(sizeof(table) / sizeof((table)[0])))

/* Draws 'count' strokes of 'rows' (each row x1, y1, x2, y2 in the square -1..1) with the square's middle at 'centre'
 * and 'half' units from the middle to its edge, every line 'width' thick in colour 'c'. 'rows' is BORROWED (read only). */
void hud_strokes(Renderer *r, const float (*rows)[4], int count, Vec2 centre, float half, float width, Color c);

/* A stroke's width that suits a drawing 'half' units across to its edge: thin (9 hundredths of it), never under 2. */
float hud_stroke_width(float half);

/* A filled rectangle (nothing when it is empty or has no size). */
void hud_fill(Renderer *r, HudBox b, Color c);

/* A PLATE: 'b' filled with 'fill', its top corner on one side cut off 'cut' units (the left one if 'cut_left', else the
 * right; 'cut' no more than the box's width or height), a bright 2-unit line 'edge' along the cut and a fainter one
 * (edge at 55 per cent) down the far side: the only ornament. */
void hud_plate(Renderer *r, HudBox b, float cut, bool cut_left, Color fill, Color edge);

/* A SEGMENTED bar in 'b': 'segments' cells (at least 1) leaning to the right by 0.4 of the height, the first 'share'
 * (0..1) of them lit in 'color' (the one the share ends in lit by the part), the rest dim (15 per cent). */
void hud_segment_bar(Renderer *r, HudBox b, float share, int segments, Color color);

/* A plain METER: 'b' dimmed to 18 per cent of 'color', and the first 'share' (0..1) of its width in full colour. */
void hud_meter(Renderer *r, HudBox b, float share, Color color);

/* The outline of 'b', lines 'width' thick. */
void hud_outline(Renderer *r, HudBox b, float width, Color c);

/* The four CORNER MARKS of a frame round 'b': two lines 'len' long at each corner, 'width' thick. */
void hud_corners(Renderer *r, HudBox b, float len, float width, Color c);

/* A TICK BOX: a square 'side' wide at (x, y) (its top-left corner) outlined in 'color', with a tick in it when 'done'. */
void hud_tick_box(Renderer *r, float x, float y, float side, bool done, Color color);
