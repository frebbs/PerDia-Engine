/* =============================================================================
 * ui/ui.h: the interface's pieces: panels, readouts and things to act on
 *
 * What a person reads and acts through over a game, a viewer or a world
 * (PLAN.md, "The interface"). IMMEDIATE MODE: a piece is a function call.
 * It finds its place in the panel that is open, draws itself, and returns
 * what the person did to it this tick. No tree of widgets is kept and
 * nothing is allocated; all that lasts from one tick to the next is one
 * fixed struct, the Ui (which piece has the focus, where the pointer was).
 *
 *     ui_panel_begin(ui, HUD_TOP_RIGHT, 30, 30, 420, "Assist");
 *     ui_value(ui, "Speed", "212 m/s");                 // a READING piece
 *     if (ui_button(ui, "Brake")) world->brake = true;  // an ACTING piece
 *     ui_panel_end(ui);
 *
 * FOUR PARTS, kept apart:
 *   UiInput  one tick's input as the pieces want it (a pointer, a button,
 *            confirm, back, directions). Two adapters fill it: from a
 *            host's raw keys (ui_input_from_host) and from a game's actions
 *            (ui_input_from_actions). A piece never asks which.
 *   UiStyle  how things look: the face of the words, their sizes, colours
 *            by role, a panel's opacity and padding. Three come with the
 *            engine (ui_style_holo, the default; ui_style_neon,
 *            ui_style_clean); a project copies one
 *            and changes fields.
 *   Layout   where things go, in the 1920 x 1080 picture's units: a panel
 *            hangs from one of the nine anchors of ui/hud.h (or stands at a
 *            point), and the pieces stack downward in it as rows; ui_row
 *            splits the next row into columns. A panel is as tall as what
 *            was put in it, in the same frame (render/renderer_patch.h).
 *   Pieces   reading: heading, label, note, value, bar, prompt, gap, a
 *            wrapped paragraph, free text at an anchor, and a label pinned
 *            to a point of the world (ui_pin). Acting: button, toggle,
 *            slider, stepper, list, a choice of a few on one row, and a
 *            pin that can be chosen.
 *
 * PANELS THAT SCROLL. A panel whose rows are taller than the room the
 * picture leaves it stays that tall and its rows SCROLL inside it, cut
 * cleanly at its edges: the wheel, a slim bar, the keys and a pad move
 * them (ui/ui_scroll.h). The caller puts in every row as before; a panel
 * that fits looks exactly as it did.
 *
 * A STYLE FROM A TEXT FILE. The look need not be compiled in: ui_style_parse
 * reads lines of "name = value", one for each field of UiStyle, on top of
 * the style it is handed (assets/styles/neon.style and clean.style are the
 * two built-in looks written that way). A host reads a file while it runs
 * (ui_style_load); a game may instead BAKE the text into its program
 * (CMake's perdia_bake_text, the BAKE TEXT lab) and parse the array, so it
 * ships no loose file.
 *
 * A SCREEN OVER THE WORLD (options, help) is built from these pieces by
 * ui/ui_screen.h; what lies behind it is drawn by ui/ui_backdrop.h.
 * GRAPHS (numbers over time, one number against another) are reading
 * pieces of ui/ui_graph.h, with the ring buffer of samples they read.
 *
 * THE TICK AND THE FRAME. The engine updates in fixed TICKS and draws
 * FRAMES, several a tick or none (core/host.h). Input belongs to a tick, a
 * picture to a frame, so the same pieces are called in TWO PASSES, and
 * ui_begin's arguments say which:
 *
 *     ui_begin(ui, NULL, &input, dt)    the TICK's pass, in the update: the
 *                                       pieces are laid out and ACT (return
 *                                       true, change the number they are
 *                                       given); nothing is drawn;
 *     ui_begin(ui, r, NULL, 0)          the FRAME's pass, in the draw: the
 *                                       same pieces DRAW, with the focus and
 *                                       the pointer as the last tick left
 *                                       them; every acting piece returns
 *                                       false and changes nothing.
 *
 * Write the interface once, as a function that takes the Ui, and call it
 * from both. Each tick's input is then acted on exactly once, whatever the
 * frame rate: no click is lost when a frame is skipped and none counts
 * twice when two frames show one tick. And every result is applied inside
 * the update, in tick order, which is what a deterministic game (a replay,
 * a lockstep) needs. (Both arguments at once, ui_begin(ui, r, &input, dt),
 * acts and draws in one pass: for a tool that draws exactly once a tick.)
 *
 * STATE THE DRAW MUST NOT WRITE. An acting piece is handed a POINTER to
 * the value it shows (bool *on, float *v, int *selected). The contract:
 * it READS the value in both passes; it WRITES it only in a tick's pass,
 * and only on the tick the person changed it, which is the tick it returns
 * true. A frame's pass never writes through any piece's pointer. So a
 * draw function that is handed its world as 'const' needs no kept copy of
 * anything: it gives each piece a LOCAL to point at (and the Ui, a plain
 * value, is copied the same way). The pieces are then written once, read
 * the state as const, and change one small struct (from labs/game/lab_ui.c):
 *     static bool lab_ui_pieces(Ui *ui, const LabUi *s, LabUiSet *set)
 *     ...
 *     LabUiSet set = s->set;   // the tick's pass: the pieces change a copy, the update keeps it
 *     ui_begin(&s->ui, NULL, &in, t->dt);
 *     const bool changed = lab_ui_pieces(&s->ui, s, &set);
 *     ui_end(&s->ui);
 *     ...
 *     s->set = set;
 *     ...
 *     Ui ui = s->ui;           // the frame's pass ('s' is const): both copies are thrown away
 *     LabUiSet set = s->set;
 *     ...
 *     ui_begin(&ui, r, NULL, 0.0f);
 *     (void)lab_ui_pieces(&ui, s, &set);
 * A value that lives elsewhere in a world gets a local of its own, applied
 * by the update when the piece returns true. AN ENUM is handed over the
 * same way, since an 'int *' may not point at an enum: copy it to an int,
 * and cast it back when the piece says it changed:
 *     int view = (int)set->view;   // an enum's value in an int the piece can point at
 *     if (ui_choice(ui, "VIEW", VIEWS, LAB_UI_VIEWS, &view)) set->view = (LabUiView)view;
 *
 * SHOWN BUT NOT LIVE. A HUD that stays on the screen while its host is not
 * taking interface input (a game in flight, the pointer captured) is a
 * READOUT: ui_set_enabled(ui, false). Nothing is then hot, active or in
 * focus, no focus mark is drawn, and the acting pieces are drawn without
 * their button-like backgrounds: a switch as a quiet mark, a slider and a
 * stepper as their number, a choice as its chosen words, a list as its
 * chosen row. They take the same rows, so nothing jumps, and return false.
 * ui_set_enabled(ui, true) brings back the focus the Ui had.
 *
 * POINTER AND KEYS. The pointer over a piece makes it HOT; pressing on it
 * makes it ACTIVE until the button is let go; the directions move the FOCUS
 * through the acting pieces in the order they were called, wrapping at both
 * ends, and confirm acts on the piece in focus. The keys keep the last word
 * (the rule of ui/menu.h): after a key is used the pointer is PARKED and
 * points at nothing until it has moved UI_POINTER_WAKE units from where it
 * lay, so a nudged mouse does not take the focus. A click always counts.
 *
 * WITHOUT A POINTER (a gamepad, or the keys alone) every acting piece is
 * reached and used: up / down walk the focus, left / right change the piece
 * in focus (a slider, a stepper, a switch, a screen's tabs), confirm acts
 * on it, back leaves. ui_input_from_actions fills all of that from a pad
 * (the d-pad or the left stick, A, B, and the shoulders as 'tab').
 *
 * KEYS BY THEIR NAMES. A prompt for an action a player may rebind takes
 * its key's name from the bindings (ui/ui_keys.h: ui_prompt_action), not
 * from a text typed into the code.
 *
 * IDS. An acting piece is known from tick to tick by a number made from
 * its label (ui_id). Two pieces with the same label in one pass need a
 * salt: ui_set_salt(ui, row) before them, ui_set_salt(ui, 0) after. A
 * panel is known the same way, by its title (untitled: by its anchor and
 * margins, or its point): its height is remembered under that number, so
 * a panel that comes and goes does not disturb the others.
 *
 * ACCESSIBILITY. With the renderer's 'hud_large' (render/renderer.h) the
 * words, rows and panels are drawn style.large_scale times bigger; with
 * 'reduce_flashing' the focus mark holds still. A drawing pass reads both
 * from its renderer; a host whose update cannot see the renderer says so
 * with ui_set_access, so the pointer's boxes match the picture.
 *
 * Ownership: the Ui is the host's or the game's, one fixed struct (no heap;
 * small enough for a World or a static). It COPIES the style it is given.
 * The Renderer and the UiInput are BORROWED from ui_begin to ui_end and no
 * longer; every text is borrowed for its call. This header and every file
 * behind it but ui_input_actions.c depend on no game, so a host links them
 * from the library perdia.
 *
 * Example (from view/main.c, view/view_hud.c and labs/game/lab_ui.c):
 *     // The tick's pass, in a host's update:
 *     UiInput ui_in;
 *     ui_input_from_host(&ui_in, in, false);   // false: W A S D are the camera's
 *     ui_begin(&v->ui, NULL, &ui_in, dt);
 *     view_hud(v, &v->ui);
 *     ui_end(&v->ui);
 *
 *     // The frame's pass, in its draw:
 *     ui_begin(&v->ui, &h->renderer, NULL, 0.0f);
 *     view_hud(v, &v->ui);
 *     ui_end(&v->ui);
 *
 *     // The pieces both call. Reading ones:
 *     ui_panel_begin(ui, HUD_BOTTOM_LEFT, MARGIN, MARGIN, READOUT_WIDTH, s->title);
 *     snprintf(text, sizeof text, "%llu", (unsigned long long)v->params.seed);
 *     ui_value(ui, "Seed", text);
 *     ...
 *     ui_panel_end(ui);
 *
 *     // Acting ones, which change a game's state in its update:
 *     changed |= ui_toggle(ui, "ASSIST", &set->assist);
 *     changed |= ui_slider(ui, "THRUST", &set->thrust, 0.0f, 1.0f, 0.05f);
 *     changed |= ui_stepper(ui, "CREW", &set->crew, 1, 9);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render/uiview.h"   /* UiView: where a point of the world is on the screen (ui_pin) */
#include "ui/hud.h"   /* HudAnchor: the nine anchors */
#include "ui/ui_number.h"   /* a number scrubbed, typed and held: its state, part of the Ui */

/* The two kinds of input are only named here (their headers are
 * core/host.h and input/input.h, and the second belongs to a game). A
 * pointer to a struct can be declared without the struct's fields. */
struct HostInput;
struct Input;

/* How far a parked pointer must move before it points at pieces again,
 * logical units (the picture is 1920 wide): the same as ui/menu.h's. */
#define UI_POINTER_WAKE 24.0f

/* A direction held this long repeats (seconds), then this often. */
#define UI_REPEAT_DELAY 0.35f
#define UI_REPEAT_INTERVAL 0.09f

/* ---- Input -------------------------------------------------------------------- */

/* One tick's input, as the pieces read it. A plain value: zeroed, nothing
 * is pressed and there is no pointer. Filled by an adapter below, or by
 * hand (a test, a bot). */
typedef struct UiInput {
    float pointer_x, pointer_y;   /* where the pointer is, logical units of the 1920 x 1080 picture */
    bool  pointer_valid;          /* false: there is no pointer (never moved, or over the black bars) */
    bool  pressed;                /* the primary button went down this tick */
    bool  held;                   /* it is down this tick */
    bool  released;               /* it went up this tick (may be left false: the Ui also sees 'held' end) */
    bool  confirm;                /* confirm was pressed this tick (Enter, pad A): acts on the piece in focus */
    bool  back;                   /* back was pressed this tick (Esc, pad B). No piece reads it: it is here
                                   * so a host shuts its own panel from the same struct */
    int   nav_x, nav_y;           /* the direction HELD this tick: -1 left / up, 0, +1 right / down. The Ui
                                   * makes the first push and the repeats from it (UI_REPEAT_*) */
    int   adjust;                 /* -1 / +1 held: change the piece in focus (as nav_x does), for keys of its own */
    float wheel;                  /* wheel notches this tick, > 0 away from the user: changes the HOT slider */
    int   tab;                    /* -1 / +1 HELD this tick: the page before / after of a screen with tabs
                                   * (ui/ui_screen.h; a pad's shoulders, Page Up / Page Down). The Ui acts on
                                   * the tick it changes, with no repeat */
    bool  fine, coarse;           /* Shift / Ctrl held: a number scrubbed ten times finer / coarser */
    bool  edit, spare;            /* Enter went down (the keyboard's, not a pad's): opens a number's text field.
                                   * 'spare' is always false: no stray byte before 'text' ends the struct */
    char  text[UI_TYPED_CHARS];   /* what was typed this tick for a number's field, in order ('\b' takes one
                                   * back; ui_input_type fills it and 'edit'; ui/ui_number.h) */
} UiInput;

/* Fills '*out' (every field written) from a host's raw input (core/host.h)
 * for this tick: the mouse and its left button, the wheel, the arrow keys
 * as directions, Enter as confirm, Esc or Backspace as back, minus and
 * equals (and the keypad's minus and plus) as adjust, Page Up and Page Down
 * as tab, Shift / Ctrl as fine / coarse, the keys typed (ui_input_type).
 * 'wasd': W A S D are directions too (false for a host that flies
 * its camera with them). The pointer is valid while it is over the picture.
 * A HostInput carries no gamepad: a host's interface is used with the keys
 * or the pointer. Pure; 'in' is only read. */
void ui_input_from_host(UiInput *out, const struct HostInput *in, bool wasd);

/* Fills '*out' from a game's Input (input/input.h) for this tick, the way
 * the engine's menus read it (ui/menu.h): the fixed menu directions (the
 * arrows, the d-pad, the stick), confirm (Enter, pad A and the game's
 * actions that confirm, not pressed by the mouse), BACK or MENU as back,
 * the mouse with its left button, and the wheel. So a GAMEPAD drives every
 * piece: the d-pad or the left stick as directions (left / right change the
 * piece in focus), A confirms, B goes back. 'tab' is the engine's two fixed
 * page actions (ACTION_MENU_PAGE_PREV / _NEXT: Page Up / Page Down, a
 * pad's shoulders), read from the Input like every other field here: so a
 * bot, a test and a replay turn a page as a player does. A game may bind
 * the same keys or buttons to actions of its own; both are then pressed,
 * and the game ignores its own while ui_wants_keys says a screen is open.
 * Per game (it reads the game's actions): not in the library a host links.
 * 'in' is only read. */
void ui_input_from_actions(UiInput *out, const struct Input *in);

/* ---- Style -------------------------------------------------------------------- */

/* The face the words are drawn in. The three vector faces are
 * render/vecfont.h's; the two real ones are the baked font's, regular and
 * bold. (New faces go at the end: the numbers are kept.) */
typedef enum UiFace {
    UI_FACE_VECTOR_DISPLAY,   /* the arcade look: fixed width, neon lines */
    UI_FACE_VECTOR_READING,   /* the vector font's finer, proportional face */
    UI_FACE_REAL,             /* the real font, regular */
    UI_FACE_REAL_BOLD,        /* the real font, bold */
    UI_FACE_VECTOR_ROUND,     /* the vector font's round face: true curves, for longer text (VECFONT_ROUND) */
} UiFace;

/* A colour of the style by what it is FOR: how a caller names the colour
 * of words it places itself (ui_note, ui_text_at). The style decides what
 * the colour is, so the words follow a change of style. */
typedef enum UiRole {
    UI_ROLE_TEXT,      /* style.text: ordinary words */
    UI_ROLE_DIM,       /* style.dim: a note, a label */
    UI_ROLE_HEADING,   /* style.heading */
    UI_ROLE_VALUE,     /* style.value: a number read out */
    UI_ROLE_ACCENT,    /* style.accent: what is switched on */
    UI_ROLE_WARN,      /* style.warn: a warning, a mark that must be seen */
} UiRole;

/* How the interface looks, apart from where things are. A plain value:
 * copy one of the two below and change fields. Sizes are logical units at
 * the normal HUD size. (The three spare bytes keep the struct free of
 * hidden padding, so a Ui inside a world that is compared or hashed byte
 * for byte holds no stray bytes.) */
typedef struct UiStyle {
    UiFace face;            /* the words' face */
    float  text_body;       /* capitals' height of ordinary words */
    float  text_small;      /* of notes and prompts */
    float  text_heading;    /* of ui_heading */
    float  text_title;      /* of a panel's title: the top of the scale (title, heading, body, small); never drawn below text_heading */
    Color  text;            /* ordinary words */
    Color  dim;             /* a value's label, a note */
    Color  heading;         /* titles and headings */
    Color  value;           /* a number read out, the chosen row of a list */
    Color  accent;          /* what is switched on: a toggle's mark, a slider's knob */
    Color  warn;            /* a low bar, a warning note */
    Color  panel;           /* a panel's background (its alpha times panel_opacity) */
    Color  panel_edge;      /* the line round a panel, a prompt's key box, a rule */
    Color  focus;           /* the frame round the acting piece in focus */
    Color  bar_fill;        /* a bar's filled share */
    Color  bar_back;        /* the rest of a bar; an acting piece's own background */
    float  panel_opacity;   /* 0..1: how much of the world a panel hides */
    float  padding;         /* from a panel's edge to its rows */
    float  row_gap;         /* between two rows */
    float  edge_width;      /* the lines' thickness (0: no line round a panel) */
    float  large_scale;     /* how much bigger everything is with the large HUD (1.25) */
    float  panel_radius;    /* a panel's corner radius (0: square corners with the line round it; above 0: round, no line) */
    float  shadow;          /* 0..1: how dark the soft shadow under a panel is (0: none) */
    bool   in_scene;        /* true: drawn in the scene, bloomed with it (the arcade look); false: in the
                             * interface layer, after the post-effects, crisp */
    bool   title_bold;      /* a panel's title in the bold face (a real face's; the vector faces have none) */
    bool   spare[2];        /* always false */
} UiStyle;

/* The arcade look: the vector display face in the engine's cyan and
 * magenta, drawn in the scene so it blooms. Returned by value. */
UiStyle ui_style_neon(void);

/* The look for worlds: the real font (regular), light words on dark
 * translucent panels, drawn in the interface layer. Returned by value. */
UiStyle ui_style_clean(void);

/* The engine's default (ui_init with NULL): the clean look's sizes and
 * layer in the holographic colours of the engine's screens (ui/theme.h):
 * near-white words with a cyan tint, thin cyan-white lines round square
 * panels, a pale amber accent. Returned by value. */
UiStyle ui_style_holo(void);

/* Changes '*style' as the lines of 'text' say (BORROWED, ends in '\0'):
 *     # a comment (also after a value)
 *     base = clean              optional, before any other line: start again from neon, clean or holo
 *     face = real               vector_display | vector_reading | vector_round | real | real_bold
 *     accent = #4fd8ff          a colour: #rrggbb or #rrggbbaa, or numbers 0..1: r g b, or r g b a
 *     text_body = 20            a number
 *     in_scene = no             yes | no (true, false, on, off)
 * One line a field, named as the field of UiStyle is; fields not named keep
 * the value '*style' came with. Pure: no file, no allocation. False if a
 * line is refused (an unknown name, a value that is not one or is out of
 * range, a name given twice, 'base' after another line): '*style' is then
 * left exactly as it was, and 'error' (the caller's array of 'error_size'
 * bytes, may be NULL) says which line and why: "line 7: unknown name 'colour'".
 * A number is read exactly as the C compiler reads it, so a file can say
 * precisely what a style built in code holds. */
bool ui_style_parse(UiStyle *style, const char *text, char *error, size_t error_size);

/* Reads the file at 'path' and hands its text to ui_style_parse. False,
 * with the reason in 'error', if the file cannot be read or a line is
 * refused; '*style' is then unchanged. The file's bytes are freed before
 * it returns: the caller owns nothing afterwards. For a host or a tool; a
 * game's files are found beside its program (core/paths.h), or baked in. */
bool ui_style_load(UiStyle *style, const char *path, char *error, size_t error_size);

/* Writes '*style' as text ui_style_parse reads back to the very same bytes:
 * every field, one a line, colours as four numbers. At most 'size' bytes
 * go to 'out' (the caller's; always ended with '\0' when size > 0). Returns
 * the length of the whole text, as snprintf does: 'size' or more means it
 * was cut short. */
size_t ui_style_write(const UiStyle *style, char *out, size_t size);

/* ---- The Ui ------------------------------------------------------------------- */

/* Fixed sizes: panels whose height is remembered from the pass before (a
 * panel hanging from the bottom edge starts at the right place with it),
 * the most columns of one row, and the boxes of one pass that later pins
 * keep clear of (ui_pin). */
enum { UI_MAX_PANELS = 16, UI_MAX_COLUMNS = 8, UI_MAX_TAKEN = 24 };

/* The teaching pieces' fixed sizes (ui/ui_teach.h): the "more" sections
 * kept open at once, and the most bytes of a hover tip's words. */
enum { UI_MAX_MORE = 16, UI_TIP_CHARS = 400 };

/* A box in the picture: its top-left corner, width and height (y grows
 * downwards), logical units. w 0: no place. Kept inside a Ui; a caller
 * reads one through ui_last_box (ui/ui_teach.h). */
typedef struct UiRect {
    float x, y, w, h;
} UiRect;

/* How a panel was scrolled (ui/ui_scroll.h: ui_last_panel). A plain value. */
typedef struct UiScrollView {
    UiRect box;        /* the whole panel, as drawn (w 0: no panel was closed this pass) */
    UiRect view;       /* the part its scrolled rows show in (between the title and the foot) */
    float  scroll;     /* how far its rows are scrolled up now, units */
    float  range;      /* how far they can be (0: they fit, nothing scrolls) */
    float  content;    /* how tall its scrolled rows are, all of them */
    Uint32 bar;        /* its scroll bar's id, an acting piece (0: it fits and has none) */
} UiScrollView;

/* One remembered panel: the number it is known by (0: an empty slot), the
 * height it had when it was last closed, and when that was (Ui.panel_clock
 * then: the slot used longest ago is the one given away when all are
 * taken). Inside a Ui; not for a caller to read. */
typedef struct UiPanelSlot {
    Uint32 id;
    float  height;
    Uint32 used;
    /* Its SCROLLING (ui/ui_scroll.c), kept from pass to pass, all 0 for a
     * panel that fits: */
    float  over;       /* how much taller its rows are than the room it has (0: they fit) */
    float  scroll;     /* where the person asked it to be scrolled to, units down from the top (a tick's pass writes it) */
    float  shown;      /* where it is scrolled to now: eases to 'scroll' (a tick's pass writes it) */
    float  footer;     /* the height of its foot (ui_panel_footer) */
    Uint32 revealed;   /* what was last scrolled into view by a light or a lit part (ui_internal_reveal), once */
} UiPanelSlot;

/* The panel that is open (one at a time: panels do not nest). Inside a Ui;
 * not for a caller to read. */
typedef struct UiPanel {
    int    anchor;           /* a HudAnchor, or -1: placed at (at_x, at_y) */
    float  margin_x, margin_y;
    float  at_x, at_y;
    float  x, y, w;          /* its top-left corner as laid out, and its width */
    float  cursor;           /* the top of the next row */
    float  row_height;       /* the tallest piece of the row being filled */
    int    columns, column;  /* the row being filled: how many columns, and the next one (columns 0: none) */
    Uint32 id;               /* the number it is known by: its title and the salt, or its place (ui.h, IDS) */
    Uint32 mark;             /* where its background's vertices are in the batch (render/renderer_patch.h) */
    Uint32 shade;            /* ...of which the first are its shadow's: how many (0: none) */
    float  dx, dy;           /* a panel the person arranges: how far it was moved from where it hangs */
    struct UiPanelPlace *place;   /* ...and the caller's record of that, BORROWED until ui_panel_end (NULL: not such a panel) */
    /* Its scrolled part (ui/ui_scroll.c): */
    float  room;             /* the most it may be tall; taller rows scroll (ui_panel_max_height) */
    float  body_top;         /* where its rows start (under the title), as if not scrolled */
    float  scroll;           /* how far its rows are moved up this pass (the slot's 'shown') */
    float  view_top, view_bottom;   /* the part of its rows that shows, as the pass before left it (no scroll: all) */
    float  content_end;      /* where the scrolled rows ended, as if not scrolled (ui_panel_footer) */
    float  footer_top;       /* where its foot starts (ui_panel_footer) */
    Uint32 bar;              /* its scroll bar's id (an acting piece, made from the panel's) */
    Uint32 revealed;         /* what the pass before last scrolled into view (the slot's, taken at the start of a tick's pass) */
    float  footer_h;         /* how tall its foot is (ui_panel_footer; 0: none) */
    Uint8  clip, clip_before;   /* the renderer's clip its rows are cut to, and the one in force before (render/layer.h) */
    bool   scrolls;          /* its rows did not fit in the pass before: they are cut and may be scrolled */
    bool   footer;           /* ui_panel_footer was called: the rows now are its foot */
    bool   marked;           /* ...and that they really are there */
    bool   open;
    bool   movable;          /* opened by ui_panel_begin_movable: its title is a handle with a fold mark */
    bool   folded;           /* ...and only its title shows */
} UiPanel;

/* The interface's state. The host or the game owns one (zeroed, then
 * ui_init); read its fields, change them only through the functions. The
 * fields down to 'panel_slot' last from pass to pass; the rest are one
 * pass's and are reset by ui_begin. */
typedef struct Ui {
    Renderer *r;               /* BORROWED from ui_begin to ui_end; NULL between passes and in a tick's pass */
    UiStyle   style;           /* a copy */
    Uint32    hot;             /* the acting piece under the pointer (0: none) */
    Uint32    active;          /* the one the button went down on, until it is let go */
    Uint32    focus;           /* the one the keys act on */
    Uint32    salt;            /* mixed into every id (ui_set_salt) */
    int       held_dir;        /* the direction held last tick, for the repeat */
    float     repeat_timer;    /* seconds until it repeats */
    float     time;            /* seconds of ticks, for the focus mark's pulse */
    float     park_x, park_y;  /* where the pointer lay when it was parked */
    float     last_x, last_y;  /* where it was last tick */
    float     grab_x, grab_y;  /* a panel held by its title: the pointer's place less the panel's move (ui_panel_begin_movable) */
    float     scale;           /* the interface's size (ui_set_scale; 0, as a zeroed Ui has it, is 1) */
    bool      parked;          /* the pointer points at nothing until it moves away from there */
    bool      park_known;      /* park_x / park_y hold that place */
    bool      pointer_known;   /* last_x / last_y hold a place */
    bool      was_held;        /* the button was down last tick */
    bool      drag;            /* the active piece is being dragged (a slider held by its track) */
    bool      wants_pointer;   /* the last tick's pass: the pointer was over a panel or holds a piece */
    bool      large;           /* drawn style.large_scale times bigger (ui_set_access, or the renderer's style) */
    bool      reduce_flashing; /* the focus mark holds still */
    bool      show;            /* drawn in the SHOW layer, the one made for a recording (ui_set_show) */
    bool      wants_keys;      /* the last tick's pass: a screen was open, the keys are its own (ui_wants_keys) */
    bool      pin_no_arrows;   /* a pin whose point is out of the picture is not drawn (ui_set_pin_arrows) */
    bool      disabled;        /* shown but not live: a readout (ui_set_enabled; kept this way round so a zeroed Ui is
                                * live). The twelfth bool: they end on a multiple of four bytes, no stray one after */
    int       tab_held;        /* UiInput.tab last tick: 'fire_tab' is its change */
    Uint32    panel_clock;     /* counts the panels closed: a slot's 'used' is its value then */
    UiPanelSlot panel_slot[UI_MAX_PANELS];   /* each panel's height in the pass before, by its id */
    /* The teaching pieces (ui/ui_teach.h), from pass to pass: */
    Uint32    tip_id;          /* the tip under the pointer (or the keys' focus) last tick (0: none) */
    float     tip_time;        /* seconds it has been there */
    Uint32    coach_key;       /* the coach card's step as last shown (made from its words) */
    float     coach_time;      /* seconds that step has been shown */
    float     coach_height;    /* the card's height in the pass before */
    float     coach_x, coach_y; /* where the card stood last tick beside a FREE target (ui_spotlight_at): it stays while that moves a little */
    Uint32    coach_held;      /* the step (coach_key) that place is for (0: none) */
    Uint32    more_open[UI_MAX_MORE];   /* the ui_more sections that are open, by id (0: an empty slot) */
    Uint32    focus_reveal;    /* the piece the keys moved the focus to: scrolled into view when next called (0: none) */
    UiNumberState number;      /* the numbers scrubbed, typed into and held (ui/ui_number.h) */

    /* ---- one pass ---- */
    UiInput   in;              /* this tick's input (zero in a frame's pass) */
    UiPanel   panel;
    bool      acting;          /* this pass reads input: pieces may return true */
    bool      pointer_live;    /* the pointer is valid and not parked */
    bool      pointer_moved;   /* ...and moved since last tick */
    bool      nav_used;        /* this tick's direction has moved the focus */
    bool      focus_next;      /* the next acting piece takes the focus */
    bool      focus_last;      /* the last one does, at ui_end (up from the first) */
    bool      focus_seen;      /* the piece in focus was called this pass */
    bool      focus_moved;     /* the focus moved by a key this pass: confirm does not also act */
    bool      over_panel;      /* the pointer was inside a panel this pass */
    bool      modal;           /* a screen is open this pass (ui/ui_screen.h): the pointer and the keys are its own */
    int       fire_tab;        /* the page before / after was asked for this tick: -1 / +1, else 0 */
    float     dt;              /* this tick's length, seconds (0 in a frame's pass) */
    int       fire_x, fire_y;  /* the direction that fired this tick (first push or a repeat), else 0 */
    Uint32    next_hot;        /* the piece under the pointer this pass */
    Uint32    first_id, prev_id;   /* the first acting piece of the pass, and the one before the current */
    int       panels, pieces, acting_pieces;   /* how many were called this pass (tests, a lab's readout) */
    int       layer_before;    /* the renderer's layer when ui_begin took it (a RenderLayer), put back by ui_end */
    int       taken_count;     /* how many of 'taken' are filled this pass */
    UiRect    taken[UI_MAX_TAKEN];   /* this pass's closed panels and pins' labels, in the order called: a later pin's label is moved clear of them */
    UiRect    last_box;        /* the last piece's box (ui_last_box) */
    Uint32    last_touch;      /* the acting piece in that box (0: a reading piece) */
    Uint32    tip_next;        /* the tip under the pointer or the keys' focus this pass */
    Uint32    wheel_panel;     /* the last panel closed this pass with the pointer on it: the wheel scrolls it (0: none) */
    int       wheel_taken;     /* a piece used this tick's wheel (a slider): no panel scrolls with it */
    Uint32    scroll_to_id;    /* the piece to scroll into view this pass (ui_scroll_to; 0: none) */
    Uint32    next_panel_id;   /* the id the next panel opened takes instead of its own (0: its own; for the coach card) */
    UiScrollView last_panel;   /* the last panel closed this pass (ui_last_panel) */
    Uint32    spot_id;         /* the piece to light up this pass (ui_spotlight; 0: none) */
    UiRect    spot_box;        /* where it was found (w 0: not yet) */
    UiRect    tip_box;         /* the piece whose tip ui_end draws (w 0: none) */
    UiRect    coach_box;       /* the coach card of this pass, for its arrow (w 0: no card, or its arrow is off) */
    float     coach_alpha;     /* how far that card has faded in, 0..1: its arrow fades with it */
    bool      spot_shift;      /* spot_box was found in the open panel: moved with it when it closes */
    bool      tip_shift;       /* the same for tip_box */
    bool      spot_free;       /* spot_box is the caller's own (ui_spotlight_at, ui_point_at), not a piece's */
    bool      spot_round;      /* ...and a point: lit with rings, not frames (ui_point_at). Four bools: no stray bytes */
    char      tip_text[UI_TIP_CHARS];   /* the tip's words, copied (a caller's text may be a local) */
} Ui;

/* Zeroes '*ui' and copies '*style' into it (NULL: ui_style_holo). The
 * pointer starts parked: one that happens to lie on a piece does not take
 * the focus as the interface appears. */
void ui_init(Ui *ui, const UiStyle *style);

/* Replaces the style with a copy of '*style'; the focus and the rest stay. */
void ui_set_style(Ui *ui, const UiStyle *style);

/* WHICH LAYER it is drawn in (render/layer.h). A style with in_scene draws
 * in the scene, bloomed with it. Otherwise the pieces go to the interface's
 * layer, over the finished picture: the working one (RENDER_LAYER_UI), or,
 * after ui_set_show(ui, true), the one made for a recording
 * (RENDER_LAYER_SHOW): a host that wants a show HUD keeps a second Ui for
 * it. ui_begin sets the renderer's layer and ui_end puts back the one it found. */
void ui_set_show(Ui *ui, bool show);

/* THE INTERFACE'S SIZE: every word, row, gap and panel width is drawn
 * 'scale' times its style's size (0.5 .. 2; the large HUD's style.large_scale
 * multiplies on top). Panels keep their anchors and margins, so a smaller
 * interface leaves more of the world in sight. Lasts until changed; a new Ui
 * has 1. Set it before both passes (the pointer's boxes follow it). */
void ui_set_scale(Ui *ui, float scale);

/* The size ui_set_scale set (1 for a new Ui). */
float ui_scale(const Ui *ui);

/* Says how the interface is to be laid out when no renderer is at hand (a
 * tick's pass): 'large' as RenderStyle.hud_large, 'reduce_flashing' as its
 * namesake. A pass with a renderer reads both from it instead. */
void ui_set_access(Ui *ui, bool large, bool reduce_flashing);

/* LIVE OR A READOUT (SHOWN BUT NOT LIVE above). 'enabled' false: from the
 * next pass on the pieces take no input (whatever ui_begin is handed),
 * none is hot, active or in focus, no focus mark is drawn, the acting
 * pieces are drawn as readouts and return false, and ui_wants_pointer and
 * ui_wants_keys are false. The focus is kept, unseen: true again shows it
 * where it was, and the pointer starts parked, so one that lies on a piece
 * does not take the focus from it. A new Ui is enabled. */
void ui_set_enabled(Ui *ui, bool enabled);

/* Whether the Ui is live (ui_set_enabled). */
bool ui_enabled(const Ui *ui);

/* Starts a pass (THE TICK AND THE FRAME above). 'r' NULL: nothing is drawn.
 * 'in' NULL: nothing is acted on, 'dt' is ignored, and nothing a tick's
 * pass goes by changes (hot, active, focus, the pointer, the clock).
 * Otherwise '*in' is this tick's input (copied) and 'dt' the tick's length
 * in seconds (the repeat of a held direction). 'r' is borrowed until
 * ui_end. */
void ui_begin(Ui *ui, Renderer *r, const UiInput *in, float dt);

/* Ends the pass: an open panel is closed; after a tick's pass the focus
 * wraps round if a direction ran off an end, and ui_wants_pointer is set. */
void ui_end(Ui *ui);

/* True when, in the last tick's pass, the pointer was over a panel or held
 * a piece: the host then does not also treat the click as one on the world. */
bool ui_wants_pointer(const Ui *ui);

/* True when, in the last tick's pass, a screen was open over the world
 * (ui/ui_screen.h) or a number's text field (ui/ui_number.h): the keys
 * were its own, and the host then does not also act on them. */
bool ui_wants_keys(const Ui *ui);

/* True once if back was pressed this tick, and takes it: whoever asks
 * next (a screen about to close itself) sees none. For a page with a level
 * of its own to leave first. False in a frame's pass. */
bool ui_take_back(Ui *ui);

/* The number an acting piece with this label is known by now: a hash of
 * the label and the salt in force, never 0. (For a test, or a host that
 * wants to know which piece has the focus: compare with ui->focus.) */
Uint32 ui_id(const Ui *ui, const char *label);

/* Mixes 'salt' into the id of every acting piece called from now on (until
 * changed; ui_begin sets 0): tells two pieces with the same label apart. */
void ui_set_salt(Ui *ui, Uint32 salt);

/* Puts the focus on the piece with this label (under the salt in force),
 * or on none with NULL: a panel that opens with a choice already made. */
void ui_set_focus(Ui *ui, const char *label);

/* ---- Layout ------------------------------------------------------------------- */

/* Opens a panel 'width' wide hanging from 'anchor', 'margin_x' in from the
 * side edges and 'margin_y' from the top or bottom (ui/hud.h: hud_place):
 * its top-left corner at a top-left anchor, its bottom edge on the margin
 * at a bottom one, centred at a centre one. It is kept inside the picture.
 * 'title' (may be NULL) is drawn as a heading with a rule under it. The
 * pieces called until ui_panel_end are its rows; a piece called with no
 * panel open does nothing. Panels do not nest. */
void ui_panel_begin(Ui *ui, HudAnchor anchor, float margin_x, float margin_y, float width, const char *title);

/* The same with the panel's top-left corner at 'top_left' (not moved when
 * its height is known, but still kept inside the picture). */
void ui_panel_begin_at(Ui *ui, Vec2 top_left, float width, const char *title);

/* A PANEL THE PERSON ARRANGES. Where it is and whether it is folded are the
 * caller's: a UiPanelPlace, zeroed for "where it hangs, open". A plain value
 * of four floats' size, kept in a world or a host's state (and saved with
 * its settings, if it likes: the numbers are logical units). */
typedef struct UiPanelPlace {
    float dx, dy;      /* how far the person moved the panel from its anchor, logical units */
    bool  folded;      /* only its title shows */
    bool  spare[3];    /* always false (no stray bytes) */
} UiPanelPlace;

/* ui_panel_begin, for a panel the person may MOVE and FOLD. Its title row
 * is a HANDLE: pressed and dragged, the panel follows the pointer (kept
 * inside the picture); at the title's right end a FOLD MARK (a minus; a
 * plus when folded) is an acting piece like a button: a click, or confirm
 * with the focus on it, folds the panel to its title or opens it again.
 * 'place' is read in both passes and written only in a tick's pass, on the
 * tick it changed (ui.h, "STATE THE DRAW MUST NOT WRITE"); a frame's pass
 * is handed a copy. True when the rows are shown: the caller puts its
 * pieces in only then, and calls ui_panel_end either way:
 *     if (ui_panel_begin_movable(ui, &place, HUD_TOP_LEFT, 28, 28, 420, "CONTROLS")) {
 *         ... pieces ...
 *     }
 *     ui_panel_end(ui);
 * 'title' must not be NULL or empty (the handle is its row, and the panel's
 * id is made from it); with none the panel is placed by 'place' but cannot
 * be moved or folded. Zero the place to put the panel back. */
bool ui_panel_begin_movable(Ui *ui, UiPanelPlace *place, HudAnchor anchor, float margin_x, float margin_y, float width,
                            const char *title);

/* Closes the panel: its background and edge take its rows' height (in this
 * same pass), and a panel hanging from the middle or the bottom is moved
 * to where that height puts it. Taller than its room, it is the room's
 * height and its rows scroll (PANELS THAT SCROLL above). */
void ui_panel_end(Ui *ui);

/* The next 'columns' pieces (1 .. UI_MAX_COLUMNS) share one row, side by
 * side in equal widths; the row is as tall as its tallest piece. */
void ui_row(Ui *ui, int columns);

/* Leaves 'height' units empty before the next row (scaled with the HUD). */
void ui_gap(Ui *ui, float height);

/* ---- Reading pieces ----------------------------------------------------------- */

/* 'text' as a heading (style.text_heading, style.heading). */
void ui_heading(Ui *ui, const char *text);

/* 'text' as a row of ordinary words. Too wide for the row, it is drawn
 * smaller so it fits (every piece's words are). */
void ui_label(Ui *ui, const char *text);

/* 'text' as a row of small words in the style's colour for 'role': a note
 * is UI_ROLE_DIM, a warning UI_ROLE_WARN. */
void ui_note(Ui *ui, const char *text, UiRole role);

/* A readout: 'label' on the left (dim), 'value' right-aligned (style.value). */
void ui_value(Ui *ui, const char *label, const char *value);

/* 'label' on the left and a bar on the right, 'share' (0..1, clamped) of
 * it filled; below 'low' the fill takes the warning colour (0: never). */
void ui_bar(Ui *ui, const char *label, float share, float low);

/* A key and what it does: 'key' in a small box, 'what' after it. What a
 * "keys line" used to say; several in a ui_row sit side by side. */
void ui_prompt(Ui *ui, const char *key, const char *what);

/* 'text' as ordinary words broken into as many lines as the panel's width
 * asks for (at spaces; a '\n' ends a line; a word wider than the panel is
 * broken after a dash or a slash in it when it has one, else where the
 * line is full): a help page's explanation. It takes whole rows, never a
 * column of a ui_row. Every line is shown, however many: a panel it makes
 * too tall scrolls (PANELS THAT SCROLL above). The lines are measured in
 * the face they are drawn in, so no word runs past the panel's edge. */
void ui_paragraph(Ui *ui, const char *text);

/* 'text' with no panel, at an anchor (words of the ordinary size, lined up
 * to suit the anchor as ui/hud.h's hud_text does), in the style's colour
 * for 'role': a one-line readout (UI_ROLE_TEXT), a mark that must be seen
 * (UI_ROLE_WARN). */
void ui_text_at(Ui *ui, HudAnchor anchor, float margin_x, float margin_y, const char *text, UiRole role);

/* A LABEL PINNED TO A POINT OF THE WORLD, outside any panel: a small mark
 * where 'point' is on the screen ('view': render/uiview.h, filled by the
 * renderer that drew the world; BORROWED), and beside it 'text' on a small
 * panel, with 'sub' (may be NULL) as a second, smaller line: a distance, a
 * state. The panel is kept inside the picture. When the point is behind
 * the camera or outside the picture, an arrow at the picture's edge points
 * the way to it, with the same words beside it (ui_set_pin_arrows(ui,
 * false): such a pin is not drawn at all).
 * PINS THAT CROWD: a pin's label is moved clear of the labels of the pins
 * called BEFORE it in the same pass and of the panels closed before it
 * (the first UI_MAX_TAKEN of them): an arrow's label slides along its edge,
 * a pin's in the picture up or down, with a thin line back to its mark.
 * The first pin called keeps its place, so call the one that matters most
 * first. On purpose, cheap: the marks and arrows themselves stay where the
 * world puts them (two arrows to nearly the same place lie on each other,
 * and a label may lie on ANOTHER pin's mark),
 * a panel opened AFTER a pin is not known to it (pins called before the
 * panels are drawn under them), and a label that finds no free place
 * within a few boxes either way stays where it was, overlapping. */
void ui_pin(Ui *ui, const UiView *view, DVec3 point, const char *text, const char *sub);

/* Whether a pin whose point is out of the picture is drawn as an arrow at
 * the edge (true, as a new Ui has it) or left out. Lasts until changed. */
void ui_set_pin_arrows(Ui *ui, bool arrows);

/* ---- Acting pieces ------------------------------------------------------------ */
/* Each returns true only in a pass that reads input (ui_begin with 'in')
 * of a Ui that is live (ui_set_enabled), and only on the tick the person
 * did the thing. A piece with a pointer reads the value through it in
 * every pass and writes it only on such a tick: never in a frame's pass
 * (STATE THE DRAW MUST NOT WRITE above). */

/* A button: true on the tick it is clicked (pressed and let go on it) or
 * confirmed with the focus on it. */
bool ui_button(Ui *ui, const char *label);

/* A switch: a click or confirm flips '*on'; left / right set it off / on.
 * True on the tick it changed. */
bool ui_toggle(Ui *ui, const char *label, bool *on);

/* A number on a track from 'min' to 'max': dragged by the pointer, turned
 * by the wheel while the pointer is on it, moved by left / right with the
 * focus on it (held: faster the longer); its NUMBER is scrubbed and typed
 * into (ui/ui_number.h). '*v' is kept on a multiple of 'step' from 'min'
 * (step 0 or less: any value, the keys move a twentieth of the range).
 * True on a tick it changed. */
bool ui_slider(Ui *ui, const char *label, float *v, float min, float max, float step);

/* A whole number with an arrow either side: a click on an arrow, left /
 * right or the wheel moves '*v' by one within 'min' .. 'max' (an arrow or
 * a direction held repeats, faster the longer); its NUMBER is scrubbed and
 * typed into (ui/ui_number.h); confirm adds one (Enter, the keyboard's,
 * opens the number's field instead). True on a tick it changed. */
bool ui_stepper(Ui *ui, const char *label, int *v, int min, int max);

/* 'count' rows, one an item (borrowed texts), the row '*selected' marked.
 * Each row is an acting piece of its own, so the directions walk through
 * them; a click or confirm chooses. True on the tick '*selected' changed.
 * (An enum: through an int, as ui_choice says. A Ui that is not live shows
 * the chosen row alone.) */
bool ui_list(Ui *ui, const char *const *items, int count, int *selected);

/* ONE OF A FEW, ON ONE ROW: 'label' on the left (NULL or "": none, the
 * choices take the whole row) and 'count' segments side by side, one an
 * item (borrowed texts), the segment '*selected' marked. One acting piece:
 * a click on a segment chooses it; with the focus on the row, left / right
 * (and adjust) move the choice one way or the other, stopping at the ends,
 * and confirm takes the next, round again. The segments share the row by
 * the width of their words, and when the row is too narrow for all of them
 * every item's words are drawn smaller by the same share, so a long list
 * still fits. True on the tick '*selected' changed.
 * AN ENUM is chosen through an int (a pointer to int may not point at an
 * enum), on the stack:
 *     int view = (int)set->view;   // an enum's value in an int the piece can point at
 *     if (ui_choice(ui, "VIEW", VIEWS, LAB_UI_VIEWS, &view)) set->view = (LabUiView)view;
 * with the items in the enum's order. */
bool ui_choice(Ui *ui, const char *label, const char *const *items, int count, int *selected);

/* ui_pin as an acting piece: the pin can be pointed at and clicked, or
 * reached by the focus and confirmed, like a button. True on the tick it
 * is chosen: a thing of the world picked from the HUD. Its id is made from
 * 'text' (two pins with the same words need a salt). The pointer over it
 * counts as over the interface (ui_wants_pointer). */
bool ui_pin_button(Ui *ui, const UiView *view, DVec3 point, const char *text, const char *sub);
