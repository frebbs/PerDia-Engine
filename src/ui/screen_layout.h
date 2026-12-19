/* =============================================================================
 * ui/screen_layout.h: a screen as a table of parts a game can move and restyle
 *
 * The screens round a game (the title first; the pause menu, the settings,
 * the high scores... are made the same way) were each drawn by one function
 * with its places written into it: the same in every game. Here a screen is
 * a TABLE: a ScreenLayout is a list of ScreenParts in DRAWING ORDER, each
 * one thing on the screen: the backdrop, a veil or a panel over it, the
 * heading (the title's logo), the rule under it, a line of words, the menu,
 * the hint, a part the game draws itself. A part says WHERE it is, HOW BIG, how it LINES UP and how its
 * WORDS are drawn. The engine makes each screen's default table (today's
 * screen, exactly) and hands it to the game, which moves, restyles, removes
 * and adds parts (as ui/front_menu.h does for the title's rows).
 *
 * WHERE: one of ui/hud.h's nine anchors plus an offset in screen units
 * (1920 x 1080): the top-centre and (0, 470) is the middle of the screen,
 * 470 down; the bottom-left and (80, -110) is 80 in from the left edge and
 * 110 up from the bottom. What that point names depends on the kind (the
 * table at ScreenPart).
 *
 * WORDS: a ScreenWords per part: the face (the three vector faces of
 * render/vecfont.h, or the real font of render/sdffont.h), a FontStyle's
 * weight, slant, gradient and shadow for the vector faces, a colour by ROLE
 * (ui/theme.h, so a game's GAME_UI_THEME still recolours a default screen)
 * or its own, and the LAYER: the scene (bloomed: the arcade look, the
 * default) or the interface drawn after the bloom (crisp: render/layer.h).
 * A MENU part's words are its rows': any of the five faces (ui/menu.h).
 *
 * THE CONTENT is apart from the table: a ScreenContent is what the screen
 * shows THIS FRAME (its heading, its lines of words, its Menu and rows, the
 * light on its heading, the clock) and the callbacks for what only the
 * screen's owner can draw (the game's backdrop, a GAME part, a kind of the
 * screen's own). A screen's state fills one on the stack and calls
 * screen_layout_draw; a lab or a test fills one by hand. Nothing here knows
 * the App, a game or the tuning.
 *
 * A SCREEN'S OWN KINDS: a part whose kind is SCREEN_PART_OWN or above (a
 * table of scores, a page of help) is placed and ordered like any other and
 * drawn by the content's draw_own callback, so a screen adds kinds without
 * a change here. states/screen_tables.h names every screen's own kinds and
 * its lines of words. Such a part is usually written for ONE box (its
 * default place and size); screen_fit_begin / screen_fit_end show that
 * drawing in whatever box the layout gives the part now, moved and scaled.
 *
 * THE HOOKS (game/game_info.h, each optional; ARCHITECTURE.md lists them):
 *   GAME_SCREEN_LAYOUT(screen, layout)   handed the screen's default table
 *       each time the screen opens (a ScreenId and a ScreenLayout *): the
 *       game changes it. The hook is asked for EVERY screen, so it looks
 *       at 'screen' first. A screen that is worked through its menu (the
 *       title, launch, pause, settings, accessibility, controls) and is
 *       left with no MENU part gets its default back: it could never be
 *       left.
 *   GAME_SCREEN_DRAW(renderer, art, screen, part_id, box, time)   draws a
 *       GAME part: 'part_id' is the id the game gave it, 'box' where the
 *       layout puts it (a const ScreenBox *, only read during the call),
 *       'time' the menus' clock in seconds. While it draws, the screen's
 *       menu rows are screen_menu_rows' answer (where each row is, its
 *       words, which is chosen): a smear behind the chosen row, a mark
 *       beside each.
 *   GAME_SCREEN_ROW_DRAW(renderer, art, screen, row, time)   draws one
 *       row's words itself (a const MenuRow *: ui/menu.h): returns true
 *       when it drew them, false to leave the row to the engine. Asked for
 *       every row a MENU part draws, on every screen, so it looks at
 *       'screen' first. (The controls screen's key rows and the
 *       achievements' list are drawn by those screens themselves, in the
 *       theme's look: neither this hook nor a MENU part's look reaches
 *       them.) The engine still places the rows, chooses them with the
 *       keys and the pointer, plays their sounds and draws the marks round
 *       them (the frame, the numbers, the chosen row's marker: a MENU
 *       part's 'look' sets this screen's own marker and colours, or none).
 *   GAME_SCREEN_TICK(screen, time, dt, sounds)   once a tick (the fixed
 *       ticks, not the drawn frames) while 'screen' is the top one: the
 *       title and every screen round it, the pause menu too, never a game
 *       or the demo. 'time' is the same menus' clock GAME_SCREEN_DRAW is
 *       handed, at this tick, and 'dt' the tick's length (GAME_TICK_DT): the
 *       tick ran the clock over (time - dt, time], so a sound timed to a
 *       picture starts on the tick whose window holds its moment. 'sounds'
 *       (a ScreenSounds *, emptied first) is what to start now: the game
 *       adds to it with screen_sounds_add, and the engine plays each through
 *       the mixer as it plays the menus' own sounds (the settings' volume).
 *       A screen left (another opened over it, a game started) is asked
 *       nothing more; a sound already started plays to its end.
 *       On purpose: 'time' is the menus' clock, not the time since the
 *       screen opened, so a sound keeps in step with what GAME_SCREEN_DRAW
 *       draws; it starts again from 0 every UI_TIME_WRAP_SECONDS (core/app.h),
 *       so once an hour 'time - dt' is just below 0, as the picture's
 *       clock restarts with it.
 * game/game_info.h is included everywhere, so it only NAMES the types
 * (struct ScreenLayout; struct ScreenBox; struct MenuRow; struct
 * ScreenSounds;) and the game's .c file includes this header.
 * A game naming none of them has every screen exactly as it was.
 *
 * Ownership: plain data. A ScreenLayout holds its parts, and a part its
 * own words, in arrays inside it (no pointers): copying it copies
 * everything and nothing is allocated. A ScreenContent BORROWS everything
 * it points at for the length of one draw call.
 *
 * Example (from orbit/game/title.c):
 *     void orbit_screen_layout(int screen, ScreenLayout *layout)
 *     {
 *         // The hook is asked for every screen: the ones not named keep the engine's table.
 *         switch (screen) {
 *         case SCREEN_TITLE:    title_layout(layout); break;
 *         case SCREEN_PAUSE:    pause_layout(layout); break;
 *         case SCREEN_SETTINGS: settings_layout(layout); break;
 *         default:              break;
 *         }
 *     }
 *     static void title_layout(ScreenLayout *layout)
 *     {
 *         title_layout_left(layout);
 *         ScreenPart fighter = screen_part(SCREEN_PART_GAME, PART_FIGHTER, HUD_CENTRE, vec2(FIGHTER_X, FIGHTER_Y), 0.0f);
 *         fighter.width = FIGHTER_BOX;
 *         fighter.height = FIGHTER_BOX;
 *         screen_layout_add(layout, &fighter);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/font.h"      /* FontAlign, FontStyle */
#include "render/layer.h"     /* RenderLayer */
#include "render/renderer.h"
#include "render/texture.h"
#include "audio/sfx.h"        /* SfxId: what GAME_SCREEN_TICK asks to play */
#include "ui/hud.h"           /* HudAnchor: the nine anchors */
#include "ui/menu.h"
#include "ui/ui_backdrop.h"   /* UiBackdrop: a backdrop drawn in code */

/* Capacities (not tuning): at most SCREEN_PARTS_MAX parts on a screen; a
 * part's own words hold SCREEN_TEXT_LEN - 1 characters (longer ones are
 * cut) and the '\0'; a screen's content has SCREEN_WORDS_MAX lines of words
 * for its TEXT parts. */
enum { SCREEN_PARTS_MAX = 16, SCREEN_TEXT_LEN = 64, SCREEN_WORDS_MAX = 8 };
/* The most rows any engine screen's menu has (the settings' 22, with room):
 * an array of MenuRow this long holds every row screen_menu_rows can give. */
enum { SCREEN_ROWS_MAX = 32 };

/* The most sounds GAME_SCREEN_TICK may start in one tick (a capacity, not
 * tuning: a beat and a stinger landing on the same tick need two). */
enum { SCREEN_SOUNDS_MAX = 4 };

/* One sound for the engine to start: which, how loud (0..1, before the
 * settings' volume) and where (-1 left .. +1 right). */
typedef struct ScreenSound {
    SfxId id;
    float volume;
    float pan;
} ScreenSound;

/* What a screen's GAME_SCREEN_TICK asks to start this tick: plain data in
 * a fixed array (nothing allocated), emptied by the engine before the hook
 * fills it with screen_sounds_add, read by the engine after. */
typedef struct ScreenSounds {
    ScreenSound sound[SCREEN_SOUNDS_MAX];
    int         count;
} ScreenSounds;

/* Adds sound 'id' to '*s', 'volume' clamped to 0..1 and 'pan' to -1..1.
 * False (and nothing added) when '*s' is full or 'id' is not a sound.
 *
 * Example (a game's GAME_SCREEN_TICK; a beat each second of the clock):
 *     void my_screen_tick(int screen, float time, float dt, ScreenSounds *sounds)
 *     {
 *         if (screen == SCREEN_TITLE && SDL_floorf(time) != SDL_floorf(time - dt)) screen_sounds_add(sounds, SFX_BEAT, 0.8f, 0.0f);
 *     }
 */
bool screen_sounds_add(ScreenSounds *s, SfxId id, float volume, float pan);

/* The engine's screens, for the game's hooks. The numbers are only names:
 * a game never stores them in a file. SCREEN_COUNT counts them. */
typedef enum ScreenId {
    SCREEN_TITLE,          /* states/title.c (its table: ui/title_layout.h) */
    SCREEN_LAUNCH,         /* the others' tables: states/screen_tables.h */
    SCREEN_PAUSE,
    SCREEN_SETTINGS,
    SCREEN_ACCESS,         /* the accessibility options */
    SCREEN_CONTROLS,
    SCREEN_HOWTO,
    SCREEN_HISCORES,
    SCREEN_ACHIEVEMENTS,   /* the list, and its STATS page */
    SCREEN_NAME_ENTRY,
    SCREEN_SLOTS,          /* the list of save slots (ui/slot_list.h) */
    SCREEN_COUNT
} ScreenId;

/* What a part is. Kinds from SCREEN_PART_OWN up are a screen's own. */
typedef enum ScreenPartKind {
    SCREEN_PART_BACKDROP,   /* what lies under everything (see ScreenBackdrop) */
    SCREEN_PART_HEADING,    /* the content's heading: the title's logo, a screen's name. Takes the content's light */
    SCREEN_PART_RULE,       /* a neon line, as long as the heading is wide: the line under the logo */
    SCREEN_PART_SWEEP,      /* a soft light that crosses the heading while the content's 'sweep' runs 0..1 */
    SCREEN_PART_TEXT,       /* a line of words: the part's own, or line 'id' of the content's words */
    SCREEN_PART_MENU,       /* the content's Menu and rows */
    SCREEN_PART_HINT,       /* the content's hint: the keys */
    SCREEN_PART_GAME,       /* drawn by the game (GAME_SCREEN_DRAW), with the id the game gave it */
    SCREEN_PART_VEIL,       /* a flat rectangle in the part's colour: over the whole screen (no size) or its box. It calms
                             * what lies under it (the frozen game under the pause menu, a busy backdrop under a page) */
    SCREEN_PART_PANEL,      /* a dark glass panel with a neon frame (render/neon.h's neon_panel) behind a block of parts */
    SCREEN_PART_OWN = 64,   /* the first of a screen's own kinds: drawn by the content's draw_own */
} ScreenPartKind;

/* What a BACKDROP part draws. */
typedef enum ScreenBackdrop {
    SCREEN_BACKDROP_GAME,   /* the game's menu backdrop, as every screen has had it (the content's draw_backdrop) */
    SCREEN_BACKDROP_NONE,   /* nothing: a GAME part put first in the table draws its own */
    SCREEN_BACKDROP_CODE,   /* a backdrop drawn in code: the part's 'code' (ui/ui_backdrop.h), at the content's time */
} ScreenBackdrop;

/* The face a part's words are drawn in. */
typedef enum ScreenFace {
    SCREEN_FACE_DISPLAY,     /* the vector font's display face: the engine's look (VECFONT_DISPLAY) */
    SCREEN_FACE_READING,     /* its finer reading face (VECFONT_READING) */
    SCREEN_FACE_ROUND,       /* its round face (VECFONT_ROUND) */
    SCREEN_FACE_REAL,        /* the real font, regular (render/sdffont.h, the renderer's own) */
    SCREEN_FACE_REAL_BOLD,   /* the real font, semibold */
} ScreenFace;

/* Where a part's colour comes from: a role of ui/theme.h, read each time
 * the part is drawn, or the part's own colour. */
typedef enum ScreenRole {
    SCREEN_ROLE_HEADING,
    SCREEN_ROLE_SUBTITLE,
    SCREEN_ROLE_HINT,
    SCREEN_ROLE_ITEM,
    SCREEN_ROLE_SELECTED,
    SCREEN_ROLE_VALUE,
    SCREEN_ROLE_TEXT,
    SCREEN_ROLE_WARNING,     /* what asks for attention: "press the new key" */
    SCREEN_ROLE_BEST,        /* the gold of a best score */
    SCREEN_ROLE_LETTER,      /* the name entry's letters */
    SCREEN_ROLE_OWN,         /* ScreenWords.color */
} ScreenRole;

/* How a part's words (or its line) are drawn. All zero: the display face in
 * the theme's heading colour, in the scene. */
typedef struct ScreenWords {
    ScreenFace  face;
    ScreenRole  role;    /* the colour, by role; SCREEN_ROLE_OWN: 'color' */
    Color       color;   /* the part's own colour (only with SCREEN_ROLE_OWN) */
    float       alpha;   /* above 0: the colour's opacity is this instead of its own (a role's colour made fainter) */
    FontStyle   style;   /* the vector faces only: weight, slant, color_low (a gradient), glow, spacing and shadow.
                          * Its 'face' and 'color' are not read: the two fields above give them */
    RenderLayer layer;   /* RENDER_LAYER_SCENE (zero: bloomed) or an interface layer (crisp) */
    bool        lit;     /* the colour is multiplied by the content's light (the logo's glow-up and pulse) */
    float       dim;     /* a lit part's light is divided by this first; 0: not divided */
} ScreenWords;

/* One part. What the fields mean, by kind ('place' is the anchor's point
 * plus 'offset', screen_part_place):
 *
 *   kind      place                  size             width              height      angle, pad
 *   HEADING   the capitals' top,     capitals'        the widest it may  -           -
 *   TEXT      lined up by 'align'    height           be: drawn smaller
 *   HINT                                              to fit (0: any)
 *   RULE      its y (its ends are    -                its length when    thickness   -
 *             the heading's)                          there is no heading
 *   SWEEP     its y (it crosses      -                the light's width  its height  its lean, radians; how far
 *             the heading)                                                           beyond the heading it starts
 *   MENU      x by 'align'; y is     rows' words      a valued row's     a row's     -
 *             the block's top,       (0: standard)    width              height (0:
 *             middle or bottom by                                        standard)
 *             the anchor's row
 *   GAME,     the box's middle       -                the box's width    its height  -
 *   own kinds
 *   VEIL      the box's middle       -                the box's width    its height  -
 *                                                     (0: the screen's)  (0: the screen's)
 *   PANEL     the box's middle       -                the box's width    its height  pad: how opaque its glass is, 0..1
 *   BACKDROP  -                      -                -                  -           -
 *
 * A MENU part's 'look' is this screen's own colours for its rows and its
 * own marker for the chosen one (ui/menu.h's MenuLook; all zero: the
 * theme's). The other kinds do not read it.
 *
 * A VEIL's colour is its words' (SCREEN_ROLE_OWN and a colour with some
 * opacity, as a rule); a PANEL's frame is.
 *
 * Words that are drawn smaller to fit keep their middle at the same height. */
typedef struct ScreenPart {
    ScreenPartKind kind;
    int            id;         /* TEXT: which line of the content's words; GAME: the game's id; own kinds: the screen's */
    HudAnchor      anchor;
    Vec2           offset;     /* from the anchor's point, screen units (x right, y down) */
    FontAlign      align;
    float          size, width, height, angle, pad;
    ScreenBackdrop backdrop;   /* BACKDROP only */
    UiBackdrop     code;       /* BACKDROP with SCREEN_BACKDROP_CODE: the picture (ui_backdrop_stars(7u), ui_backdrop_grid()...).
                                * In the part, not the layout: a table may then hold two (a sky, and a DIM veil later in the
                                * order), and a part is still a few hundred bytes in a table of 16 */
    ScreenWords    words;
    MenuLook       look;       /* MENU only: its rows' colours and the chosen row's marker (zero: the theme's) */
    char           text[SCREEN_TEXT_LEN];   /* TEXT: its own words ("" for the content's line 'id') */
} ScreenPart;

/* A screen's parts, in the order they are drawn (the first lies under the rest). */
typedef struct ScreenLayout {
    ScreenPart parts[SCREEN_PARTS_MAX];
    int        count;          /* parts in use: parts[0 .. count-1] */
} ScreenLayout;

/* A rectangle on the screen: its top-left corner and its size. */
typedef struct ScreenBox {
    float x, y, w, h;
} ScreenBox;

/* What a screen shows this frame. Every pointer is BORROWED for the draw
 * call; any may be NULL (the part that needs it then draws nothing). */
typedef struct ScreenContent {
    const char *heading;                   /* HEADING's words */
    const char *hint;                      /* HINT's words */
    const char *words[SCREEN_WORDS_MAX];   /* the lines TEXT parts show by id (the title: its tagline and hi-score) */
    const Menu *menu;                      /* MENU: the screen's menu, placed with screen_layout_place_menu */
    const MenuItemView *items;             /* its rows: menu->count of them */
    float light;                           /* what 'lit' parts are multiplied by (1: as they are) */
    float sweep;                           /* SWEEP: how far across it is, 0..1; outside that: not drawn */
    const Texture *dot;                    /* SWEEP: the soft round picture it is made of (render/art.h's art_dot) */
    float time;                            /* seconds: the menu's chevrons pulse with it; handed to GAME parts */
    /* BACKDROP (SCREEN_BACKDROP_GAME): draws the game's backdrop. */
    void (*draw_backdrop)(Renderer *r, void *user);
    /* A GAME part: its id and where the layout puts it. */
    void (*draw_game)(Renderer *r, int part_id, ScreenBox box, float time, void *user);
    /* A part of a screen's own kind. */
    void (*draw_own)(Renderer *r, const ScreenPart *part, ScreenBox box, void *user);
    /* MENU: one row's words drawn by the screen's owner (true: drawn; false:
     * the engine draws them). NULL: the engine draws every row. */
    MenuRowDraw draw_row;
    void *user;                            /* handed to the four callbacks: whatever they need (BORROWED) */
} ScreenContent;

/* ---- The table (ui/screen_layout.c) --------------------------------------- */

/* The screen face of one of the theme's (ui/theme.h) faces: the same five,
 * as ui/menu.h names them. */
ScreenFace screen_face_of(MenuFace face);

/* Empties the layout (every byte zero). */
void screen_layout_clear(ScreenLayout *l);

/* A part of 'kind' at the anchor plus 'offset', its words 'size' high: lined
 * up to suit the anchor (hud_align), and coloured as that kind is on the
 * title (the heading and the rule in the theme's heading colour and lit, a
 * hint in the hint colour, other words and a panel's frame in the subtitle
 * colour, a veil black and half see-through). A HEADING, TEXT, MENU or HINT
 * part's words take the theme's face (a heading its heading_face) and its
 * layer (ui/theme.h). Everything else zero: the
 * caller sets what it wants. Returned by value. */
ScreenPart screen_part(ScreenPartKind kind, int id, HudAnchor anchor, Vec2 offset, float size);

/* Gives a TEXT part words of its own (copied in; cut at SCREEN_TEXT_LEN - 1;
 * NULL: none, so it shows the content's line again). */
void screen_part_set_text(ScreenPart *part, const char *text);

/* Adds a copy of '*part' at the end (drawn last, over the rest). Returns
 * its index, or -1, adding nothing, when the table is full. */
int screen_layout_add(ScreenLayout *l, const ScreenPart *part);

/* The index of the first part of 'kind' with 'id' (-1: any id), or -1. */
int screen_layout_find(const ScreenLayout *l, ScreenPartKind kind, int id);

/* The same as a pointer INTO the layout, to change the part in place; NULL
 * if there is none. Valid until the table is next added to, removed from
 * or reordered. */
ScreenPart *screen_layout_part(ScreenLayout *l, ScreenPartKind kind, int id);

/* Removes part 'index'; the later ones move up one. False for no such part. */
bool screen_layout_remove(ScreenLayout *l, int index);

/* Moves part 'from' to place 'to' in the drawing order (0 is drawn first),
 * the parts between shifting by one. False (nothing moved) if either is not
 * a part's index. */
bool screen_layout_move(ScreenLayout *l, int from, int to);

/* The part's point on the screen: its anchor's (ui/hud.h, no margin) plus its offset. */
Vec2 screen_part_place(const ScreenPart *part);

/* The box of a part that has one of its own (GAME, VEIL, PANEL, a screen's
 * own kinds): 'width' x 'height' round its place. A VEIL with no size: the
 * screen. (The other kinds' boxes depend on the content: screen_layout_box.) */
ScreenBox screen_part_box(const ScreenPart *part);

/* ---- Words (ui/screen_layout_draw.c) --------------------------------------- */

/* The colour 'words' has now: its role's (ui_theme()) or its own, times
 * 'light' (over 'dim') when it is lit. */
Color screen_words_color(const ScreenWords *words, float light);

/* How wide 'text' is at 'size' in the words' face (and its style's spacing). 0 for NULL. */
float screen_words_width(const ScreenWords *words, const char *text, float size);

/* Draws 'text' as font_draw_text places it (pos.y the capitals' top, pos.x
 * by 'align') in the words' face, style, colour (at 'light') and layer; the
 * layer in force is put back. With zeroed words and the scene in force it
 * draws exactly what font_draw_text draws in the theme's heading colour.
 * The real font takes the colour only (no gradient, slant or shadow). */
void screen_words_draw(Renderer *r, const ScreenWords *words, const char *text, Vec2 pos, float size, FontAlign align,
                       float light);

/* THE SCREENS' OWN WORDS: what a screen draws itself, not through a part's
 * words (a score table, the controls' keys, a page of help, the DEMO label,
 * the toast), in the THEME's face and layer (ui/theme.h) and the colour
 * given, so the theme restyles them with everything else. Placed as
 * font_draw_text places words (pos.y their capitals' top). With the default
 * theme it draws exactly what font_draw_text draws.
 *     screen_text(r, "SCORE", vec2(x_score, head_y), size, FONT_ALIGN_RIGHT, HINT_COLOR); */
void screen_text(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, Color color);
/* How wide screen_text draws 'text' at 'size' (0 for NULL). */
float screen_text_width(const char *text, float size);
/* Words in the theme's face and layer, in 'color' (SCREEN_ROLE_OWN), not
 * lit, no style: what screen_text draws with. Returned by value. */
ScreenWords screen_words_theme(Color color);

/* ---- Placing and drawing (ui/screen_layout_draw.c) -------------------------- */

/* Tells 'm' where the layout's MENU part (the first, if a game added more)
 * puts it: its x, alignment, face (any of the five: ui/menu.h's MenuFace),
 * row height and words' size, and its area for the pointer (menu_set_area),
 * so the pointer's boxes are where screen_layout_draw draws the rows. Call
 * it after menu_init and whenever the layout or the number of rows changes.
 * False (the menu untouched) if the layout has no MENU part. */
bool screen_layout_place_menu(const ScreenLayout *l, Menu *m);

/* Where part 'index' is on the screen with this content: words' boxes are
 * their capitals' (descenders hang below), the menu's is its block of rows
 * (its valued rows' width, or the pointer's 700 when that is 0), the
 * backdrop's the whole screen, the others' screen_part_box. A zeroed box for no such part or for one
 * whose words are missing. 'c' may be NULL (words and the menu then have
 * no box). */
ScreenBox screen_layout_box(const ScreenLayout *l, int index, const ScreenContent *c);

/* Draws part 'index' alone (a screen that draws something of its own
 * between two parts calls this for each). Nothing for no such part. */
void screen_part_draw(Renderer *r, const ScreenLayout *l, int index, const ScreenContent *c);

/* Draws every part in order: the screen. */
void screen_layout_draw(Renderer *r, const ScreenLayout *l, const ScreenContent *c);

/* ---- The menu's rows (ui/screen_layout_draw.c) ---------------------------- */

/* Fills 'out' (room for 'max') with the rows of the layout's MENU part as
 * they are drawn with this content (ui/menu.h's menu_rows: each row's band,
 * where its words go, its words, whether it is chosen) and returns how
 * many. 0 for no MENU part, no content or no menu. The rows' 'item'
 * pointers are the content's, BORROWED. */
int screen_layout_rows(const ScreenLayout *l, const ScreenContent *c, MenuRow *out, int max);

/* The same for the screen being drawn NOW: while screen_layout_draw or
 * screen_part_draw runs (inside a GAME part's drawing: the game's
 * GAME_SCREEN_DRAW hook, or a row's), the rows of that screen's menu; 0
 * at any other time. On purpose: the GAME_SCREEN_DRAW hook is handed a
 * box, not the screen's layout and content, and this asks for them without
 * a new argument every game would have to take; the screen being drawn is
 * a file-static pointer pair, set and put back round each part's drawing
 * (one screen drawn inside another's part gives its own). One thread: the
 * screens are drawn on the main thread.
 *     MenuRow rows[SCREEN_ROWS_MAX];
 *     const int n = screen_menu_rows(rows, SCREEN_ROWS_MAX);
 *     for (int i = 0; i < n; i++) if (rows[i].chosen) smear(r, rows[i].left, rows[i].top, rows[i].width, rows[i].height); */
int screen_menu_rows(MenuRow *out, int max);

/* ---- A drawing made for one box, shown in another (ui/screen_layout_draw.c) --- */

/* What screen_fit_begin hands to screen_fit_end. A plain value on the
 * caller's stack. */
typedef struct ScreenFit {
    bool          on;       /* false: the two boxes are the same, nothing was done and nothing is to undo */
    Uint32        mark;     /* the batch's size when the drawing began (render/renderer_patch.h) */
    RendererScale before;   /* the scale that was in force */
    Vec2          by;       /* how far the drawing is moved once it is made */
} ScreenFit;

/* A part of a screen's own kind is written for the box it has in the
 * screen's default table, 'made': its places are that screen's tuned
 * numbers. Between these two calls such a drawing lands in 'box' instead,
 * the box the layout gives the part now: scaled by the smaller of the two
 * boxes' ratios (so it keeps its shape and fits) and moved so that the
 * boxes' middles meet. When the boxes are the same (the default table),
 * nothing at all is done: the vertices are the ones the drawing makes.
 * Pair every begin with an end. */
ScreenFit screen_fit_begin(Renderer *r, ScreenBox made, ScreenBox box);
void screen_fit_end(Renderer *r, const ScreenFit *fit);
