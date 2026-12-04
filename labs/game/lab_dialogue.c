/* =============================================================================
 * game/lab_dialogue.c: the DIALOGUE lab: the dialogue box over a scene
 *
 * What it shows: ui/dialogue.h. A small scene, written in the script format
 * (systems/script.h) as a C string in lab_dialogue.c, is played in the real
 * dialogue box at the bottom of the screen, over a simple scene of the two
 * speakers: the keeper (gold) and the pilot (cyan), each with a name and a
 * colour from the lab's own speaker table. The lines type out; a long one
 * pages by the font's wrap; a choice sets a flag and the scene branches on
 * it; a "sound" verb at the end of each lap is pushed as the lab's event;
 * then the scene goes back to its label at the top, so it loops for ever.
 * Above the box: the page being shown and the lap.
 *
 * Controls: FIRE (Space, a click) shows the rest of a page at once, then
 * turns the page or picks the option; up / down (W / S, the arrows, the
 * wheel) move the marker; the pointer over an option puts the marker there.
 *
 * The Script itself is about 150 KB of parsed, read-only data: it lives in
 * a static in lab_dialogue.c (parsed again from the same text at each
 * start, so it is the same bytes every time), not in this state. The state
 * holds the Dialogue (plain data) and the lab's own fields.
 *
 * The scene is the C string LAB_SCENE below, in the format of
 * docs/script_format.md, with one verb of the lab's own: "sound <event>",
 * which the box pushes as the lab's event of that name (lab_boom). The
 * box's look, pace, speakers and events are the lab's DialogueConfig
 * (lab_config): the engine's defaults with the lab's speaker table and
 * events put in, as a game does.
 *
 * The parsed Script lives in 'g_script', a static: parsed in start from
 * the same constant text every time, then only read.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/dialogue.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"

typedef struct LabDialogue {
    Dialogue dlg;       /* the box and the scene it plays (ui/dialogue.h) */
    int   held_y;       /* last tick's up / down (-1, 0, 1): a held key moves the marker once */
    float wheel;        /* wheel notches not yet turned into a marker move */
    int   presses;      /* FIRE presses while a line showed (the tests read them) */
    int   choices;      /* options picked */
    int   sounds;       /* the script's sounds pushed */
    int   max_page;     /* the furthest page seen of any line (0 = the first) */
    float flash;        /* 1 just after a sound, fading to 0 */
    bool  parsed;       /* the built-in script parsed (always, unless it was broken) */
} LabDialogue;

/* Parses the lab's script (once per start) and starts its scene in the box. */
static void lab_dialogue_start(LabDialogue *s, Uint64 seed);

/* One tick: the controls become a DialogueInput and the box moves on. */
static void lab_dialogue_update(LabDialogue *s, const LabTick *t);

/* The two speakers, the page and lap above the box, and the box. */
static void lab_dialogue_draw(const LabDialogue *s, Renderer *r, float alpha, float time);

/* Presses FIRE now and then (often while a page still types: a skip), and
 * picks the options in turn (the first on even laps, the second on odd ones). */
static void lab_dialogue_bot(const LabDialogue *s, Input *in, Uint64 tick);

/* The scene: two speakers, a long line that pages, a choice, a branch, a
 * sound, and a loop back to the top. */
static const char LAB_SCENE[] =
    "scene lab\n"
    "label top\n"
    "say keeper \"Welcome to the dialogue lab. Press FIRE while a line types to show all of it; "
    "press it again to go on.\"\n"
    "say pilot \"This line is long, so the box pages it. The font's wrap measures every word against the "
    "width of the box, and the box shows three of its lines at a time. Whatever does not fit waits on the "
    "next page, and the marker at the bottom right blinks when a page has been typed out. One more press "
    "turns the page; after the last page, the script goes on to its next step.\"\n"
    "choose pilot\n"
    "  opt \"Tell me about the speakers.\"   set speakers\n"
    "  opt \"Show me the other branch.\"\n"
    "if speakers\n"
    "  say keeper \"Each speaker has a name and a colour of the game's own: a table it hands the box.\"\n"
    "else\n"
    "  say keeper \"No flag was set by that answer, so the else branch plays instead.\"\n"
    "endif\n"
    "add laps\n"
    "sound lab_boom\n"
    "say pilot \"And round again: the scene goes back to its label.\"\n"
    "set speakers 0\n"
    "goto top\n"
    "end\n";

/* The lab's one verb: its order is the enum's. */
enum { VERB_SOUND, VERB_COUNT };
static const ScriptVerb VERBS[VERB_COUNT] = {
    [VERB_SOUND] = { "sound", "event", false },   /* sound <event>: the box pushes that event */
};

/* The parsed scene: big, read-only after start (see the top of the file). */
static Script g_script;
static const char *const SCENES[] = { "lab" };

/* The lab's speakers: the script's names, the names shown, their colours. */
static const DialogueSpeaker SPEAKERS[] = {
    { "keeper", "The Keeper", { 1.0f, 0.8f, 0.3f, 1.0f } },
    { "pilot",  "Pilot Vega", { 0.3f, 0.9f, 1.0f, 1.0f } },
};
enum { SPEAKER_COUNT = sizeof SPEAKERS / sizeof SPEAKERS[0] };

/* The lab's numbers: screen units and seconds. */
static const float FIGURE_Y    = 440.0f;    /* the speakers' middle */
static const float KEEPER_X    = 640.0f;
static const float PILOT_X     = 1280.0f;
static const float FIGURE_SIZE = 90.0f;
static const float FLOOR_Y     = 560.0f;
static const float INFO_Y      = 640.0f;    /* the page and lap, above the box */
static const float INFO_SIZE   = 20.0f;
static const float HINT_Y      = 130.0f;
static const float LINE_WIDTH  = 3.0f;
static const float FLASH_TIME  = 0.5f;      /* seconds a sound's flash lasts */
static const float BOB_SPEED   = 6.0f;      /* the speaker's bob, radians a second */
static const float BOB_HEIGHT  = 8.0f;
static const Color DIM         = { 0.45f, 0.55f, 0.7f, 1.0f };

/* The box as the lab wants it: the engine's, with the lab's speakers and events. */
static DialogueConfig lab_config(void)
{
    DialogueConfig c = dialogue_config_default();
    c.speakers = SPEAKERS;
    c.speaker_count = SPEAKER_COUNT;
    c.on_blip = EVT_LAB_PING;          /* a soft tick as the letters type */
    c.on_choice_made = EVT_LAB_PING;
    c.sound_verb = VERB_SOUND;         /* "sound lab_boom" becomes EVT_LAB_BOOM */
    return c;
}

/* A flag's value by name (0 if the script has no such flag). */
static int flag(const LabDialogue *s, const char *name)
{
    const int f = script_find_name(&g_script, SCRIPT_TABLE_FLAG, name);
    return f < 0 ? 0 : s->dlg.flags[f];
}

static void lab_dialogue_start(LabDialogue *s, Uint64 seed)
{
    (void)seed;   /* the scene has no randomness */
    ScriptError err;
    s->parsed = script_parse(&g_script, LAB_SCENE, VERBS, VERB_COUNT, &err);
    if (!s->parsed) SDL_Log("lab dialogue: %s", err.message);   /* only a broken LAB_SCENE: the tests catch it */
    dialogue_reset(&s->dlg);
    dialogue_play(&s->dlg, &g_script, SCENES, 1);
}

/* Up / down and the wheel, as one move a press (-1, 0, 1). */
static int read_move(LabDialogue *s, const Input *in)
{
    const float axis = in->move_y != 0.0f ? in->move_y : in->axis[AXIS_LOOK_Y];
    const int y = axis < -0.5f ? -1 : (axis > 0.5f ? 1 : 0);
    int move = (y != 0 && y != s->held_y) ? y : 0;
    s->held_y = y;
    s->wheel += in->wheel;
    if (s->wheel >= 1.0f) { move = -1; s->wheel = 0.0f; }   /* wheel up: the option above */
    if (s->wheel <= -1.0f) { move = 1; s->wheel = 0.0f; }
    return move;
}

static void lab_dialogue_update(LabDialogue *s, const LabTick *t)
{
    const Input *in = t->in;
    const DialogueConfig cfg = lab_config();
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);

    DialogueInput di;
    di.go_on = input_pressed(in, ACTION_FIRE);
    di.move = read_move(s, in);
    di.point = in->mouse_moved ? dialogue_option_at(&s->dlg, &cfg, vec2(in->mouse_x, in->mouse_y)) : -1;
    di.done = true;   /* the scene waits on nothing of the lab's */
    if (di.go_on && s->dlg.run.state == SCRIPT_STATE_SAYING) s->presses++;
    if (di.go_on && s->dlg.run.state == SCRIPT_STATE_CHOOSING) s->choices++;

    dialogue_update(&s->dlg, &g_script, &cfg, &di, t->dt, t->events);
    for (int i = 0; i < s->dlg.run.cmd_count; i++) {
        if (s->dlg.run.cmds[i].verb == VERB_SOUND) { s->sounds++; s->flash = 1.0f; }
    }
    s->max_page = SDL_max(s->max_page, s->dlg.page);
    /* The scene loops by its own goto; were it to end, it starts again. */
    if (!s->dlg.active) dialogue_play(&s->dlg, &g_script, SCENES, 1);
}

/* One speaker: a shape in its colour, brighter and bobbing while it speaks. */
static void draw_figure(Renderer *r, Vec2 at, int sides, Color c, bool speaking, float time)
{
    const float bob = speaking ? SDL_sinf(time * BOB_SPEED) * BOB_HEIGHT : 0.0f;
    const Vec2 p = vec2(at.x, at.y + bob);
    const Color body = color_scale(c, speaking ? 1.3f : 0.45f);
    neon_ngon(r, p, FIGURE_SIZE, sides, time * 0.3f, LINE_WIDTH, body);
    neon_ngon(r, p, FIGURE_SIZE * 0.45f, sides, -time * 0.5f, LINE_WIDTH * 0.7f, color_scale(body, 0.6f));
}

/* The scene behind the box: the floor, the two speakers, the hint. */
static void draw_scene(const LabDialogue *s, Renderer *r, float time)
{
    const int speaker = s->dlg.run.speaker;
    const char *who = script_name(&g_script, SCRIPT_TABLE_ACTOR, speaker);
    const Color floor = color_scale(DIM, 0.6f + 0.8f * s->flash);
    neon_line(r, vec2(KEEPER_X - 260.0f, FLOOR_Y), vec2(PILOT_X + 260.0f, FLOOR_Y), LINE_WIDTH, floor);
    draw_figure(r, vec2(KEEPER_X, FIGURE_Y), 6, SPEAKERS[0].color, SDL_strcmp(who, "keeper") == 0, time);
    draw_figure(r, vec2(PILOT_X, FIGURE_Y), 3, SPEAKERS[1].color, SDL_strcmp(who, "pilot") == 0, time);
    font_draw_text(r, "FIRE: SKIP TYPING / NEXT PAGE / PICK    UP DOWN, WHEEL OR POINTER: CHOOSE",
                   vec2(960.0f, HINT_Y), INFO_SIZE, FONT_ALIGN_CENTER, DIM);
}

/* Above the box: the page being shown of how many, and the lap. */
static void draw_info(const LabDialogue *s, Renderer *r)
{
    const DialogueConfig cfg = lab_config();
    char text[96];
    const int pages = dialogue_page_count(&s->dlg, &g_script, &cfg);
    if (pages > 0) {
        (void)snprintf(text, sizeof text, "PAGE %d OF %d    LAP %d", s->dlg.page + 1, pages, flag(s, "laps") + 1);
    } else {
        (void)snprintf(text, sizeof text, "CHOOSING    LAP %d", flag(s, "laps") + 1);
    }
    font_draw_text(r, text, vec2(960.0f, INFO_Y), INFO_SIZE, FONT_ALIGN_CENTER, DIM);
    if (!s->parsed) font_draw_text(r, "THE SCRIPT DID NOT PARSE", vec2(960.0f, 300.0f), 30.0f, FONT_ALIGN_CENTER, DIM);
}

static void lab_dialogue_draw(const LabDialogue *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks but by 'time' */
    const DialogueConfig cfg = lab_config();
    draw_scene(s, r, time);
    draw_info(s, r);
    dialogue_draw(&s->dlg, &g_script, &cfg, r, time);
}

static void lab_dialogue_bot(const LabDialogue *s, Input *in, Uint64 tick)
{
    const bool tap = (tick % 40) < 2;   /* a short press every two thirds of a second */
    switch (s->dlg.run.state) {
    case SCRIPT_STATE_SAYING:
        in->down[ACTION_FIRE] = tap;
        break;
    case SCRIPT_STATE_CHOOSING: {
        const int want = flag(s, "laps") % 2 == 0 ? 0 : 1;
        if (s->dlg.cursor != want) in->axis[AXIS_MOVE_Y] = (tick % 12) < 2 ? (want > s->dlg.cursor ? 1.0f : -1.0f) : 0.0f;
        else in->down[ACTION_FIRE] = tap;
        break;
    }
    default:
        break;
    }
}

/* The DIALOGUE lab: its scene parses, and the bot types, skips, pages the
 * long line, picks both options on alternate laps and goes round the loop. */
static void lab_dialogue_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("dialogue"), 1, LAB_TEST_TICKS * 4);
    const LabDialogue *s = LAB_AS(LabDialogue, &run.state);
    CHECK(s->parsed && s->dlg.active);
    CHECK(s->presses >= 10 && s->choices >= 2 && s->sounds >= 2);
    CHECK(s->max_page >= 1);   /* the long line took a second page */
    CHECK(run.events_dropped == 0 && run.events_seen > s->sounds);   /* typing blips and the sounds */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(dialogue, LabDialogue, "DIALOGUE", "A DIALOGUE BOX: TYPING - PAGES - SPEAKERS - A CHOICE - A BRANCH", "ui", lab_dialogue_check);
