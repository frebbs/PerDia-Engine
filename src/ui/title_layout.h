/* =============================================================================
 * ui/title_layout.h: the title screen's table of parts, and other ways to
 * lay it out
 *
 * The title is a ScreenLayout (ui/screen_layout.h): the backdrop, the logo
 * (the HEADING part), the line under it (RULE) and the light that crosses
 * it (SWEEP), the tagline and the hi-score (two TEXT parts), the menu and
 * the hint. title_layout_default makes the title every game has had,
 * centred down the middle, from a TitleNumbers: the tuned places and sizes,
 * which states/title.c fills from tune.title_* (core/app.h's
 * app_title_numbers) and a lab or a test may fill by hand. So this file
 * needs no tuning and no App.
 *
 * THE OTHER LAYOUTS each REARRANGE a table already made: they move the
 * parts they find and leave the rest, so they work on the default and on a
 * table a game has already changed. They prove the parts move, and are
 * where a game's own layout can start (in its GAME_SCREEN_LAYOUT hook):
 *   title_layout_left     logo, tagline and menu down the left third,
 *                         left-aligned: the rest free for the game's part
 *                         or its world
 *   title_layout_low      "the world first": a small logo top-left, the
 *                         menu a short column at the bottom-left, the
 *                         hi-score and hint bottom-right
 *   title_layout_poster   the logo large along the bottom, the menu
 *                         right-aligned at the right edge
 *
 * Pure functions on the caller's ScreenLayout; nothing is kept or allocated.
 *
 * Example (from labs/game/lab_title_layout.c):
 *     title_layout_default(l, &n);
 *     switch (s->which) {
 *     case LAYOUT_LEFT:   title_layout_left(l); break;
 *     case LAYOUT_LOW:    title_layout_low(l); break;
 *     case LAYOUT_POSTER: title_layout_poster(l); break;
 *     default:            break;
 *     }
 * ============================================================================= */
#pragma once

#include "ui/screen_layout.h"

/* The lines of the content's words the title's two TEXT parts show (their ids). */
enum { TITLE_TEXT_TAGLINE, TITLE_TEXT_HISCORE };

/* The default title's places and sizes, screen units (y from the top; the
 * parts are centred across the screen). The names are the tuning's
 * (tune.title_<name>, core/tuning_engine_list.h says what each is). */
typedef struct TitleNumbers {
    float logo_y, logo_size;     /* the logo's top and its capitals' height */
    float logo_margin;           /* kept clear either side of it: a long name is drawn smaller to fit */
    float logo_line_y, logo_line_width;   /* the line under it: its y and thickness */
    float logo_line_dim;         /* the logo's light is divided by this for the line */
    float sweep_y, sweep_width, sweep_height, sweep_angle;   /* the light that crosses the logo */
    float sweep_margin;          /* how far beyond the logo's ends it starts and stops */
    float subtitle_y, subtitle_size;   /* the tagline */
    float menu_y, menu_width;    /* the rows' top, and a valued row's width */
    float row_height;            /* a row's height */
    float hiscore_y, hiscore_size;
    float hint_y, hint_size;
} TitleNumbers;

/* Clears the layout and fills it with the title as it has always been: in
 * drawing order the backdrop, the logo, its line, its sweep, the tagline,
 * the menu, the hi-score, the hint. Words in the display face, the theme's
 * colours, in the scene. */
void title_layout_default(ScreenLayout *l, const TitleNumbers *n);

/* Logo, line, tagline and menu down the left third (x 120 to 720), all
 * left-aligned, the menu centred on the screen's height; hi-score and hint
 * at the bottom-left. A part the layout lacks is skipped. */
void title_layout_left(ScreenLayout *l);

/* A small logo and tagline at the top-left, the menu a column of short rows
 * that stands on the bottom-left (it grows upwards with its rows), the
 * hi-score and hint at the bottom-right: the middle is the world's. */
void title_layout_low(ScreenLayout *l);

/* The logo large at the bottom-left with its tagline under it, the menu
 * right-aligned at the right edge about the screen's middle, the hi-score
 * at the top-right, the hint at the bottom-right. */
void title_layout_poster(ScreenLayout *l);
