/* =============================================================================
 * ui/title_layout.c: the title's default table and its other layouts
 * (see title_layout.h)
 *
 * title_layout_default writes each tuned number into the part it belongs
 * to; the other layouts are lists of "this part goes there", made with one
 * helper (put) that finds the part and sets its place, size and alignment.
 * Their numbers are the constants in each function: screen units on the
 * 1920 x 1080 screen, chosen so every part stays inside the picture with a
 * long name and with as many rows as a menu can have (tests/test_title.c).
 * ============================================================================= */

#include "ui/title_layout.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH */

void title_layout_default(ScreenLayout *l, const TitleNumbers *n)
{
    screen_layout_clear(l);
    const Vec2 none = vec2(0.0f, 0.0f);
    ScreenPart p = screen_part(SCREEN_PART_BACKDROP, 0, HUD_TOP_LEFT, none, 0.0f);
    screen_layout_add(l, &p);

    /* Everything else hangs from the top-centre: x is the screen's middle, y the tuned number. */
    p = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, n->logo_y), n->logo_size);
    p.width = SDL_max((float)GAME_WIDTH - 2.0f * n->logo_margin, 1.0f);   /* the room a long name is fitted to */
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_RULE, 0, HUD_TOP_CENTRE, vec2(0.0f, n->logo_line_y), 0.0f);
    p.height = n->logo_line_width;
    p.words.dim = n->logo_line_dim;
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_SWEEP, 0, HUD_TOP_CENTRE, vec2(0.0f, n->sweep_y), 0.0f);
    p.width = n->sweep_width;
    p.height = n->sweep_height;
    p.angle = n->sweep_angle;
    p.pad = n->sweep_margin;
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_TEXT, TITLE_TEXT_TAGLINE, HUD_TOP_CENTRE, vec2(0.0f, n->subtitle_y), n->subtitle_size);
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_MENU, 0, HUD_TOP_CENTRE, vec2(0.0f, n->menu_y), 0.0f);
    p.width = n->menu_width;
    p.height = n->row_height;
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_TEXT, TITLE_TEXT_HISCORE, HUD_TOP_CENTRE, vec2(0.0f, n->hiscore_y), n->hiscore_size);
    screen_layout_add(l, &p);

    p = screen_part(SCREEN_PART_HINT, 0, HUD_TOP_CENTRE, vec2(0.0f, n->hint_y), n->hint_size);
    screen_layout_add(l, &p);
}

/* Moves the first part of 'kind' with 'id' (-1: any) to 'anchor' plus
 * (x, y), lined up to suit the anchor, and returns it for the caller to
 * set more; NULL (nothing done) if the layout has no such part. 'size' 0
 * keeps the part's own. */
static ScreenPart *put(ScreenLayout *l, ScreenPartKind kind, int id, HudAnchor anchor, float x, float y, float size)
{
    ScreenPart *p = screen_layout_part(l, kind, id);
    if (p == NULL) return NULL;
    p->anchor = anchor;
    p->offset = vec2(x, y);
    p->align = hud_align(anchor);
    if (size > 0.0f) p->size = size;
    return p;
}

/* The sweep, moved with its logo: its middle's y, and its light's size. */
static void put_sweep(ScreenLayout *l, HudAnchor anchor, float y, float width, float height, float pad)
{
    ScreenPart *p = put(l, SCREEN_PART_SWEEP, -1, anchor, 0.0f, y, 0.0f);
    if (p == NULL) return;
    p->width = width;
    p->height = height;
    p->pad = pad;
}

void title_layout_left(ScreenLayout *l)
{
    const float x = 120.0f, column = 600.0f;   /* the column's left edge and its width: the left third */
    ScreenPart *p = put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, x, 150.0f, 96.0f);
    if (p != NULL) p->width = column;
    put(l, SCREEN_PART_RULE, -1, HUD_TOP_LEFT, x, 264.0f, 0.0f);
    put_sweep(l, HUD_TOP_LEFT, 198.0f, 60.0f, 200.0f, 60.0f);
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_TAGLINE, HUD_TOP_LEFT, x, 284.0f, 24.0f);
    if (p != NULL) p->width = column;
    /* The menu's block is centred a little below the screen's middle, whatever its rows. */
    p = put(l, SCREEN_PART_MENU, -1, HUD_MIDDLE_LEFT, x, 70.0f, 0.0f);
    if (p != NULL) {
        p->width = 640.0f;
        p->height = 58.0f;
    }
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_HISCORE, HUD_BOTTOM_LEFT, x, -122.0f, 20.0f);
    if (p != NULL) p->width = column + 200.0f;
    p = put(l, SCREEN_PART_HINT, -1, HUD_BOTTOM_LEFT, x, -72.0f, 18.0f);
    if (p != NULL) p->width = column + 200.0f;
}

void title_layout_low(ScreenLayout *l)
{
    const float edge = 80.0f;   /* kept clear at the screen's sides */
    ScreenPart *p = put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, edge, 70.0f, 56.0f);
    if (p != NULL) p->width = 800.0f;
    put(l, SCREEN_PART_RULE, -1, HUD_TOP_LEFT, edge, 150.0f, 0.0f);
    put_sweep(l, HUD_TOP_LEFT, 98.0f, 40.0f, 130.0f, 40.0f);
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_TAGLINE, HUD_TOP_LEFT, edge, 168.0f, 20.0f);
    if (p != NULL) p->width = 800.0f;
    /* A bottom anchor: the offset names the block's BOTTOM, so the column stands on y = 1080 - 96. */
    p = put(l, SCREEN_PART_MENU, -1, HUD_BOTTOM_LEFT, edge, -96.0f, 26.0f);
    if (p != NULL) {
        p->width = 440.0f;
        p->height = 44.0f;
    }
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_HISCORE, HUD_BOTTOM_RIGHT, -edge, -146.0f, 20.0f);
    if (p != NULL) p->width = 900.0f;
    p = put(l, SCREEN_PART_HINT, -1, HUD_BOTTOM_RIGHT, -edge, -100.0f, 18.0f);
    if (p != NULL) p->width = 900.0f;
}

void title_layout_poster(ScreenLayout *l)
{
    const float edge = 100.0f;
    ScreenPart *p = put(l, SCREEN_PART_HEADING, -1, HUD_BOTTOM_LEFT, edge, -330.0f, 150.0f);
    if (p != NULL) p->width = 1100.0f;
    put(l, SCREEN_PART_RULE, -1, HUD_BOTTOM_LEFT, edge, -150.0f, 0.0f);
    put(l, SCREEN_PART_SWEEP, -1, HUD_BOTTOM_LEFT, 0.0f, -255.0f, 0.0f);   /* the light keeps its size: the logo is still large */
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_TAGLINE, HUD_BOTTOM_LEFT, edge, -126.0f, 28.0f);
    if (p != NULL) p->width = 1100.0f;
    /* The rows end at the right edge; their block is centred above the screen's middle. */
    p = put(l, SCREEN_PART_MENU, -1, HUD_MIDDLE_RIGHT, -120.0f, -150.0f, 0.0f);
    if (p != NULL) {
        p->width = 640.0f;
        p->height = 58.0f;
    }
    p = put(l, SCREEN_PART_TEXT, TITLE_TEXT_HISCORE, HUD_TOP_RIGHT, -120.0f, 60.0f, 20.0f);
    if (p != NULL) p->width = 900.0f;
    p = put(l, SCREEN_PART_HINT, -1, HUD_BOTTOM_RIGHT, -120.0f, -60.0f, 18.0f);
    if (p != NULL) p->width = 900.0f;
}
