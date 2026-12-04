/* =============================================================================
 * render/atlas_clip.h: a short video clip played from one picture of frames
 *
 * The engine has no video decoder. A short clip is cut into frames when
 * the art is made, and the frames are packed into ONE image, an ATLAS: a
 * grid of equal cells, frame 0 top-left, then along the row, then the next
 * row. Beside it a one-line text file gives the grid:
 *
 *     <cols> <rows> <frames> <fps> <frame_w> <frame_h>      e.g. "6 8 48 12 384 216"
 *
 * Playing the clip is drawing one cell at a time, chosen from a clock, so a
 * clip needs no state of its own and the rules never see it. Between two
 * frames the next is laid over this one by how far the clock has moved on
 * (a CROSSFADE), so a 12-frames-a-second clip moves smoothly at 60 Hz.
 * Each cell's texture coordinates are pulled in by half a texel, so the
 * sampler's smoothing never blends in the neighbouring cell's edge.
 *
 * The atlas itself is one of the game's images (render/art.h, usually
 * GAME_ART_STREAMED: an atlas is big); which clips there are and what they
 * are called is the game's.
 *
 * The pattern: an AtlasClip is six ints filled once (atlas_clip_load) and
 * kept by the caller, by value, in its own struct; every other function is
 * a pure function of the clip and a time, and only READS the clip through a
 * const pointer. Nothing is allocated. None of the example games has a clip
 * yet; tests/test_parts.c exercises it.
 *
 * Example (in the style of tests/test_parts.c; ART_FOREST_LOOP a streamed image):
 *     static AtlasClip clip;                                  // loaded once
 *     atlas_clip_load(&clip, "assets/video/forest_loop.txt");
 *     ...
 *     const Texture *tex = art_get(art, ART_FOREST_LOOP);     // NULL until streamed in
 *     atlas_clip_draw(r, tex, &clip, seconds, true, vec2(960.0f, 540.0f), 1920.0f, 1080.0f,
 *                     (Color){ 1.0f, 1.0f, 1.0f, art_fade_in(art, ART_FOREST_LOOP) });
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render/texture.h"

/* A clip's grid. 'frames' may be fewer than cols x rows (the last row can
 * have empty cells). All zero: not loaded (never drawn). */
typedef struct AtlasClip {
    int cols, rows, frames;
    int fps;
    int frame_w, frame_h;   /* one cell, pixels */
} AtlasClip;

/* "6 8 48 12 384 216" -> *out (an OUT parameter: always written). False
 * (and *out zeroed) unless it starts with six whole numbers 1 .. 8192 and
 * the frames fit the grid. 'text' is only read, during the call. */
bool atlas_clip_parse(AtlasClip *out, const char *text);

/* Reads a clip's grid from 'rel_path' beside the program (core/paths.h's
 * asset_path). False, with *out zeroed, if the file is missing (quietly)
 * or broken (said in the log). The file's text is freed before returning:
 * only the six numbers are kept, in *out. */
bool atlas_clip_load(AtlasClip *out, const char *rel_path);

/* How long the clip lasts, seconds (0 if not loaded). */
float atlas_clip_length(const AtlasClip *clip);

/* Which frame shows 'seconds' into the clip, and how far (0..1, in
 * '*blend', an OUT parameter that must not be NULL) it has moved on towards
 * the next. A LOOP comes round again; a clip that plays once stops on its
 * last frame (blend 0). Frame 0, blend 0, for an unloaded clip. */
int atlas_clip_frame_at(const AtlasClip *clip, float seconds, bool loop, float *blend);

/* The texture coordinates of frame 'frame's cell, pulled in by half a
 * texel: u0, v0 (top-left), u1, v1 (bottom-right), written through the four
 * OUT pointers (always written). A frame outside 0 .. frames - 1 is clamped
 * to the first or last; an unloaded clip gives an empty rectangle (all 0). */
void atlas_clip_cell_uv(const AtlasClip *clip, int frame, float *u0, float *v0, float *u1, float *v1);

/* Draws one cell over the rectangle (centre, w x h), times 'tint'. Nothing
 * for an unloaded clip, or a NULL or unloaded texture; 'tex' is BORROWED
 * until the frame ends. */
void atlas_clip_draw_cell(Renderer *r, const Texture *tex, const AtlasClip *clip, int frame, Vec2 centre, float w, float h, Color tint);

/* Draws the clip 'seconds' in, blending into the next frame. 'tint'
 * scales colour and alpha. Nothing for a NULL texture or an unloaded clip. */
void atlas_clip_draw(Renderer *r, const Texture *tex, const AtlasClip *clip, float seconds, bool loop, Vec2 centre, float w, float h, Color tint);
