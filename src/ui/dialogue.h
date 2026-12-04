/* =============================================================================
 * ui/dialogue.h: a dialogue box over the scene: who speaks, what they say
 *                (typed out, page by page), and the choices to pick from
 *
 * systems/script.h parses a scene script and runs one scene; it knows
 * nothing of keys, screens or sounds. This module is the BOX that plays a
 * script for the player, in two halves:
 *
 *   rules (dialogue.c)       each tick: takes the player's "go on", up /
 *                            down and pointer (a DialogueInput the game
 *                            makes from its own keys), types the line out a
 *                            few characters at a time, splits a long line
 *                            into pages that fit the box (vecfont_wrap with
 *                            the box's width), plays a list of scenes one
 *                            after another, and pushes the GAME's events:
 *                            a line starts, a typing blip, the choice
 *                            moved, the choice made, and every script
 *                            "sound <event>" (the game's sound verb).
 *   drawing (dialogue_draw.c) the box: the speaker's name in the display
 *                            face and the speaker's colour, the page in the
 *                            reading face, the options with a marker on the
 *                            one picked, a blinking "go on" marker.
 *
 * THE RULES ARE PURE, as a World's are: no clock (dt comes in), no file, no
 * drawing, no malloc, so a test plays scenes headless and a World keeps a
 * Dialogue in its rules. Paging depends on the text's width (vecfont_wrap,
 * pure maths over the font's widths) and the box's size (the config), so the
 * rules and the drawing wrap the SAME way: dialogue_line_spans is the one
 * function both call.
 *
 * WHAT IS THE GAME'S. The engine knows no speaker, colour or event of a
 * game. A DialogueConfig (filled from dialogue_config_default, then changed
 * where the game wants) says the box's sizes and pace, its colours, a table
 * of the game's speakers (the name shown and its colour, by the script's
 * actor name), which of the game's events to push, and which of the game's
 * script verbs is its "sound". The config is BORROWED on each call (a
 * 'const DialogueConfig *'), never kept: a World's Dialogue stays plain data.
 *
 * KEYS. "Go on" while a page is still typing shows the whole page at once;
 * on a typed page it turns to the next page, or, after the last page, moves
 * the script on. Up and down move the marker over a choice's options (round
 * the ends); a pointer over an option (dialogue_option_at) puts it there.
 * With auto-advance on, a typed page also turns by itself after its reading
 * time. A choice never turns by itself.
 *
 * GOALS, WAITS AND THE GAME'S VERBS. The runner's commands of each update
 * stay in d->run.cmds[] (d->run.cmd_count of them) after dialogue_update,
 * for the game to carry out (a walk, a camera move); the sound verb is
 * already pushed as an event. A goal or an action the scene waits on is done
 * when the game says so (DialogueInput.done).
 *
 * Ownership: a Dialogue is plain data the game embeds (copying a World
 * copies the scene's progress: a checkpoint). The Script is NOT in it: it is
 * passed in on every call ('const Script *'), read only, because it is one
 * big table the game keeps once (a static). The speaker table and every
 * string in the config are borrowed for the call.
 *
 * A game's speaker names and colours are its own DialogueSpeaker table.
 *
 * Example (from labs/game/lab_dialogue.c):
 *     dialogue_reset(&s->dlg);
 *     dialogue_play(&s->dlg, &g_script, SCENES, 1);
 *     ...each tick, the controls made into a DialogueInput 'di':
 *     dialogue_update(&s->dlg, &g_script, &cfg, &di, t->dt, t->events);
 *     ...and to draw, after the scene behind it:
 *     dialogue_draw(&s->dlg, &g_script, &cfg, r, time);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/events.h"
#include "core/math.h"
#include "render/renderer.h"
#include "render/vecfont.h"
#include "systems/script.h"

/* Capacities (not tuning). A line wraps to at most DIALOGUE_MAX_SPANS lines
 * of the box (a longer one is cut: a game's test checks its lines fit); a
 * list of scenes played in a row holds at most DIALOGUE_MAX_SEQUENCE. */
enum { DIALOGUE_MAX_SPANS = 24, DIALOGUE_MAX_SEQUENCE = 8 };

/* One of the game's speakers: how the box shows a script's actor.
 * 'actor' is the script's name ("keeper"); a '*' at its end matches every
 * name that starts with the rest ("son_*": son_1, son_2...). 'shown' is the
 * name the box prints ("The Keeper"), or NULL for the script's own. */
typedef struct DialogueSpeaker {
    const char *actor;
    const char *shown;
    Color       color;
} DialogueSpeaker;

/* How the box looks, paces and speaks. dialogue_config_default() gives the
 * engine's values; a game changes the fields it wants (its own speakers and
 * events at least), often from its tuning. Sizes are in game units (the
 * 1920 x 1080 screen), times in seconds. */
typedef struct DialogueConfig {
    /* The layout: the box is centred across the screen, its bottom
     * 'box_bottom' above the screen's, its text area 'box_width' wide with
     * 'box_padding' round it, tall enough for the name row and 'lines'
     * lines (or every option of a longer choice). */
    float box_width;            /* the text area's width: lines wrap at it */
    float box_padding;
    float box_bottom;
    float text_size;            /* the reading face's cap height */
    float name_size;            /* the speaker's name, display face */
    int   lines;                /* lines a page (at least 1) */
    /* The pace. */
    float chars_per_second;     /* typing speed */
    int   blip_every;           /* a typing blip every this many characters (at least 1) */
    bool  auto_advance;         /* the player's setting: typed pages turn by themselves */
    float read_chars_per_second;/* auto-advance: a page stays chars / this seconds... */
    float read_min;             /* ...and never less than this */
    float marker_blink;         /* the "go on" marker's blinks a second */
    /* The look. */
    float line_width;           /* the markers' lines */
    float fill_alpha;           /* how opaque the box's dark glass is */
    Color box, name, text, option, option_picked, marker;   /* 'name': a speaker not in the table */
    const DialogueSpeaker *speakers;   /* the game's speakers (BORROWED), or NULL */
    int   speaker_count;
    /* The game's events (EVT_COUNT: none). Each event's value: the speaker
     * (line, blip) or the option (moved, made); x is the screen's middle. */
    EventType on_line;          /* a line, or a new page of it, starts */
    EventType on_blip;          /* typing: one every blip_every characters */
    EventType on_choice_moved;
    EventType on_choice_made;
    /* The game's "sound" verb (its place in the verb array given to
     * script_parse), whose first argument names one of the game's events
     * (event_type_from_name; a name that is no event is ignored), or -1. */
    int   sound_verb;
} DialogueConfig;

/* What the game's controls say this tick. A zeroed one with point = -1 is
 * "nothing pressed". */
typedef struct DialogueInput {
    bool go_on;    /* "go on" was pressed this tick (a press, not a hold) */
    int  move;     /* -1: the option above, 1: the one below, 0: stay */
    int  point;    /* the option under the pointer (dialogue_option_at), or -1 */
    bool done;     /* the goal or the action the scene waits on is done */
} DialogueInput;

/* The box's state: plain data, embedded in the game's World. The game only
 * READS the fields; the dialogue_* functions change them. */
typedef struct Dialogue {
    bool      active;        /* a scene is playing (the game's play may wait) */
    bool      auto_advance;  /* the World's own auto-advance (a demo), besides the config's: kept by reset */
    ScriptRun run;           /* the runner's state (systems/script.h) */
    int       flags[SCRIPT_MAX_NAMES];   /* the story's flags, by the script's flag numbers */

    int       sequence[DIALOGUE_MAX_SEQUENCE];   /* scene numbers to play in a row */
    int       sequence_count;
    int       sequence_next; /* the next one to start when the current ends */

    int       shown_pc;      /* the step whose line is showing (-1: none): a new step restarts the typing */
    int       page;          /* SAYING: which page of the line shows (0 = first) */
    float     reveal;        /* SAYING: characters of this page typed so far */
    int       blips;         /* SAYING: typing blips sent for this page */
    float     read_time;     /* SAYING: seconds the typed page has been fully shown (auto-advance) */
    int       cursor;        /* CHOOSING: the option the marker is on */
} Dialogue;

/* Where the box sits for what shows now (screen units): worked out by
 * dialogue_layout, read by the drawing and by dialogue_option_at. */
typedef struct DialogueLayout {
    Vec2  center, size;      /* the box, outer edge */
    Vec2  text;              /* the top-left of the text area (inside the padding) */
    float text_w;            /* the text area's width */
    float name_h;            /* the name row's height */
    float line_h;            /* one line of the reading face, top to top */
    float bottom;            /* the box's bottom edge */
    float indent;            /* an option's text starts this far right of text.x */
} DialogueLayout;

/* The engine's box: its sizes, pace and colours, no speakers, no events,
 * no sound verb. */
DialogueConfig dialogue_config_default(void);

/* Stops everything: no scene, every flag 0. Keeps 'auto_advance' (a setting). */
void dialogue_reset(Dialogue *d);

/* Plays the scenes named by 'ids' ("1.1", or a title, as script_find_scene
 * takes them), one after another, from the first. A name the script lacks
 * is skipped; at most DIALOGUE_MAX_SEQUENCE are kept. Flags are kept, so a
 * later scene reads what an earlier one set. Does nothing if 's' is NULL. */
void dialogue_play(Dialogue *d, const Script *s, const char *const *ids, int count);

/* One tick (dt seconds): reads 'in' (may be NULL: nothing pressed), moves
 * the scene on, and pushes the config's events to 'events' (may be NULL).
 * Returns d->active afterwards. Nothing happens if !d->active or 's' is
 * NULL. The runner's commands of this tick are left in d->run.cmds[]. */
bool dialogue_update(Dialogue *d, const Script *s, const DialogueConfig *cfg, const DialogueInput *in,
                     float dt, EventQueue *events);

/* True while the box shows something (a line or a choice). */
bool dialogue_showing(const Dialogue *d);

/* The current line (SAYING), wrapped to the box: writes at most 'max' spans
 * (pointing into script_run_text) and returns how many the line needs, as
 * vecfont_wrap does. 0 when not SAYING. */
int dialogue_line_spans(const Dialogue *d, const Script *s, const DialogueConfig *cfg, VecFontSpan *out, int max);

/* How many pages the current line takes (cfg->lines a page); 0 when not SAYING. */
int dialogue_page_count(const Dialogue *d, const Script *s, const DialogueConfig *cfg);

/* How many characters the current page has (what 'reveal' types up to),
 * the spaces where its lines broke included. */
int dialogue_page_chars(const Dialogue *d, const Script *s, const DialogueConfig *cfg);

/* True when pages turn by themselves: the Dialogue's own 'auto_advance',
 * or the config's. */
bool dialogue_auto_on(const Dialogue *d, const DialogueConfig *cfg);

/* Seconds a typed page of 'chars' characters stays before auto-advance
 * turns it: chars / read_chars_per_second, at least read_min. */
float dialogue_read_seconds(const DialogueConfig *cfg, int chars);

/* The speaker's name as the box shows it, for an actor number: the table's
 * 'shown', else the script's own name; "" for -1. The string is borrowed
 * (from the table or the Script). */
const char *dialogue_speaker_name(const Script *s, const DialogueConfig *cfg, int actor);

/* The speaker's colour: the table's, else cfg->name. */
Color dialogue_speaker_color(const Script *s, const DialogueConfig *cfg, int actor);

/* The box's place for what shows now (a choice with more options than
 * cfg->lines makes it taller). Pure: no drawing. */
DialogueLayout dialogue_layout(const Dialogue *d, const DialogueConfig *cfg);

/* The option whose row holds screen point 'p' while choosing, or -1 (not
 * choosing, or outside every row). For a pointer or a click. */
int dialogue_option_at(const Dialogue *d, const DialogueConfig *cfg, Vec2 p);

/* Draws the box (screen coordinates) when a line or a choice shows; nothing
 * otherwise. Only READS the Dialogue: a frame may be drawn any number of
 * times between two ticks. 'time' (seconds) only blinks the marker. */
void dialogue_draw(const Dialogue *d, const Script *s, const DialogueConfig *cfg, Renderer *r, float time);
