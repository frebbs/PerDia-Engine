/* =============================================================================
 * ui/ui_screen.h: a screen over the world: options, settings, help
 *
 * What a host or a game opens over its LIVE world when the person asks for
 * the options or the help: a centred panel with a title, TABS across the
 * top (one a page), the chosen page's contents, and a footer of key
 * prompts; behind it a backdrop or a veil that dims the world
 * (ui/ui_backdrop.h). It is built from the pieces of ui/ui.h and nothing
 * else, in the same two passes, and it is not one of the arcade screens of
 * states/: those are a game's whole front end, this is an overlay.
 *
 * DATA, NOT A TREE OF WIDGETS. Two small structs:
 *   UiScreen      the STATE the host keeps: open or not, which page, how
 *                 far it has faded in. No pointers: it can live in a world
 *                 that is saved, compared or replayed.
 *   UiScreenDesc  the DESCRIPTION handed in with every call: the title,
 *                 the pages, the footer's prompts, what lies behind. All
 *                 borrowed; usually a few 'static const' tables.
 * A PAGE is a function of the caller's, 'void page(Ui *ui, void *ctx)',
 * that calls ordinary pieces: ui_toggle, ui_slider, ui_stepper, ui_list,
 * ui_value, ui_prompt... on the caller's own variables (reached through
 * 'ctx'). So a host's settings are its own fields; the screen keeps none.
 * The screen's panel is open while the page runs: the page opens no panel
 * of its own. ui_help is a ready-made body for a help page.
 *
 * KEYS, PAD AND POINTER. The screen opens with the focus on its tabs:
 * left / right turn the pages there, down goes into the page, up comes
 * back. UiInput.tab (a pad's shoulders, Page Up / Page Down) turns the page
 * from anywhere. Back (Esc, pad B) shuts the screen; a page with a level of
 * its own to leave first calls ui_take_back before the screen sees it. A
 * click on a tab chooses it. Every word shown is the caller's: the engine
 * prints none of its own here.
 *
 * WHO GETS THE INPUT. While the screen is open the pointer and the keys
 * are its own. The host asks either ui_screen_is_open(&screen) before it
 * reads its own controls, or, after the tick's pass, ui_wants_pointer(ui)
 * and ui_wants_keys(ui) (ui/ui.h): both are true for as long as it is
 * open. The host also leaves out its HUD's ACTING pieces while it is open
 * (they would share the focus), and calls ui_screen AFTER its HUD in each
 * pass, so the screen is drawn over it.
 *
 * NOT DONE: a page taller than the picture does not scroll (the batch has
 * no clipping to cut rows off with); keep a page to what fits, or split it
 * in two.
 *
 * Ownership: the UiScreen is the host's (zeroed: shut, on its first page).
 * The description and everything it points at are BORROWED for the call,
 * and 'ctx' is handed to the page untouched. Nothing is allocated. This
 * header depends on no game.
 *
 * Example (from labs/game/lab_ui_screen.c):
 *     static const UiScreenPage PAGES[] = { { "OPTIONS", page_options }, { "LOOK", page_look }, { "HELP", page_help } };
 *     ...
 *     const UiBackdrop behind = lab_backdrop(s->backdrop);
 *     const UiScreenDesc desc = { .title = "SETTINGS", .pages = PAGES, .page_count = PAGE_COUNT, .prompts = FOOTER,
 *                                 .prompt_count = FOOTER_COUNT, .backdrop = &behind, .min_height = PAGE_HEIGHT };
 *     ui_screen(&s->screen, ui, &desc, s);
 *
 *     // A page: ordinary pieces on the host's own variables.
 *     static void page_options(Ui *ui, void *ctx)
 *     {
 *         LabUiScreen *s = ctx;   // 'void *' turns into any object pointer without a cast in C
 *         ui_toggle(ui, "ORBITS", &s->orbits);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "ui/ui_backdrop.h"
#include "ui/ui.h"

/* The most pages (tabs) a screen has, and how long it takes to appear and
 * to go when its description gives no time (seconds). */
enum { UI_SCREEN_MAX_PAGES = 8 };
#define UI_SCREEN_FADE 0.15f

/* A key and what it does: one prompt of a footer or of a help page. Both
 * texts are borrowed (string literals, usually). */
typedef struct UiKeyHelp {
    const char *key;
    const char *what;
} UiKeyHelp;

/* One page: the word on its tab, and the function that calls its pieces.
 * 'ui' is the pass in progress, with the screen's panel open; 'ctx' is
 * what the host handed ui_screen. The function is called in tick passes
 * and in frame passes alike, as every interface function is (ui/ui.h). */
typedef struct UiScreenPage {
    const char *title;
    void      (*pieces)(Ui *ui, void *ctx);   /* a pointer to a function: the page's own code, called by the screen */
} UiScreenPage;

/* What a screen is made of. Handed to ui_screen each call and only read;
 * a number left at 0 takes the engine's (given beside each). */
typedef struct UiScreenDesc {
    const char         *title;          /* over the tabs (NULL: none) */
    const UiScreenPage *pages;          /* an array of 'page_count' (at most UI_SCREEN_MAX_PAGES are used) */
    int                 page_count;
    const UiKeyHelp    *prompts;        /* the footer: 'prompt_count' keys in one row (NULL: no footer; at most UI_MAX_COLUMNS) */
    int                 prompt_count;
    const UiBackdrop     *backdrop;       /* what lies behind (ui/ui_backdrop.h); NULL: nothing, the world as it is */
    float               width;          /* the panel's width, logical units (0: 860) */
    float               top;            /* from the picture's top edge to the panel (0: 130) */
    float               min_height;     /* the least height of the page's part, so the footer keeps its place (0: none) */
    float               fade;           /* seconds to appear and to go (0: UI_SCREEN_FADE) */
} UiScreenDesc;

/* The screen's state. Zeroed: shut. Read its fields; change them through
 * the functions (or set 'page' directly). */
typedef struct UiScreen {
    int   page;       /* the page shown: an index into the description's pages */
    float shown;      /* 0 (not there) .. 1 (fully there): the fade */
    float clock;      /* seconds of ticks it has been handed: its backdrop's time */
    bool  open;       /* it is open (false while it fades out) */
    bool  fresh;      /* opened, and not yet through a tick's pass */
    bool  spare[2];   /* always false: no hidden padding */
} UiScreen;

/* Opens the screen on 'page' (below 0: the page it was last on). The
 * focus goes to its tabs at the next tick's pass. Opening an open screen
 * only changes the page. */
void ui_screen_open(UiScreen *s, int page);

/* Shuts it: it fades out and takes no more input. */
void ui_screen_close(UiScreen *s);

/* True from ui_screen_open until it is shut (by ui_screen_close or by
 * back): the input is the screen's. */
bool ui_screen_is_open(const UiScreen *s);

/* The screen, in the pass in progress (between ui_begin and ui_end, after
 * the host's own HUD, with no panel open): in a tick's pass it moves its
 * fade and clock, acts on the input and may shut itself (back); in a
 * frame's pass it draws its backdrop and its panel. Call it in every pass
 * whether it is open or not: shut, it does nothing and returns false. True
 * while anything of it is shown (open, or still fading out). 'ctx' goes to
 * the page's function. */
bool ui_screen(UiScreen *s, Ui *ui, const UiScreenDesc *d, void *ctx);

/* A help page's body, for a page function to call: the 'count' prompts of
 * 'keys' laid out 'columns' to a row (1 .. UI_MAX_COLUMNS), then 'text'
 * (may be NULL) as a wrapped paragraph (ui_paragraph). Works in any open
 * panel, not only a screen's. */
void ui_help(Ui *ui, const UiKeyHelp *keys, int count, int columns, const char *text);
