/* =============================================================================
 * game/lab_journal.c: the JOURNAL lab: a journal of entries, its panel, and
 * its text round trip (systems/journal.h, ui/journal_draw.h)
 *
 * What it shows: things happen on a timer (an objective given, a moon
 * scanned, a person met, an objective done), each adding or completing an
 * entry of a journal; the journal is drawn as a panel with three tabs
 * (OBJECTIVES, DISCOVERIES, PEOPLE), a list newest first with unread dots
 * and the chosen entry's words. After the scripted events, scans go on
 * until the journal is full, then the oldest entries are dropped.
 *
 * Controls: LEFT / RIGHT (or A / D) the tabs, UP / DOWN (W / S, the wheel)
 * the entries, FIRE marks the chosen entry read, ALT writes the journal to
 * text and reads it back into a second journal, and shows the two match
 * (with the first lines of the text). The bot browses, reads and saves.
 *
 * The state is fixed-size plain data (two Journals, about 46 KB) with no
 * pointer it owns, as every lab's.
 *
 * The rules: a timer runs a short script of events (each adds an entry, or
 * completes an objective; one adds a key already there, which changes
 * nothing), then random scans; the controls move the panel's view, FIRE
 * marks the chosen entry read and ALT does the save's round trip:
 * journal_encode into a text buffer, journal_decode into the second
 * journal, journal_equal to compare. The text buffer is a 'static' array
 * inside save_and_load, rewritten whole by every save: scratch, not state
 * (the state keeps only its length and a few lines to show).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "systems/journal.h"
#include "ui/journal_draw.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"

/* Lines of the saved text shown under the panel, and their room. */
enum { LAB_JOURNAL_PREVIEW_LINES = 3, LAB_JOURNAL_PREVIEW_MAX = 72 };

typedef struct LabJournal {
    Journal     journal;      /* the one the events write */
    Journal     copy;         /* read back from the text by ALT */
    JournalView view;         /* the reader's place in the panel */
    float       next_event;   /* seconds until the next event */
    int         step;         /* events so far (the script's, then the scans) */
    float       wheel;        /* wheel notches not yet turned into rows */
    int         repeats;      /* adds of a key already there (left unchanged) */
    int         reads;        /* entries FIRE marked read */
    int         saves;        /* ALT presses */
    bool        match;        /* the last read-back journal equals the journal */
    bool        fits;         /* the last text fitted its buffer */
    int         bytes;        /* the last text's length */
    float       flash;        /* 1 just after a save, fading to 0 */
    char        preview[LAB_JOURNAL_PREVIEW_LINES][LAB_JOURNAL_PREVIEW_MAX];   /* the first lines of the newest entry in the saved text */
} LabJournal;

/* Starts the lab: an empty journal that drops its oldest when full, the
 * first event a second away. */
static void lab_journal_start(LabJournal *s, Uint64 seed);

/* One tick: the timer's events, the controls (tabs, entries, read, save). */
static void lab_journal_update(LabJournal *s, const LabTick *t);

/* The panel, a line of counts and the last save under it. */
static void lab_journal_draw(const LabJournal *s, Renderer *r, float alpha, float time);

/* Walks the tabs and the entries, marks some read, saves now and then. */
static void lab_journal_bot(const LabJournal *s, Input *in, Uint64 tick);

/* The lab's numbers: seconds and screen units. */
static const float FIRST_EVENT  = 1.0f;      /* the first event after the start */
static const float EVENT_MIN    = 1.6f;      /* the time between two events: random in this range */
static const float EVENT_MAX    = 2.8f;
static const float FLASH_TIME   = 0.6f;      /* a save's flash */
static const Vec2  PANEL_CENTER = { 960.0f, 500.0f };
static const Vec2  PANEL_SIZE   = { 1560.0f, 600.0f };
static const float COUNTS_Y     = 830.0f;
static const float SAVE_Y       = 880.0f;
static const float PREVIEW_Y    = 925.0f;
static const float HELP_Y       = 1035.0f;
static const float LINE_SIZE    = 22.0f;
static const float PREVIEW_SIZE = 17.0f;
static const char *const PREFIX = "log";   /* the journal's lines in the text: log.0.key, ... */

static const Color DIM   = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color GOOD  = { 0.45f, 1.0f, 0.55f, 1.0f };
static const Color BAD   = { 1.0f, 0.35f, 0.3f, 1.0f };
static const Color LINES = { 0.45f, 0.55f, 0.7f, 1.0f };

/* The journal's categories and the panel's tabs. */
enum { CAT_OBJECTIVES, CAT_DISCOVERIES, CAT_PEOPLE };
static const JournalTab TABS[] = { { "OBJECTIVES", CAT_OBJECTIVES }, { "DISCOVERIES", CAT_DISCOVERIES }, { "PEOPLE", CAT_PEOPLE } };
enum { TAB_COUNT = sizeof TABS / sizeof TABS[0] };   /* bytes of the table / bytes of one tab */

/* One scripted event: an entry added, or (complete) an objective done. */
typedef struct LabEvent {
    bool        complete;
    int         category;
    const char *key, *title, *text;
} LabEvent;

static const LabEvent SCRIPT[] = {
    { false, CAT_OBJECTIVES, "obj-beacon", "REACH THE BEACON", "The beacon on the ridge still sends. Go and see who lit it." },
    { false, CAT_DISCOVERIES, "scan-io", "IO", "A moon of fire: sulphur plains and volcanoes that never sleep." },
    { false, CAT_PEOPLE, "met-hex", "HEX", "A tall man in a grey coat. He knows the way to the ridge\nand will not say how." },
    { false, CAT_OBJECTIVES, "obj-key", "FIND THE CELLAR KEY", "The key to the cellar is somewhere in the garden." },
    { true, CAT_OBJECTIVES, "obj-beacon", NULL, NULL },
    { false, CAT_DISCOVERIES, "scan-europa", "EUROPA", "Ice over a hidden sea. The scan finds salt in the cracks." },
    { false, CAT_PEOPLE, "met-ada", "ADA", "The keeper of the beacon. She lit it to call for help." },
    { false, CAT_PEOPLE, "met-hex", "HEX AGAIN", "Met twice: the journal keeps the first entry as it was." },
    { true, CAT_OBJECTIVES, "obj-key", NULL, NULL },
    { false, CAT_OBJECTIVES, "obj-help", "BRING HELP TO ADA", "The station on Ganymede has a doctor. Fly there and back." },
};
enum { SCRIPT_COUNT = sizeof SCRIPT / sizeof SCRIPT[0] };

/* The scans after the script: a kind picked at random, numbered. */
static const char *const SCAN_KINDS[] = { "ROCK", "COMET", "ICE MOON", "GAS GIANT", "WRECK" };
enum { SCAN_KIND_COUNT = sizeof SCAN_KINDS / sizeof SCAN_KINDS[0] };

/* The panel's look: the engine's, with the lab's clock for the time stamps. */
static void time_words(double time, char *out, size_t size)
{
    const int seconds = (int)time;
    snprintf(out, size, "T+ %d:%02d", seconds / 60, seconds % 60);
}

static JournalPanelStyle panel_style(void)
{
    JournalPanelStyle st = journal_panel_style_default();
    st.time_words = time_words;
    return st;
}

static void lab_journal_start(LabJournal *s, Uint64 seed)
{
    (void)seed;   /* the randomness comes from t->rng, seeded from it */
    journal_init(&s->journal, JOURNAL_FULL_DROP_OLDEST);
    journal_init(&s->copy, JOURNAL_FULL_DROP_OLDEST);
    s->next_event = FIRST_EVENT;
}

/* The next event: the script's, then a random scan. */
static void happen(LabJournal *s, const LabTick *t)
{
    const double now = (double)(t->time + t->dt);
    if (s->step < SCRIPT_COUNT) {
        const LabEvent *e = &SCRIPT[s->step];
        if (e->complete) {
            journal_complete(&s->journal, e->key, now);
        } else if (journal_add(&s->journal, e->category, e->key, e->title, e->text, now) == JOURNAL_KNOWN) {
            s->repeats++;
        }
    } else {
        char key[24], title[32], text[96];
        const int n = s->step - SCRIPT_COUNT + 1;
        const char *kind = SCAN_KINDS[rng_range(t->rng, 0, SCAN_KIND_COUNT)];
        snprintf(key, sizeof key, "scan-%d", n);
        snprintf(title, sizeof title, "%s %d", kind, n);
        /* Two draws from one generator, each into a local first: C does not
         * say in which order a call's arguments are worked out, so drawing
         * inside the argument list could give GCC and Clang different
         * numbers from one seed. Statements run in the order written. */
        const int across = rng_range(t->rng, 2, 900);
        const float away = rng_float_range(t->rng, 0.4f, 30.0f);
        snprintf(text, sizeof text, "A %s %d km across. Seen at %.1f AU from the sun.", kind, across, (double)away);
        journal_add(&s->journal, CAT_DISCOVERIES, key, title, text, now);
    }
    s->step++;
    lab_emit(t, EVT_LAB_PING, s->step, PANEL_CENTER.x);
}

/* Copies line 'line' (ending at '\n' or '\0') into 'out'; returns the
 * start of the next line. */
static const char *copy_line(const char *line, char *out, size_t size)
{
    size_t n = 0;
    for (; *line != '\0' && *line != '\n'; line++) {
        if (n + 1 < size) out[n++] = *line;
    }
    out[n] = '\0';
    return *line == '\n' ? line + 1 : line;
}

/* ALT: the journal out to text and back into the copy; compared. */
static void save_and_load(LabJournal *s, const LabTick *t)
{
    static char text[48 * 1024];   /* a full journal of long entries needs about 30 KB */
    size_t used = 0;
    text[0] = '\0';
    s->fits = journal_encode(&s->journal, PREFIX, text, sizeof text, &used);
    journal_decode(&s->copy, PREFIX, s->fits ? text : "", JOURNAL_FULL_DROP_OLDEST);
    s->match = s->fits && journal_equal(&s->journal, &s->copy);
    s->bytes = (int)used;
    s->saves++;
    s->flash = 1.0f;
    /* The newest entry's first lines, from its key on. */
    char from[32];
    snprintf(from, sizeof from, "%s.%d.key", PREFIX, s->journal.count - 1);
    const char *line = SDL_strstr(text, from);
    for (int i = 0; i < LAB_JOURNAL_PREVIEW_LINES; i++) {
        if (line != NULL && *line != '\0') {
            line = copy_line(line, s->preview[i], sizeof s->preview[i]);
        } else {
            SDL_memset(s->preview[i], 0, sizeof s->preview[i]);
        }
    }
    lab_emit(t, s->match ? EVT_LAB_PING : EVT_LAB_BOOM, s->bytes, PANEL_CENTER.x);
}

/* -1, 0 or +1 from two actions pressed this tick. */
static int pressed_way(const Input *in, Action minus, Action minus2, Action plus, Action plus2)
{
    return ((input_pressed(in, plus) || input_pressed(in, plus2)) ? 1 : 0) -
           ((input_pressed(in, minus) || input_pressed(in, minus2)) ? 1 : 0);
}

static void lab_journal_update(LabJournal *s, const LabTick *t)
{
    const Input *in = t->in;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    s->next_event -= t->dt;
    if (s->next_event <= 0.0f) {
        happen(s, t);
        s->next_event = rng_float_range(t->rng, EVENT_MIN, EVENT_MAX);
    }

    const int across = pressed_way(in, ACTION_LOOK_LEFT, ACTION_MOVE_LEFT, ACTION_LOOK_RIGHT, ACTION_MOVE_RIGHT);
    int down = pressed_way(in, ACTION_LOOK_UP, ACTION_MOVE_UP, ACTION_LOOK_DOWN, ACTION_MOVE_DOWN);
    s->wheel -= in->wheel;   /* the wheel up (positive) goes up the list, to newer entries */
    for (; s->wheel >= 1.0f; s->wheel -= 1.0f) down++;
    for (; s->wheel <= -1.0f; s->wheel += 1.0f) down--;
    const JournalPanelStyle st = panel_style();
    journal_view_move(&s->view, &s->journal, TABS, TAB_COUNT, across, down, journal_panel_rows(&st, PANEL_SIZE));
    if (across != 0 || down != 0) lab_emit(t, EVT_LAB_PING, s->view.tab, PANEL_CENTER.x);

    if (input_pressed(in, ACTION_FIRE)) {
        const int chosen = journal_view_selected(&s->view, &s->journal, TABS, TAB_COUNT);
        const JournalEntry *e = journal_entry(&s->journal, chosen);
        if (e != NULL && !e->read) {
            journal_mark_read(&s->journal, chosen);
            s->reads++;
        }
    }
    if (input_pressed(in, ACTION_ALT)) save_and_load(s, t);
}

/* The counts under the panel, the last save and its first lines. */
static void draw_under(const LabJournal *s, Renderer *r)
{
    char text[128];
    snprintf(text, sizeof text, "ENTRIES %d/%d   UNREAD %d   DROPPED %d   ADDED TWICE %d   READ BY FIRE %d",
             s->journal.count, JOURNAL_MAX_ENTRIES, journal_unread(&s->journal, JOURNAL_ANY), s->journal.dropped,
             s->repeats, s->reads);
    font_draw_text(r, text, vec2(PANEL_CENTER.x, COUNTS_Y), LINE_SIZE, FONT_ALIGN_CENTER, DIM);
    if (s->saves == 0) {
        font_draw_text(r, "ALT: SAVE TO TEXT AND READ IT BACK", vec2(PANEL_CENTER.x, SAVE_Y), LINE_SIZE,
                       FONT_ALIGN_CENTER, DIM);
    } else {
        snprintf(text, sizeof text, "SAVED %d BYTES   READ BACK %d ENTRIES   %s", s->bytes, s->copy.count,
                 !s->fits ? "DID NOT FIT" : (s->match ? "THEY MATCH" : "THEY DIFFER"));
        const Color c = s->match ? GOOD : BAD;
        font_draw_text(r, text, vec2(PANEL_CENTER.x, SAVE_Y), LINE_SIZE, FONT_ALIGN_CENTER,
                       color_scale(c, 1.0f + s->flash));
    }
    for (int i = 0; i < LAB_JOURNAL_PREVIEW_LINES; i++) {
        font_draw_text(r, s->preview[i], vec2(PANEL_CENTER.x, PREVIEW_Y + (float)i * PREVIEW_SIZE * 1.6f),
                       PREVIEW_SIZE, FONT_ALIGN_CENTER, LINES);
    }
}

static void lab_journal_draw(const LabJournal *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing slides: the panel shows the state as it is */
    (void)time;
    const JournalPanelStyle st = panel_style();
    journal_panel_draw(r, &s->journal, &s->view, TABS, TAB_COUNT, PANEL_CENTER, PANEL_SIZE, &st);
    draw_under(s, r);
    font_draw_text(r, "LEFT RIGHT: TABS   UP DOWN OR WHEEL: ENTRIES   FIRE: MARK READ   ALT: SAVE AND LOAD",
                   vec2(PANEL_CENTER.x, HELP_Y), LINE_SIZE * 0.85f, FONT_ALIGN_CENTER, DIM);
}

static void lab_journal_bot(const LabJournal *s, Input *in, Uint64 tick)
{
    (void)s;   /* it browses on a clock of its own */
    in->down[ACTION_LOOK_RIGHT] = (tick % 150) == 100;                       /* the next tab now and then */
    const bool older = (tick / 200) % 2 == 0;
    in->down[older ? ACTION_LOOK_DOWN : ACTION_LOOK_UP] = (tick % 25) == 0;   /* down the list, then up */
    in->down[ACTION_FIRE] = (tick % 40) == 20;                               /* reads the chosen entry */
    in->down[ACTION_ALT] = (tick % 240) == 200;                              /* saves and reads back */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(journal, LabJournal, "JOURNAL", "A LOGBOOK OF ENTRIES: TABS - UNREAD MARKS - SAVED TO TEXT AND READ BACK", "ui", NULL);
