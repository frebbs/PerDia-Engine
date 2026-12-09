/* =============================================================================
 * render/renderer_patch.h: changing shapes that are already in the batch
 *
 * The renderer's drawing calls only APPEND vertices (render/renderer.h), in
 * the order they are to be drawn. Sometimes a shape has to be drawn FIRST
 * (it lies under the others) but its size is only known LAST: a panel's
 * background must be as tall as the rows drawn on it. The answer here is to
 * draw a placeholder first, remember where in the batch it went, and write
 * its real corners over it once they are known:
 *
 *   renderer_mark          "how many vertices are in the batch now": the
 *                          index the next shape will start at;
 *   renderer_rewrite_rect  writes a rectangle over the 6 vertices starting
 *                          at a mark (those of a renderer_rect drawn there);
 *   renderer_rewrite_clip  writes a clip's box over one set earlier
 *                          (render/layer.h: renderer_set_clip): a panel that
 *                          scrolls is cut to a box it knows only at its end;
 *   renderer_shift         moves every vertex from a mark to the end of the
 *                          batch by one step (a panel that hangs from the
 *                          screen's bottom edge is moved up once its height
 *                          is known).
 *
 * Nothing new is drawn and nothing changes order: the picture is exactly
 * what it would have been had the sizes been known at the start.
 *
 * Works on a real renderer between renderer_begin_frame and
 * renderer_end_frame, and on a collecting one (tests): both keep the batch
 * in memory the CPU can write. No state of its own, nothing allocated; the
 * Renderer is the caller's, borrowed for the call. Used by the interface's
 * panels (ui/ui.h).
 *
 * Example (from src/ui/ui_layout.c):
 *     const Uint32 mark = renderer_mark(ui->r);
 *     for (int i = 0; i < PANEL_RECTS; i++) renderer_rect(ui->r, vec2(0.0f, 0.0f), 0.0f, 0.0f, clear);
 *     p->mark = mark;
 *     p->marked = renderer_mark(ui->r) == mark + (Uint32)PANEL_RECTS * 6u;   // false: the batch was full
 *     ...
 *     renderer_shift(ui->r, p->mark, move);   // the rows, to where the real height puts the panel
 *     renderer_rewrite_rect(ui->r, p->mark, vec2(cx, cy), p->w, h, back);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "render/renderer.h"

/* How many vertices the batch holds now: the index of the first vertex of
 * whatever is drawn next. 0 outside a frame. Comparing two marks tells
 * whether a shape between them was really drawn (a full batch refuses it). */
Uint32 renderer_mark(const Renderer *r);

/* Writes the rectangle (its CENTRE, full width and height, as
 * renderer_rect takes them) in colour 'c' over the 6 vertices starting at
 * 'first': the two triangles a renderer_rect drawn at that mark put there.
 * The scale and the offset in force NOW are applied, as a drawing call
 * would; the texture coordinates are left as they are (a flat shape's).
 * Nothing if those 6 vertices are not all in the batch. */
void renderer_rewrite_rect(Renderer *r, Uint32 first, Vec2 center, float w, float h, Color c);

/* Moves every vertex from 'first' to the end of the batch by 'by' (logical
 * units, times the scale in force). Nothing if 'first' is at or past the
 * end, or 'by' is zero. */
void renderer_shift(Renderer *r, Uint32 first, Vec2 by);

/* The same for a ROUND rectangle (render/layer.h: renderer_round_rect, its
 * 42 vertices starting at 'first', drawn with a radius above 0 so that it
 * is one): its new centre, size, corner radius and colour. */
void renderer_rewrite_round_rect(Renderer *r, Uint32 first, Vec2 center, float w, float h, float radius, Color c);

/* Writes 'clip' over the clip 'number' (as renderer_set_clip returned it
 * or renderer_clip gave it), taken through the scale and offset in force
 * NOW: every run drawn with that number is cut to the new box. Nothing for
 * number 0 (no clip) or one not set this frame. */
void renderer_rewrite_clip(Renderer *r, Uint8 number, RenderClip clip);
