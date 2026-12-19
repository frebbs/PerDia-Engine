/* =============================================================================
 * render/font.h: a neon VECTOR font drawn from straight line strokes
 *
 * Each character is a handful of line segments on a small grid, like old
 * vector arcade displays. It needs no font files or libraries and stays sharp
 * at any size. Each stroke is a neon_line (render/neon.h), so text glows
 * in the bloom like everything else.
 *
 * Every printable ASCII character (32 to 126) has a glyph, in three faces
 * (render/vecfont.h, which holds the glyphs, the grid, measuring and
 * wrapping):
 *   font_draw_text       the DISPLAY face, the engine's look: capitals,
 *                        digits, lower case and every sign, all one width.
 *                        Every HUD, menu and screen of the engine uses it.
 *   font_draw_face_text  any face: VECFONT_READING (finer, proportional,
 *   font_draw_face_span  for longer text) and VECFONT_ROUND (curved and
 *                        friendly) among them; the span form draws one
 *                        line of a vecfont_wrap.
 * Lower case is drawn as lower case (up to engine 0.35 it was drawn as
 * capitals): text meant to be in capitals is written in capitals. A control
 * character ('\n') draws nothing and takes no room; a byte past ASCII is
 * drawn as '?'.
 *
 * Pure drawing functions, no state: the glyph tables are constant data in
 * vecfont_glyphs.c and vecfont_glyphs_round.c. 'text' is BORROWED for the call only (an ordinary C
 * string ending in '\0', or a span of one); nothing is kept or allocated.
 *
 * Example (from halls/game/hud_draw.c):
 *     font_draw_text(r, text, vec2(m, y), size, FONT_ALIGN_LEFT, HUD);
 *     font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, y), size, FONT_ALIGN_CENTER, DIM);
 *     font_draw_text(r, text, vec2((float)GAME_WIDTH - m, y), size, FONT_ALIGN_RIGHT, HUD);
 *
 * Example (from labs/game/lab_vecfont.c):
 *     font_draw_face_text(r, face, FACES[f].title, vec2(left, CHART_LABEL_Y), LABEL_SIZE, FONT_ALIGN_LEFT, LABEL);
 *     const FontStyle st = style_of(row, (VecFontFace)f, FACES[f].color);
 *     font_draw_styled(r, SAMPLE, vec2(left, STYLE_TOP + STYLE_ROW * (float)row), sample, FONT_ALIGN_LEFT, &st);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"
#include "render/vecfont.h"

/* Which point of the text pos.x names in the drawing calls. */
typedef enum FontAlign {
    FONT_ALIGN_LEFT,
    FONT_ALIGN_CENTER,
    FONT_ALIGN_RIGHT,
} FontAlign;

/* Draws 'text' in the display face with its TOP edge (the cap height) at
 * pos.y; descenders (g j p q y) reach size / 3 below the baseline at
 * pos.y + size. 'size' is the capital letters' height in game units. pos.x
 * is the left edge, centre or right edge, depending on 'align'. */
void font_draw_text(Renderer *r, const char *text, Vec2 pos, float size,
                    FontAlign align, Color color);

/* font_draw_text in 'face' (render/vecfont.h): VECFONT_DISPLAY draws exactly
 * what font_draw_text draws. */
void font_draw_face_text(Renderer *r, VecFontFace face, const char *text, Vec2 pos,
                         float size, FontAlign align, Color color);

/* The first 'length' characters of 'text' (stopping early at a '\0') as one
 * line in 'face': a VecFontSpan from vecfont_wrap is drawn with
 * text + span.start and span.length, one call a line. */
void font_draw_face_span(Renderer *r, VecFontFace face, const char *text, int length,
                         Vec2 pos, float size, FontAlign align, Color color);

/* ---- Styled text ---------------------------------------------------------------
 * The calls above draw one look: one colour, the face's own weight, upright,
 * as bright as a neon tube. A FontStyle says the rest, so the vector font
 * serves a title, a label, a warning and a paragraph alike, in the scene or
 * in an interface layer (render/layer.h):
 *
 *     FontStyle title = font_style(VECFONT_DISPLAY, GOLD);
 *     title.color_low = ORANGE;       // a gradient, top to bottom
 *     title.weight    = 1.8f;         // bold
 *     title.slant     = 0.2f;         // italic
 *     title.rotation  = -0.1f;        // the whole line tipped up to the right
 *     title.shadow    = (Color){ 0.0f, 0.0f, 0.0f, 0.7f };
 *     font_draw_styled(r, "PERDIA", vec2(960.0f, 200.0f), 72.0f, FONT_ALIGN_CENTER, &title);
 *
 * A zeroed field is the plain choice, so a style sets only what it wants. */
typedef struct FontStyle {
    VecFontFace face;
    Color color;           /* the strokes' colour (at the capitals' top, when there is a gradient) */
    Color color_low;       /* the colour at the baseline and below; alpha 0: one colour, no gradient */
    float weight;          /* the strokes' thickness, as a multiple of the face's own; 0 or less: 1 */
    float slant;           /* lean to the right: a point 'h' above the baseline moves slant * h; 0 upright, 0.2 italic */
    float rotation;        /* the whole string turned about 'pos' (the point it is aligned to), in radians; positive
                            * turns clockwise on the screen; 0: upright. The lean is turned with it, and so is a
                            * shadow. The width font_styled_width gives is of the unturned string */
    float glow;            /* the colour's brightness: above 1 it blooms in the scene. 0: the usual (NEON_INTENSITY
                            * in the scene, 1 in an interface layer, where nothing blooms) */
    float spacing;         /* extra room after each glyph, in grid units (a glyph is up to 4 wide); may be negative */
    bool  round;           /* strokes with ROUND ends (render/layer.h: renderer_capsule), so curves made of short
                            * strokes and bold corners join smoothly: for the round face, for big or bold text.
                            * false: square ends, the arcade look, exactly as font_draw_face_text draws */
    Color shadow;          /* a copy drawn first, under the text, for words over a bright picture; alpha 0: none */
    Vec2  shadow_offset;   /* where that copy lies, as a share of 'size'; (0, 0): (0.07, 0.07), down and right */
} FontStyle;

/* The plain style: 'face' in 'color', everything else zero. Returned by value. */
FontStyle font_style(VecFontFace face, Color color);

/* Draws 'text' as font_draw_face_text does (pos, size and align mean the
 * same), in 'style' (BORROWED for the call). With font_style(face, color)
 * it draws exactly what font_draw_face_text(r, face, ..., color) draws. */
void font_draw_styled(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, const FontStyle *style);
/* The first 'length' characters, as font_draw_face_span. */
void font_draw_styled_span(Renderer *r, const char *text, int length, Vec2 pos, float size, FontAlign align,
                           const FontStyle *style);
/* The width font_draw_styled lines 'text' up by: the face's own width plus
 * the style's spacing between glyphs (the slant and the shadow add none). */
float font_styled_width(const char *text, float size, const FontStyle *style);

/* Width in game units that 'text' would take up at 'size' in the display
 * face (0 for ""): a glyph is 4 grid units wide with 2 between glyphs, at
 * size / 6 a unit. vecfont_text_width measures any face. */
float font_text_width(const char *text, float size);

/* The size to draw 'text' at so it is at most 'max_width' wide: 'size'
 * itself when it fits (or 'max_width' is 0 or less: no limit), otherwise
 * just small enough (the width grows in step with the size, so one
 * division finds it). The title screen fits a long game name with it.
 * (engine 0.29) */
float font_fit_size(const char *text, float size, float max_width);
