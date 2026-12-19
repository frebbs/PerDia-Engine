/* =============================================================================
 * ui/theme.h: the colours of the screens round a game, by role, and the
 * face and layer their words are drawn in
 *
 * The title, the menus, the settings, controls, achievements, high-score,
 * name-entry, launch, pause and how-to-play screens, the DEMO label and the
 * achievement toast draw their words and frames in a few colours, each with
 * a ROLE: a heading, the selected menu item, a hint... This header names the
 * roles, and every one of those screens asks ui_theme() for its colours, so
 * a game changes the look of all of them in one place (engine 0.28).
 *
 * THE WORDS' FACE AND LAYER (engine 0.56): every word those screens draw
 * takes the theme's 'face' (headings and the title's logo: 'heading_face')
 * and its 'layer': the parts of a screen's table (ui/screen_layout.h's
 * screen_part fills them from here), what a screen draws itself (the score
 * tables, the controls' keys, the help rows, the achievement list, the name
 * entry's letters, the launch screen's craft: screen_text), the DEMO label
 * and the toast. So a theme with the real font on the interface layer
 * turns every screen from neon strokes into crisp, solid words, without a
 * GAME_SCREEN_LAYOUT. The faces are ui/menu.h's five (the vector font's
 * display, reading and round faces, the real font regular and semibold).
 *
 * THE LOOK (decided 2026-12-03): the defaults are a HOLOGRAPHIC HUD: near-white
 * words with a cool cyan tint in the real font (Inter), drawn in the
 * interface's layer (after the bloom: crisp, no glow); thin cyan-white
 * LINES; a FACETED FRAME (chamfered corners) round a menu's rows; the
 * selected row marked by a small solid triangle, a faint bar and a thin
 * scan line drifting slowly down it; dim index numbers (01, 02...) beside
 * the rows; the heading between two slanted strokes; a small technical
 * label in a corner (the version, core/project.h). Calm: nothing pulses.
 * ui_theme_neon gives the look every game had before: magenta and cyan
 * vector capitals in the scene (bloomed), pulsing chevrons round the
 * selected row, a light sweeping the title's logo. Decided 2026-12-03:
 * the engine builds worlds first, and the neon arcade look became a
 * choice an arcade game makes.
 *
 * A game that wants its own look names a function in game/game_info.h:
 *     #define GAME_UI_THEME my_ui_theme
 *     struct UiTheme;
 *     void my_ui_theme(struct UiTheme *theme);
 * The engine fills a UiTheme with the defaults, then hands it to that
 * function once, the first time a screen asks: the game changes the roles it
 * wants and leaves the rest. It must not keep the pointer.
 *
 * OWNERSHIP: the theme in use is one 'static' UiTheme inside ui/theme.c,
 * alive for the whole run. ui_theme() returns a pointer to it as 'const':
 * readers may look, not change. Colours are passed by value elsewhere (a
 * Color is 16 bytes), so a screen copies what it needs.
 *
 * Example (the engine's screens, e.g. src/states/title.c and ui/menu.c,
 * read a role each time they draw; a game's hook changes a few, or takes
 * the old arcade look whole, as sample/game/game_info.h does with
 *     #define GAME_UI_THEME ui_theme_neon):
 *     #define HINT_COLOR (ui_theme()->hint)
 *     font_draw_text(r, "ESC: BACK", vec2(cx, tune.title_hint_y), tune.title_hint_size,
 *                    FONT_ALIGN_CENTER, HINT_COLOR);
 *     void my_ui_theme(struct UiTheme *theme)
 *     {
 *         theme->heading = (Color){ 1.0f, 0.6f, 0.1f, 1.0f };
 *         theme->row_panel = (Color){ 0.1f, 0.06f, 0.02f, 0.62f };   // the help rows' bands, to suit
 *         theme->row_numbers = false;               // no 01, 02 ... beside the rows
 *     }
 *     #define GAME_KIND_GAME 1
 *     #define GAME_UI_THEME  ui_theme_neon   // the arcade look: neon capitals, bloomed, pulsing chevrons
 * ============================================================================= */
#pragma once

#include "render/layer.h"      /* RenderLayer */
#include "render/renderer.h"   /* Color */
#include "ui/menu.h"           /* MenuFace: the five faces */

#include <stdbool.h>

/* How the selected row of a menu is marked. */
typedef enum UiSelector {
    UI_SELECT_HOLO,       /* a small solid triangle before it, a faint bar under it, a thin scan line drifting down it */
    UI_SELECT_CHEVRONS,   /* pulsing neon chevrons either side (the arcade look) */
    UI_SELECT_BAR,        /* the faint bar alone: no marker, nothing moves */
    UI_SELECT_NONE,       /* nothing: only the selected row's colour tells it (the rows laid out as with the bar) */
} UiSelector;

/* What frames a menu's rows. */
typedef enum UiFrame {
    UI_FRAME_NONE,      /* nothing: the rows stand alone (the arcade look) */
    UI_FRAME_FACETED,   /* a thin rectangle with chamfered corners (frame_chamfer) */
} UiFrame;

/* The colours of the screens, one field per role, and how they are drawn.
 * Plain values: a theme is copied whole by assignment (ui_theme_set does
 * exactly that). The fields are all four bytes wide (floats, enums) and the
 * four bools come last, together, so the struct has no padding: two themes
 * made alike are alike byte for byte (the tests compare them so). */
typedef struct UiTheme {
    Color heading;    /* headings, the title's logo and its line, DEMO, the toast's frame */
    Color subtitle;   /* the line under a heading, high scores on the title, a frame round the pause menu, the toast's header */
    Color hint;       /* key hints, notes, column heads, a locked craft */
    Color item;       /* a menu item; the accessibility screen's explanation; an achievement's description */
    Color selected;   /* the selected menu item and its marker; an earned achievement's name; the toast's name */
    Color value;      /* a menu item's value and lit bar; the controls screen's keys */
    Color bar_off;    /* the unlit steps of a bar */
    Color text;       /* HOW TO PLAY's body text */
    Color row;        /* a high-score table's rows */
    Color empty;      /* an empty row of a table */
    Color best;       /* the top score; OK on name entry */
    Color warning;    /* waiting for a key on the controls screen; a cheated run */
    Color done;       /* UNLOCKED on the achievements screen */
    Color locked;     /* an achievement not yet earned (kept dim: neon text blooms) */
    Color letter;     /* the letters of name entry, the score being entered */
    Color slot;       /* the selected key slot on the controls screen */
    Color panel;      /* the toast's background */
    Color row_panel;  /* the band under each row of HOW TO PLAY (see-through: the backdrop shows a little) */
    Color line;       /* line work: a menu's frame, the heading's strokes, the scan line */
    Color line_dim;   /* quiet line work and labels: the row numbers, the selection's bar, the corner label */
    MenuFace    face;           /* the words of every screen, the DEMO label and the toast */
    MenuFace    heading_face;   /* a screen's heading and the title's logo */
    RenderLayer layer;          /* where they are drawn: the scene (bloomed) or an interface layer (crisp) */
    UiSelector  selector;       /* how a menu's selected row is marked */
    UiFrame     frame;          /* what frames a menu's rows */
    float       frame_chamfer;  /* the faceted frame's cut corners, screen units */
    float       line_width;     /* the line work's thickness, screen units */
    bool        row_numbers;    /* 01, 02 ... beside a menu's rows, small and dim */
    bool        title_effects;  /* the arcade's moving lights: the title logo's glow-up, pulse and sweep, the demo's pulsing hint */
    bool        heading_strokes;   /* a slanted stroke either side of a heading */
    bool        corner_label;   /* a small technical label in the title's top-right corner: the version */
} UiTheme;

/* Fills '*theme' (out: every field written) with the engine's own look:
 * the holographic HUD described above, in the real font on the interface
 * layer. */
void ui_theme_defaults(UiTheme *theme);

/* Fills '*theme' (out: every field written) with the neon arcade look,
 * exactly the defaults every game had before the holographic look: magenta and cyan
 * vector capitals in the scene (bloomed), pulsing chevrons, the logo's
 * glow-up and sweep; no frame, numbers, strokes or corner label. A game's
 * GAME_UI_THEME calls it to keep that look. */
void ui_theme_neon(UiTheme *theme);

/* Draws a FACETED FRAME: the outline of the rectangle from 'top_left',
 * 'size' wide and high, its four corners cut at 45 degrees 'chamfer' units
 * in (0: square corners; it is never cut past half the shorter side), in
 * lines 'width' thick. The holographic look's frame round a menu, a panel
 * and the toast; a game's own screens may draw it too. */
void ui_faceted_frame(Renderer *r, Vec2 top_left, Vec2 size, float chamfer, float width, Color color);

/* The theme in use: the defaults changed by the game's GAME_UI_THEME, if it
 * has one (asked on the first call). Never NULL; it points at the engine's
 * own static copy, alive for the whole run: read it, do not free it. */
const UiTheme *ui_theme(void);

/* Replaces the theme in use with a copy of *theme (a test, or a game that
 * changes its look while running); 'theme' is only read, so it may be a
 * local. NULL puts back the defaults and the game's hook (made again on the
 * next ui_theme()). */
void ui_theme_set(const UiTheme *theme);
