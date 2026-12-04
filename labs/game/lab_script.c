/* =============================================================================
 * game/lab_script.c: the SCRIPT lab: a scene of dialogue played from text
 *
 * What it shows: systems/script.h. A small scene, written in the script
 * format as a C string in lab_script.c, is parsed once and played: a guide
 * says lines, offers a choice that sets a flag, branches on the flag, uses
 * the lab's own verbs (a beep, a glow of a colour) and a goal (press ALT),
 * counts its laps in a second flag, and goes back to its label at the top,
 * so it loops for ever. On the left the scene as plain text (the line and
 * who says it, or the options with a cursor); on the right the script's
 * source with an arrow at the step being played; under them the flags and
 * the last commands the runner handed to the lab. (A dialogue box with
 * typing and paging is a separate feature, built on the same runner.)
 *
 * Controls: FIRE (Space, a click) turns the page or picks the option;
 * up / down (W / S, the arrows, the wheel, or the pointer over an option)
 * move the cursor; ALT (Shift, a right click) does the goal when the scene
 * waits for it.
 *
 * The Script itself is about 150 KB of parsed, read-only data: it lives in
 * a static in lab_script.c (parsed again from the same text at each start,
 * so it is the same bytes every time), not in this state. The state holds
 * only the run, the flags and the lab's own fields: plain data.
 *
 * The scene is the C string LAB_SCRIPT below, in the format of
 * docs/script_format.md, with three verbs of the lab's own (VERBS): the
 * engine's runner owns the control flow (say, choose, if, goto, goal...)
 * and hands each use of a verb back here as a ScriptCmd, which
 * carry_out() turns into what the lab does.
 *
 * The parsed Script lives in 'g_script', a static: parsed in start from
 * the same constant text every time, then only read. The state (LabScript)
 * holds the run and the flags, as a game's World would.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "systems/script.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "systems/lineparse.h"

enum { LAB_SCRIPT_LOG = 5 };   /* how many of the last commands the lab shows */

typedef struct LabScript {
    ScriptRun run;                       /* the scene being played (systems/script.h) */
    int   flags[SCRIPT_MAX_NAMES];       /* the scene's flags, owned here, handed to each update */
    ScriptCmd log[LAB_SCRIPT_LOG];       /* the last commands, newest at [0] */
    int   log_count;
    int   cursor;                        /* the option the cursor is on */
    int   held_y;                        /* last tick's up / down (-1, 0, 1): a held key moves the cursor once */
    float wheel;                         /* wheel notches not yet turned into a cursor move */
    int   glow;                          /* the colour the 'glow' verb set (an index into the lab's colours) */
    float flash;                         /* 1 just after a beep, fading to 0 */
    int   lines_said;                    /* how many lines were paged past (the tests read them) */
    int   choices_made;
    int   goals_done;
    int   beeps;
    bool  parsed;                        /* the built-in script parsed (always, unless it was broken) */
} LabScript;

/* Parses the lab's script (once per start) and starts its scene. */
static void lab_script_start(LabScript *s, Uint64 seed);

/* One tick: the controls become a ScriptInput, the runner moves on, and
 * the commands it hands out are carried out (a beep is an event). */
static void lab_script_update(LabScript *s, const LabTick *t);

/* The scene as text on the left, the source on the right, flags and log below. */
static void lab_script_draw(const LabScript *s, Renderer *r, float alpha, float time);

/* Pages on, picks the options in turn (the first on even laps, the second
 * on odd ones) and presses ALT for the goal. */
static void lab_script_bot(const LabScript *s, Input *in, Uint64 tick);

/* The scene. One step a line; the guide's lines avoid commas and
 * apostrophes, which the vector font does not draw. */
static const char LAB_SCRIPT[] =
    "# The lab's scene: a guide, a choice and a loop.\n"
    "scene lab\n"
    "label top\n"
    "add laps\n"
    "glow cyan\n"
    "say guide \"Welcome to the script lab. FIRE turns the page.\"\n"
    "choose\n"
    "  opt \"Tell me about flags.\"     set asked\n"
    "  opt \"Just show me a branch.\"\n"
    "if asked\n"
    "  say guide \"A flag is a number the game keeps: you set it.\"\n"
    "else\n"
    "  say guide \"No flag was set: so the else branch plays.\"\n"
    "endif\n"
    "beep\n"
    "glow pink\n"
    "wait 0.5\n"
    "if laps >= 2\n"
    "  say guide \"The laps flag counts: this is lap 2 or more.\"\n"
    "endif\n"
    "goal press_alt\n"
    "glow gold\n"
    "say \"Goal done. Back to the label at the top.\"\n"
    "set asked 0\n"
    "goto top\n"
    "end\n";

/* The lab's verbs: their order is the enum's, so a command's 'verb' is one of these. */
enum { VERB_BEEP, VERB_GLOW, VERB_PRESS_ALT, VERB_COUNT };
static const ScriptVerb VERBS[VERB_COUNT] = {
    [VERB_BEEP] = { "beep", "", false },            /* beep: a sound (an event) and a flash */
    [VERB_GLOW] = { "glow", "color", false },       /* glow <color>: the frame's colour */
    [VERB_PRESS_ALT] = { "press_alt", "", true },   /* goal press_alt: the player presses ALT */
};

/* The parsed scene: big, read-only after start (see the top of the file). */
static Script g_script;

/* The lab's numbers: screen units. */
static const float LEFT_X      = 90.0f;     /* the scene's text, left edge */
static const float LEFT_W      = 760.0f;    /* and its width */
static const float RIGHT_X     = 920.0f;    /* the source listing, left edge */
static const float TOP_Y       = 140.0f;    /* both panels' headings */
static const float HEAD_SIZE   = 22.0f;
static const float SAY_SIZE    = 28.0f;
static const float LINE_STEP   = 44.0f;     /* from one line of the scene to the next */
static const float SRC_SIZE    = 15.0f;
static const float SRC_STEP    = 25.0f;
static const float LOG_Y       = 836.0f;    /* the flags and the commands, top */
static const float LOG_SIZE    = 18.0f;
static const float LOG_STEP    = 26.0f;
static const float FLASH_TIME  = 0.4f;      /* seconds a beep's flash lasts */
static const float LINE_WIDTH  = 2.5f;
static const float FRAME_H     = 460.0f;    /* the scene's frame, tall */

/* Colours: art direction, so they stay in code. The glow verb names one of
 * GLOW_NAMES; its colour is the same place in GLOWS. */
static const char *const GLOW_NAMES[] = { "cyan", "pink", "gold" };
static const Color GLOWS[] = { { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.35f, 0.85f, 1.0f }, { 1.0f, 0.85f, 0.3f, 1.0f } };
enum { GLOW_COUNT = sizeof GLOWS / sizeof GLOWS[0] };
static const Color TEXT    = { 0.9f, 0.95f, 1.0f, 1.0f };
static const Color DIM     = { 0.45f, 0.55f, 0.7f, 1.0f };
static const Color CURRENT = { 1.0f, 0.95f, 0.5f, 1.0f };

static void lab_script_start(LabScript *s, Uint64 seed)
{
    (void)seed;   /* the scene has no randomness */
    ScriptError err;
    s->parsed = script_parse(&g_script, LAB_SCRIPT, VERBS, VERB_COUNT, &err);
    if (!s->parsed) SDL_Log("lab script: %s", err.message);   /* only a broken LAB_SCRIPT: the tests catch it */
    script_run_start(&s->run, &g_script, script_find_scene(&g_script, "lab"));
}

/* Keeps a command in the log, newest first. */
static void log_cmd(LabScript *s, const ScriptCmd *c)
{
    for (int i = LAB_SCRIPT_LOG - 1; i > 0; i--) s->log[i] = s->log[i - 1];
    s->log[0] = *c;   /* a struct of ints: copied whole, no padding */
    if (s->log_count < LAB_SCRIPT_LOG) s->log_count++;
}

/* Does what one command asks: the lab's side of the verbs. */
static void carry_out(LabScript *s, const ScriptCmd *c, const LabTick *t)
{
    log_cmd(s, c);
    if (c->verb == VERB_BEEP) {
        s->beeps++;
        s->flash = 1.0f;
        lab_emit(t, EVT_LAB_PING, s->beeps, LEFT_X + LEFT_W * 0.5f);
    } else if (c->verb == VERB_GLOW) {
        const int k = lineparse_key(script_arg_name(&g_script, c, 0), GLOW_NAMES, GLOW_COUNT);
        if (k >= 0) s->glow = k;
    }
}

/* The screen row of option 'i'. */
static float option_y(int i)
{
    return TOP_Y + 2.0f * LINE_STEP + (float)i * LINE_STEP;
}

/* Up / down, the wheel and the pointer move the cursor over the options. */
static void move_cursor(LabScript *s, const Input *in)
{
    const float axis = in->move_y != 0.0f ? in->move_y : in->axis[AXIS_LOOK_Y];
    const int y = axis < -0.5f ? -1 : (axis > 0.5f ? 1 : 0);
    if (y != 0 && y != s->held_y) s->cursor += y;
    s->held_y = y;
    s->wheel += in->wheel;
    while (s->wheel >= 1.0f) { s->cursor--; s->wheel -= 1.0f; }   /* wheel up: the option above */
    while (s->wheel <= -1.0f) { s->cursor++; s->wheel += 1.0f; }
    const int n = s->run.option_count;
    if (in->mouse_moved && in->mouse_x >= LEFT_X && in->mouse_x <= LEFT_X + LEFT_W) {
        for (int i = 0; i < n; i++) {
            const float top = option_y(i) - LINE_STEP * 0.25f;
            if (in->mouse_y >= top && in->mouse_y < top + LINE_STEP) s->cursor = i;
        }
    }
    if (n > 0) s->cursor = ((s->cursor % n) + n) % n;   /* round the ends; % can be negative in C */
}

static void lab_script_update(LabScript *s, const LabTick *t)
{
    const Input *in = t->in;
    ScriptRun *run = &s->run;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    if (run->state == SCRIPT_STATE_CHOOSING) move_cursor(s, in);

    /* The controls, as what the runner understands. */
    const bool fire = input_pressed(in, ACTION_FIRE);
    const ScriptInput si = {
        .advance = fire,
        .choice = (fire && run->state == SCRIPT_STATE_CHOOSING) ? s->cursor : -1,
        .done = input_pressed(in, ACTION_ALT) && run->state == SCRIPT_STATE_GOAL,
    };
    if (si.advance && run->state == SCRIPT_STATE_SAYING) s->lines_said++;
    if (si.choice >= 0) s->choices_made++;
    if (si.done) s->goals_done++;

    const ScriptState before = run->state;
    script_run_update(run, &g_script, s->flags, SCRIPT_MAX_NAMES, &si, t->dt);
    for (int i = 0; i < run->cmd_count; i++) carry_out(s, &run->cmds[i], t);
    if (run->state == SCRIPT_STATE_CHOOSING && before != SCRIPT_STATE_CHOOSING) s->cursor = 0;
    /* The scene loops by its own goto; were it to end, it starts again. */
    if (script_run_finished(run) || run->state == SCRIPT_STATE_IDLE) {
        script_run_start(run, &g_script, script_find_scene(&g_script, "lab"));
    }
}

/* Draws 'text' from (x, y) cut at spaces into lines of at most 'width'
 * units. Returns the y under the last line. */
static float draw_wrapped(Renderer *r, const char *text, float x, float y, float size, float width, Color c)
{
    char line[96];
    size_t n = 0;
    const char *word = text;
    while (*word != '\0') {
        const char *end = word;
        while (*end != '\0' && *end != ' ') end++;
        const size_t len = (size_t)(end - word);
        /* The line so far plus a space and this word: does it fit? */
        char trial[96];
        (void)snprintf(trial, sizeof trial, "%.*s%s%.*s", (int)n, line, n > 0 ? " " : "", (int)len, word);
        if (n > 0 && font_text_width(trial, size) > width) {
            font_draw_text(r, line, vec2(x, y), size, FONT_ALIGN_LEFT, c);
            y += size * 1.5f;
            (void)snprintf(line, sizeof line, "%.*s", (int)len, word);
        } else {
            SDL_strlcpy(line, trial, sizeof line);
        }
        n = SDL_strlen(line);
        word = (*end == ' ') ? end + 1 : end;
    }
    if (n > 0) font_draw_text(r, line, vec2(x, y), size, FONT_ALIGN_LEFT, c);
    return y + size * 1.5f;
}

/* The scene on the left: what is said, or the options, and what it waits for. */
static void draw_scene(const LabScript *s, Renderer *r)
{
    const ScriptRun *run = &s->run;
    const Color glow = GLOWS[s->glow];
    font_draw_text(r, "THE SCENE", vec2(LEFT_X, TOP_Y), HEAD_SIZE, FONT_ALIGN_LEFT, DIM);
    const float frame_y = TOP_Y + LINE_STEP * 0.8f;
    const Vec2 frame[4] = { vec2(LEFT_X - 24.0f, frame_y), vec2(LEFT_X + LEFT_W + 24.0f, frame_y),
                            vec2(LEFT_X + LEFT_W + 24.0f, frame_y + FRAME_H), vec2(LEFT_X - 24.0f, frame_y + FRAME_H) };
    neon_poly(r, frame, 4, vec2(0.0f, 0.0f), LINE_WIDTH, color_scale(glow, 0.7f + 0.8f * s->flash));
    const char *speaker = script_run_speaker(run, &g_script);
    const float y = TOP_Y + LINE_STEP * 1.2f;
    const char *hint = "";
    char text[64];
    switch (run->state) {
    case SCRIPT_STATE_SAYING:
        font_draw_text(r, speaker[0] != '\0' ? speaker : "(NARRATION)", vec2(LEFT_X, y), HEAD_SIZE, FONT_ALIGN_LEFT, glow);
        (void)draw_wrapped(r, script_run_text(run, &g_script), LEFT_X, y + LINE_STEP, SAY_SIZE, LEFT_W, TEXT);
        hint = "FIRE: NEXT LINE";
        break;
    case SCRIPT_STATE_CHOOSING:
        font_draw_text(r, speaker[0] != '\0' ? speaker : "YOU CHOOSE", vec2(LEFT_X, y), HEAD_SIZE, FONT_ALIGN_LEFT, glow);
        for (int i = 0; i < run->option_count; i++) {
            const bool on = i == s->cursor;
            font_draw_text(r, on ? ">" : "", vec2(LEFT_X, option_y(i)), SAY_SIZE, FONT_ALIGN_LEFT, CURRENT);
            font_draw_text(r, script_run_option(run, &g_script, i), vec2(LEFT_X + SAY_SIZE * 1.5f, option_y(i)), SAY_SIZE,
                           FONT_ALIGN_LEFT, on ? CURRENT : DIM);
        }
        hint = "UP / DOWN: CHOOSE   FIRE: PICK";
        break;
    case SCRIPT_STATE_WAITING:
        (void)snprintf(text, sizeof text, "WAIT %.1f S", (double)run->wait_left);
        font_draw_text(r, text, vec2(LEFT_X, y), HEAD_SIZE, FONT_ALIGN_LEFT, DIM);
        break;
    case SCRIPT_STATE_GOAL:
        font_draw_text(r, "GOAL: PRESS ALT", vec2(LEFT_X, y + LINE_STEP), SAY_SIZE, FONT_ALIGN_LEFT, glow);
        hint = "THE SCENE WAITS FOR THE PLAYER";
        break;
    default:
        break;
    }
    font_draw_text(r, hint, vec2(LEFT_X, frame_y + FRAME_H - LINE_STEP), HEAD_SIZE * 0.8f, FONT_ALIGN_LEFT, DIM);
}

/* The source on the right: every line of LAB_SCRIPT, an arrow at the step being played. */
static void draw_source(const LabScript *s, Renderer *r)
{
    font_draw_text(r, "THE SCRIPT", vec2(RIGHT_X, TOP_Y), HEAD_SIZE, FONT_ALIGN_LEFT, DIM);
    const char *at = LAB_SCRIPT;
    for (int line = 1; *at != '\0'; line++) {
        const char *end = SDL_strchr(at, '\n');
        const int len = end != NULL ? (int)(end - at) : (int)SDL_strlen(at);
        char text[96];
        (void)snprintf(text, sizeof text, "%.*s", len, at);
        const float y = TOP_Y + SRC_STEP * 1.6f + (float)(line - 1) * SRC_STEP;
        const bool current = line == s->run.line;
        if (current) font_draw_text(r, ">", vec2(RIGHT_X, y), SRC_SIZE, FONT_ALIGN_LEFT, CURRENT);
        font_draw_text(r, text, vec2(RIGHT_X + SRC_SIZE * 1.5f, y), SRC_SIZE, FONT_ALIGN_LEFT,
                       current ? CURRENT : (text[0] == '#' ? color_scale(DIM, 0.7f) : DIM));
        at = end != NULL ? end + 1 : at + len;
    }
}

/* Under them: the flags, by name, and the last commands with their arguments. */
static void draw_state(const LabScript *s, Renderer *r)
{
    char text[96];
    font_draw_text(r, "FLAGS", vec2(LEFT_X, LOG_Y), LOG_SIZE, FONT_ALIGN_LEFT, DIM);
    for (int i = 0; i < g_script.tables[SCRIPT_TABLE_FLAG].count; i++) {
        (void)snprintf(text, sizeof text, "%s: %d", script_name(&g_script, SCRIPT_TABLE_FLAG, i), s->flags[i]);
        font_draw_text(r, text, vec2(LEFT_X, LOG_Y + (float)(i + 1) * LOG_STEP), LOG_SIZE, FONT_ALIGN_LEFT, TEXT);
    }
    font_draw_text(r, "COMMANDS HANDED TO THE LAB", vec2(LEFT_X + 360.0f, LOG_Y), LOG_SIZE, FONT_ALIGN_LEFT, DIM);
    for (int i = 0; i < s->log_count; i++) {
        const ScriptCmd *c = &s->log[i];
        const char *word = c->verb >= 0 && c->verb < VERB_COUNT ? VERBS[c->verb].word : "checkpoint";
        (void)snprintf(text, sizeof text, "LINE %d: %s %s", c->line, word, script_arg_name(&g_script, c, 0));
        font_draw_text(r, text, vec2(LEFT_X + 360.0f, LOG_Y + (float)(i + 1) * LOG_STEP), LOG_SIZE, FONT_ALIGN_LEFT,
                       i == 0 ? TEXT : DIM);
    }
    if (!s->parsed) font_draw_text(r, "THE SCRIPT DID NOT PARSE", vec2(LEFT_X, TOP_Y + 200.0f), SAY_SIZE, FONT_ALIGN_LEFT, CURRENT);
}

static void lab_script_draw(const LabScript *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks: text */
    (void)time;
    draw_scene(s, r);
    draw_source(s, r);
    draw_state(s, r);
}

static void lab_script_bot(const LabScript *s, Input *in, Uint64 tick)
{
    const bool tap = (tick % 30) < 2;   /* a short press every half second */
    switch (s->run.state) {
    case SCRIPT_STATE_SAYING:
        in->down[ACTION_FIRE] = tap;
        break;
    case SCRIPT_STATE_CHOOSING: {
        const int laps = s->flags[SDL_max(0, script_find_name(&g_script, SCRIPT_TABLE_FLAG, "laps"))];
        const int want = laps % 2 == 0 ? 0 : 1;
        if (s->cursor != want) in->axis[AXIS_MOVE_Y] = (tick % 12) < 2 ? (want > s->cursor ? 1.0f : -1.0f) : 0.0f;
        else in->down[ACTION_FIRE] = tap;
        break;
    }
    case SCRIPT_STATE_GOAL:
        in->down[ACTION_ALT] = tap;
        break;
    default:
        break;
    }
}

/* The SCRIPT lab: its scene parses, and the bot pages, chooses both
 * options on alternate laps, does the goal and goes round the loop. */
static void lab_script_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("script"), 1, LAB_TEST_TICKS);
    const LabScript *s = LAB_AS(LabScript, &run.state);
    CHECK(s->parsed);
    CHECK(s->lines_said >= 4 && s->choices_made >= 2 && s->goals_done >= 1);
    CHECK(s->beeps >= 2 && run.events_seen == s->beeps);   /* one ping a beep */
    CHECK(s->flags[0] >= 3);   /* 'laps', the first flag the scene names: three laps or more */
    CHECK(s->run.state != SCRIPT_STATE_IDLE && !script_run_finished(&s->run));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(script, LabScript, "SCRIPT", "A SCENE OF DIALOGUE FROM TEXT: LINES - A CHOICE - FLAGS - A BRANCH - A LOOP", "ui", lab_script_check);
