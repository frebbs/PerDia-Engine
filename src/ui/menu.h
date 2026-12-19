/* =============================================================================
 * ui/menu.h: a vertical list menu (title, pause and settings screens)
 *
 * The Menu only knows HOW MANY items there are and which one is selected.
 * What the items mean is up to the screen that owns it: each tick it calls
 * menu_update(), which moves the selection and returns an EVENT ("confirm",
 * "left", "right", "back") for the screen to act on. To draw, the screen
 * passes a list of MenuItemView: the text (and optional value) of each item.
 *
 * Keeping meaning out of the widget lets one small module serve every menu.
 *
 * The Menu is a plain struct owned by its screen (the engine's screens keep
 * theirs in app->screens). menu_init resets the selection and the key and
 * mouse state; the look fields (row_height, text_size, gap) are the
 * screen's to set, 0 meaning the standard; so are the place fields (x, align,
 * face), 0 meaning centred on the screen in the display face. A screen made
 * of a table of parts (ui/screen_layout.h) has them all set from its MENU
 * part by screen_layout_place_menu. The item views are borrowed for one
 * menu_draw call only. Used by every engine screen (src/states/).
 *
 * A screen's OWN STYLE: the Menu's 'look' (a MenuLook: the chosen row's
 * colour and marker, the other rows' colour, zero meaning the theme's)
 * restyles one menu; menu_rows says where each row is drawn; and
 * menu_draw_with asks a MenuRowDraw for each row's words first, so a game
 * draws them its own way while the menu keeps the places, keys and pointer.
 *
 * Example (from src/states/pause.c):
 *     menu_init(&app->screens.pause.menu, ITEM_COUNT, ITEM_RESUME);
 *     Menu *m = &app->screens.pause.menu;
 *     screen_layout_place_menu(&app->screens.pause.layout, m);   // or, by hand: menu_set_area(m, top_y, 0.0f)
 *     switch (menu_update(m, &app->input, dt)) {
 *     case MENU_EVENT_MOVED:   app_ui_sound(app, SFX_MENU_MOVE); break;
 *     case MENU_EVENT_CONFIRM: if (m->selected == ITEM_RESUME) state_pop(app); return;
 *     default: break;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "input/input.h"
#include "render/font.h"       /* FontAlign */
#include "render/renderer.h"

/* How far a parked pointer must move before it selects rows again, game units (the screen is 1920 wide). */
#define MENU_MOUSE_WAKE 24.0f

/* What menu_update saw this tick, for the screen to act on. */
typedef enum MenuEvent {
    MENU_EVENT_NONE,
    MENU_EVENT_MOVED,     /* selection changed (play a blip) */
    MENU_EVENT_CONFIRM,   /* FIRE / Enter on the selected item */
    MENU_EVENT_LEFT,      /* left on the selected item (decrease a value) */
    MENU_EVENT_RIGHT,     /* right on the selected item (increase a value) */
    MENU_EVENT_BACK,      /* the BACK or MENU action (Esc / Backspace / pad B / Start), or the right mouse button */
} MenuEvent;

/* How the rows line up on the menu's 'x'. The zero value is the centre, so
 * a zeroed Menu is centred as every menu was before there was a choice. */
typedef enum MenuAlign {
    MENU_ALIGN_CENTRE,   /* rows centred on x */
    MENU_ALIGN_LEFT,     /* rows start at x and run to the right */
    MENU_ALIGN_RIGHT,    /* rows end at x */
} MenuAlign;

/* The face of the rows' words: one of the vector font's three
 * (render/vecfont.h) or the real font (render/sdffont.h: the renderer's
 * own, crisp in the interface's layer). Zero is the display face, as every
 * menu was before there was a choice. */
typedef enum MenuFace {
    MENU_FACE_DISPLAY,     /* the vector font's display face: the engine's look */
    MENU_FACE_READING,     /* its finer reading face */
    MENU_FACE_ROUND,       /* its round face */
    MENU_FACE_REAL,        /* the real font, regular */
    MENU_FACE_REAL_BOLD,   /* the real font, semibold */
} MenuFace;

/* How the chosen row is marked, for ONE menu: zero takes the theme's
 * selector (ui/theme.h's UiSelector); the others take its place for this
 * menu alone (a screen's own look: ui/screen_layout.h's MENU part). The
 * theme's frame and row numbers stay the theme's. */
typedef enum MenuMarker {
    MENU_MARKER_THEME,      /* the theme's selector: every menu as it was */
    MENU_MARKER_HOLO,       /* the small triangle, the faint bar, the scan line */
    MENU_MARKER_CHEVRONS,   /* pulsing chevrons either side (the arcade layout of the rows) */
    MENU_MARKER_BAR,        /* the faint bar alone */
    MENU_MARKER_NONE,       /* nothing: only the chosen row's colour tells it (a game drawing its own mark) */
} MenuMarker;

/* One menu's own colours and marker, over the theme's. All zero: the
 * theme's, exactly. A colour whose alpha is 0 means "the theme's". */
typedef struct MenuLook {
    Color      item;     /* the rows' words; alpha 0: the theme's 'item' */
    Color      chosen;   /* the chosen row's words and its marker; alpha 0: the theme's 'selected' (the bar: its 'line') */
    MenuMarker marker;   /* MENU_MARKER_THEME: the theme's selector */
} MenuLook;

/* One menu's state: how many rows, which is selected, the key repeat and
 * the mouse. Owned by the screen; no pointers inside, nothing to free. */
typedef struct Menu {
    int   count;          /* number of items */
    int   selected;       /* 0 .. count-1 */
    int   held;           /* direction held last tick (for key repeat), 0 = none */
    float repeat_timer;   /* seconds until a held direction repeats */
    float row_height;     /* spacing of the rows when drawn; 0 = the standard (tune.menu_row_height, 74) */
    float text_size;      /* size of the rows' words; 0 = the standard (tune.menu_text_size). A screen with many close rows makes it smaller */
    int   gap_after;      /* a space of 'gap' units after this row (for headings under it); used only when gap > 0 */
    float gap;
    float x;              /* where the rows are across the screen; 0 = its middle. With 'align' it places the menu anywhere (ui/screen_layout.h does) */
    MenuAlign align;      /* how the rows line up on 'x': centred (zero, the standard), from it, or up to it */
    MenuFace face;        /* the face of the rows' words; zero = MENU_FACE_DISPLAY, the standard */
    MenuLook look;        /* this menu's own colours and marker; zero = the theme's */
    bool  area_set;       /* menu_set_area was called: the mouse can point at the rows */
    float area_top;       /* where the rows are on screen: the same 'top_y' and 'width' as menu_draw is given */
    float area_width;
    bool  mouse_parked;   /* the pointer is where it was when the menu opened or a key was last used: it selects nothing until it has moved well away */
    bool  park_known;     /* 'park_x / park_y' hold that place */
    float park_x, park_y;
} Menu;

/* What one item looks like this frame. 'value' may be NULL (a plain item,
 * drawn centred). If 'bar_max' > 0, a bar of 'bar_max' segments with
 * 'bar' of them lit is drawn instead of the value text. */
typedef struct MenuItemView {
    const char *label;    /* BORROWED: the row's words (only read during menu_draw) */
    const char *value;    /* BORROWED: the value's words, or NULL */
    int         bar;
    int         bar_max;
} MenuItemView;

/* Where one row is drawn this frame and what it shows: what a game needs
 * to draw behind a row, or to draw the row's words itself (menu_draw_with;
 * ui/screen_layout.h's screen_menu_rows and GAME_SCREEN_ROW_DRAW). Plain
 * values but for 'item', BORROWED from the caller's views: valid only for
 * the call it was handed in. */
typedef struct MenuRow {
    int   index;                 /* 0 .. count-1 */
    bool  chosen;                /* the menu's selected row */
    const MenuItemView *item;    /* its label, value and bar (BORROWED) */
    float left, top, width, height;   /* the row's band: where the pointer chooses it (menu_row_at), one row high */
    Vec2  text_at;               /* where the engine puts the label: x by 'text_align', y the capitals' top */
    float text_size;             /* the label's capitals' height */
    FontAlign text_align;
    float text_width;            /* the label's width in the menu's face */
    float value_x;               /* a value's right end (a valued row in a menu with a width), else 0 */
    MenuFace face;
    Color color;                 /* the colour the engine draws the label in (the chosen row's or an item's) */
} MenuRow;

/* A game's (or a screen's) own drawing of a row's words: true when it drew
 * them (the engine then draws no label, value or bar for that row), false
 * to leave the row to the engine. 'user' is what menu_draw_with was given. */
typedef bool (*MenuRowDraw)(Renderer *r, const MenuRow *row, float time, void *user);

/* Starts the menu with 'count' rows and row 'selected' chosen (0 if out of
 * range), no key held and the pointer parked. The other fields (the look,
 * the area) are left as they are: a screen sets them itself, so a Menu
 * should start zeroed. On purpose: menu_init is called each time the
 * screen is entered, and the look and area are the screen's own settings,
 * set when it chooses (some before menu_init, some after); clearing them
 * here would undo them. A Menu inside a zeroed struct (app->screens, a
 * World) starts zeroed. */
void menu_init(Menu *m, int count, int selected);

/* Where row 'i' is drawn when the rows start at 'top_y' (its top edge, as
 * menu_draw puts it): the row spacing, plus the gap for the rows after it. */
float menu_row_y(const Menu *m, float top_y, int i);

/* Tells the menu where its rows are drawn (the 'top_y' and 'width' given to
 * menu_draw), so the MOUSE can use it: moving the pointer onto a row
 * selects it, a left click confirms it, the right button goes back. A menu
 * that is never told this ignores the mouse.
 *
 * The keys keep the last word: after a key is used (and when the menu
 * opens) the pointer is "parked" and selects nothing until it has been
 * moved MENU_MOUSE_WAKE units from where it lay, so a mouse that is nudged
 * or drifts cannot take the selection from a keyboard or gamepad player.
 * A click always counts. */
void menu_set_area(Menu *m, float top_y, float width);

/* The row the point (x, y) is on, or -1. (Only after menu_set_area.) */
int menu_row_at(const Menu *m, float x, float y);

/* Reads the menu actions for this tick from 'input' (borrowed, only read)
 * and moves the selection. BACK wins over CONFIRM, which wins over the
 * mouse and the directions. Up and down wrap round. Holding a direction
 * repeats after a short delay, like a keyboard does (tune.menu_repeat_*). */
MenuEvent menu_update(Menu *m, const Input *input, float dt);

/* Draws the items as rows starting at 'top_y', centred on the screen (or
 * lined up on the menu's 'x' as its 'align' says, in its 'face').
 * 'items' is an array of m->count views (borrowed for this call). 'width' > 0
 * puts labels on the left and values on the right of a row that wide (with
 * width 0 a value is not drawn); the selected row is highlighted and its
 * chevrons pulse with 'time' (seconds). Colours come from ui_theme(). */
void menu_draw(const Menu *m, Renderer *r, const MenuItemView *items, float top_y,
               float width, float time);

/* menu_draw, with 'draw_row' (may be NULL: menu_draw itself) asked for each
 * row's words first. The marks round the rows (the frame, the numbers, the
 * chosen row's marker) are still the engine's, by the menu's look. */
void menu_draw_with(const Menu *m, Renderer *r, const MenuItemView *items, float top_y, float width, float time,
                    MenuRowDraw draw_row, void *user);

/* Fills 'out' (room for 'max') with the rows as menu_draw would draw them
 * from 'top_y' and 'width', and returns how many (at most 'max'; 0 for
 * NULL items). Reads the theme (the rows' layout follows its selector). */
int menu_rows(const Menu *m, const MenuItemView *items, float top_y, float width, MenuRow *out, int max);
