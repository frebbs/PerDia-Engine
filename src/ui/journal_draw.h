/* =============================================================================
 * ui/journal_draw.h: a journal's panel: tabs, a scrolling list and the
 * chosen entry's words
 *
 * Draws a Journal (systems/journal.h) as one panel:
 *
 *     +----------------------------------------------------------------+
 *     |   OBJECTIVES 1        STORY            PEOPLE 2                 |  tabs: the open one bright and
 *     |   ============                                                 |  underlined, unread counts after
 *     |  ------------------------------------------------------------  |
 *     |  > * FIND THE KEY        |  FIND THE KEY                       |  the list, newest first: * unread,
 *     |      TALK TO HEX         |  DAY 3                              |  done ones dim and struck through;
 *     |      -OPEN THE GATE-     |  THE KEY TO THE CELLAR IS SOMEWHERE |  the chosen one's title, its time
 *     |                       v  |  IN THE GARDEN.                     |  and its text, wrapped
 *     +----------------------------------------------------------------+
 *
 * TABS: the game says which tabs there are, each a name and the category
 * it shows (a JournalTab array, usually 'static const').
 *
 * THE READER'S PLACE: a JournalView (which tab, which entry, the first row
 * shown) is plain data the game keeps where it likes (its World, a screen
 * of its own); journal_view_move moves it with the controls and keeps it in
 * range, and journal_view_selected names the chosen entry, so the game can
 * mark it read (journal_mark_read) when it decides it was read. The view's
 * calls are pure: tests and the World's rules may use them.
 *
 * WORDS: drawn with the engine's vector font (render/font.h and
 * render/vecfont.h: every printable ASCII character, in two faces). Titles
 * use the style's title_face (the display face), cut by their measured
 * width; the entry's words use its text_face (the proportional reading face
 * by default), wrapped at spaces and at each '\n' by vecfont_wrap.
 *
 * The look is a JournalPanelStyle (journal_panel_style_default: cyan and
 * gold on dark glass, the engine's menus' look); a game changes the fields
 * it wants. Drawing only reads the Journal, the view and the style; nothing
 * is kept between frames, nothing allocated (the lists are small local
 * arrays). Used by labs/ (the JOURNAL lab).
 *
 * Example (from labs/game/lab_journal.c):
 *     static const JournalTab TABS[] = { { "OBJECTIVES", CAT_OBJECTIVES }, { "STORY", CAT_STORY }, { "PEOPLE", CAT_PEOPLE } };
 *     journal_view_move(&s->view, &s->journal, TABS, TAB_COUNT, across, down, journal_panel_rows(&style, PANEL_SIZE));
 *     const int chosen = journal_view_selected(&s->view, &s->journal, TABS, TAB_COUNT);
 *     journal_panel_draw(r, &s->journal, &s->view, TABS, TAB_COUNT, PANEL_CENTER, PANEL_SIZE, &style);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "render/renderer.h"
#include "render/vecfont.h"
#include "systems/journal.h"

/* The most tabs a panel draws (more are not drawn). */
enum { JOURNAL_PANEL_MAX_TABS = 8 };

/* One tab: its name on the panel (BORROWED: a string literal, or a string
 * that lives as long as the tab array) and the category it lists
 * (JOURNAL_ANY: every entry). */
typedef struct JournalTab {
    const char *name;
    int         category;
} JournalTab;

/* Where the reader is: the open tab, the chosen row of its list (0 = the
 * newest entry) and the first row shown. Zeroed: the first tab's newest
 * entry. */
typedef struct JournalView {
    int tab;
    int selected;
    int scroll;
} JournalView;

/* How the panel looks. Sizes are screen units (the 1920 x 1080 screen). */
typedef struct JournalPanelStyle {
    float tab_size;       /* the tabs' letters */
    float title_size;     /* the chosen entry's title */
    float text_size;      /* the list's rows and the entry's words */
    VecFontFace title_face;   /* the list's rows and the entry's title (VECFONT_DISPLAY) */
    VecFontFace text_face;    /* the entry's words (VECFONT_READING: proportional, for reading) */
    float padding;        /* inside the frame, and between the parts */
    float row_gap;        /* between two rows of the list, times text_size */
    float list_share;     /* the list's share of the width (0..1); the words get the rest */
    float line_width;     /* rules, underline, markers */
    float fill_alpha;     /* the panel's glass (neon_panel) */
    Color frame;          /* the panel's frame and the rules */
    Color tab_open, tab_shut;
    Color badge;          /* a tab's unread count */
    Color row, row_unread, row_done;
    Color marker;         /* the chosen row's ">" and the more-above/below marks */
    Color heading;        /* the chosen entry's title */
    Color text;           /* its words */
    Color stamp;          /* its time */
    const char *empty;    /* said by an empty tab (BORROWED, like a tab's name) */
    /* The words for a time stamp ("DAY 3", "T+ 12:40"), written into 'out'
     * ('size' bytes); NULL: no time is shown. The game's calendar. */
    void (*time_words)(double time, char *out, size_t size);
} JournalPanelStyle;

/* The engine's look: tabs 30 tall, the title 30, rows and words 22; 24 of
 * padding; rows 1.7 x the text apart; the list 40% of the width; lines 2
 * wide on 0.95 glass; a blue frame, the open tab cyan and the others grey
 * blue, gold unread counts and title, white unread rows, pale blue read
 * ones, dim done ones; titles in the display face, the words in the
 * reading face; "NOTHING YET" on an empty tab; no time shown. */
JournalPanelStyle journal_panel_style_default(void);

/* How many rows of the list fit in a panel 'size' big: what
 * journal_view_move keeps the chosen row within (at least 1). */
int journal_panel_rows(const JournalPanelStyle *style, Vec2 size);

/* Moves the view: 'across' tabs (-1 left, +1 right: wrapping round, the new
 * tab at its newest entry), then 'down' rows (+1 down: older; kept within
 * the list), and scrolls so the chosen row is among the 'rows' shown. With
 * 0 and 0 it only puts the view back in range (call it after entries were
 * added or dropped). */
void journal_view_move(JournalView *v, const Journal *j, const JournalTab *tabs, int tab_count, int across, int down,
                       int rows);

/* The index in 'j' (journal_entry) of the chosen entry, or -1 when the open
 * tab is empty. */
int journal_view_selected(const JournalView *v, const Journal *j, const JournalTab *tabs, int tab_count);

/* Draws the panel centred on 'center', 'size' big, in screen units: the
 * tabs, the open tab's list from the view's scroll down, and the chosen
 * entry. Only reads its arguments. */
void journal_panel_draw(Renderer *r, const Journal *j, const JournalView *v, const JournalTab *tabs, int tab_count,
                        Vec2 center, Vec2 size, const JournalPanelStyle *style);
