/* =============================================================================
 * game/lab_wants_back.h: the WANTS BACK lab: "back" closes a screen the
 * World draws inside play (states/play_back.h, the GAME_WANTS_BACK hook)
 *
 * What it shows: FIRE opens a panel drawn by the World itself (as a game's
 * journal, map or inventory would be). While it is open the labs' World
 * answers the engine's GAME_WANTS_BACK question (game/world.c,
 * world_wants_back) with this lab's answer, so Backspace or pad B reach the
 * lab and shut the panel instead of pausing. ALT switches whether Esc and
 * Start go to the lab too (GAME_BACK_AND_MENU_TO_WORLD) or still pause
 * (GAME_BACK_TO_WORLD, the usual choice). The lab counts the BACK and MENU
 * presses it received, and shows for each key what the play screen does
 * with it now (play_takes_back). With the panel shut the answer is
 * GAME_BACK_PAUSES: every one of those keys pauses, and the lab never sees
 * them.
 *
 * The state's rules: fixed size, no pointer, zeroed before start
 * (game/lab.c).
 *
 * The rules are a few presses: FIRE opens the panel, BACK shuts it, MENU is
 * counted, ALT switches whether MENU comes here too. The lab never decides
 * who gets a press: the engine's play screen does, from the answer the
 * labs' World passes on (lab_wants_back_answer, game/world.c). A press the
 * play screen keeps for itself (a pause) simply never reaches this update.
 *
 * In the tests and the demo the World ticks without the play screen, so
 * every press arrives: the lab ignores BACK and MENU while its panel is
 * shut, as it would never get them in play.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "states/play_back.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"
#include "game/lab_wants_back.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/neon.h"

/* The lab's four functions (see game/lab.h): static, called through the table LAB_DEFINE registers. */
/* Starts the lab: the panel shut, Esc pausing, the counters at 0. */
static void lab_wants_back_start(LabWantsBack *s, Uint64 seed);

/* One tick: FIRE opens the panel, BACK shuts it, MENU is counted, ALT
 * switches 'menu_too' (while the panel is shut). */
static void lab_wants_back_update(LabWantsBack *s, const LabTick *t);

/* The panel (when open), the counters, and what each key does now. */
static void lab_wants_back_draw(const LabWantsBack *s, Renderer *r, float alpha, float time);

/* Opens the panel, shuts it with BACK; now and then switches ALT and
 * sends MENU while the panel is open. */
static void lab_wants_back_bot(const LabWantsBack *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float FLASH_TIME  = 0.4f;     /* seconds a press's flash lasts */
static const float PANEL_X     = 960.0f;   /* the panel's middle */
static const float PANEL_Y     = 470.0f;
static const float PANEL_W     = 980.0f;
static const float PANEL_H     = 420.0f;
static const float TITLE_SIZE  = 40.0f;
static const float TEXT_SIZE   = 26.0f;
static const float ROWS_Y      = 760.0f;   /* the first row of "what each key does now" */
static const float ROW_STEP    = 46.0f;
static const float HELP_Y      = 960.0f;
static const float HELP_SIZE   = 24.0f;

/* Colours: art direction, so they stay in code. */
static const Color PANEL      = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color SHUT       = { 0.25f, 0.35f, 0.5f, 1.0f };
static const Color TO_WORLD   = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color PAUSES     = { 1.0f, 0.55f, 0.2f, 1.0f };
static const Color TEXT       = { 0.85f, 0.9f, 1.0f, 1.0f };
static const Color HELP       = { 0.55f, 0.7f, 0.85f, 1.0f };

static void lab_wants_back_start(LabWantsBack *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->panel_open = false;
    s->menu_too = false;
}

static void lab_wants_back_update(LabWantsBack *s, const LabTick *t)
{
    const Input *in = t->in;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    if (!s->panel_open) {
        if (input_pressed(in, ACTION_ALT)) {
            s->menu_too = !s->menu_too;
            lab_emit(t, EVT_LAB_PING, s->menu_too ? 1 : 0, PANEL_X);
        }
        if (input_pressed(in, ACTION_FIRE)) {
            s->panel_open = true;
            s->opens++;
            s->flash = 1.0f;
            lab_emit(t, EVT_LAB_PING, 2, PANEL_X);
        }
        return;   /* BACK and MENU with the panel shut: in play they paused, and never got here */
    }
    if (s->menu_too && input_pressed(in, ACTION_MENU)) {
        s->menus++;
        s->flash = 1.0f;
        lab_emit(t, EVT_LAB_PING, 3, PANEL_X);
    }
    if (input_pressed(in, ACTION_BACK)) {   /* Backspace, pad B (and Esc, which presses BACK too) */
        s->panel_open = false;
        s->backs++;
        s->flash = 1.0f;
        lab_emit(t, EVT_LAB_PING, 4, PANEL_X);
    }
}

GameBack lab_wants_back_answer(const LabWantsBack *s)
{
    if (!s->panel_open) return GAME_BACK_PAUSES;
    return s->menu_too ? GAME_BACK_AND_MENU_TO_WORLD : GAME_BACK_TO_WORLD;
}

/* One row: a key's name, and what the play screen does with it now. Esc
 * presses MENU and BACK together; Start presses MENU only, Backspace and
 * pad B press BACK only. */
static void draw_route(Renderer *r, const char *keys, bool menu, bool back, GameBack answer, float y)
{
    const bool pauses = play_takes_back(answer, menu, back);
    font_draw_text(r, keys, vec2(PANEL_X - 40.0f, y), TEXT_SIZE, FONT_ALIGN_RIGHT, TEXT);
    font_draw_text(r, pauses ? "PAUSES THE GAME" : "GOES TO THE WORLD", vec2(PANEL_X + 40.0f, y), TEXT_SIZE,
                   FONT_ALIGN_LEFT, pauses ? PAUSES : TO_WORLD);
}

static void lab_wants_back_draw(const LabWantsBack *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks */
    (void)time;
    const Vec2 at = vec2(PANEL_X, PANEL_Y);
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    if (s->panel_open) {
        neon_panel(r, at, vec2(PANEL_W, PANEL_H), color_scale(PANEL, 1.0f + s->flash), 0.6f);
        font_draw_text(r, "A PANEL THE WORLD DRAWS", vec2(PANEL_X, PANEL_Y - 150.0f), TITLE_SIZE, FONT_ALIGN_CENTER, PANEL);
        font_draw_text(r, "A JOURNAL OR A MAP WOULD BE HERE", vec2(PANEL_X, PANEL_Y - 70.0f), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
        font_draw_text(r, "BACKSPACE OR PAD B: SHUT IT", vec2(PANEL_X, PANEL_Y + 10.0f), TEXT_SIZE, FONT_ALIGN_CENTER, TO_WORLD);
        font_draw_text(r, s->menu_too ? "ESC OR START: COUNTED HERE" : "ESC OR START: STILL PAUSE",
                       vec2(PANEL_X, PANEL_Y + 60.0f), TEXT_SIZE, FONT_ALIGN_CENTER, s->menu_too ? TO_WORLD : PAUSES);
    } else {
        neon_panel(r, at, vec2(PANEL_W * 0.5f, PANEL_H * 0.4f), SHUT, 0.2f);
        font_draw_text(r, "PANEL SHUT", vec2(PANEL_X, PANEL_Y - 40.0f), TITLE_SIZE, FONT_ALIGN_CENTER, SHUT);
        font_draw_text(r, "FIRE: OPEN IT", vec2(PANEL_X, PANEL_Y + 20.0f), TEXT_SIZE, FONT_ALIGN_CENTER, HELP);
    }
    snprintf(text, sizeof text, "OPENED %d   BACK RECEIVED %d   MENU RECEIVED %d", s->opens, s->backs, s->menus);
    font_draw_text(r, text, vec2(PANEL_X, ROWS_Y - ROW_STEP * 1.5f), TEXT_SIZE, FONT_ALIGN_CENTER, color_scale(TEXT, 1.0f + s->flash));
    const GameBack answer = lab_wants_back_answer(s);
    draw_route(r, "BACKSPACE / PAD B", false, true, answer, ROWS_Y);
    draw_route(r, "ESC", true, true, answer, ROWS_Y + ROW_STEP);
    draw_route(r, "START", true, false, answer, ROWS_Y + ROW_STEP * 2.0f);
    font_draw_text(r, s->menu_too ? "ALT WITH THE PANEL SHUT: ESC AND START PAUSE AGAIN"
                                  : "ALT WITH THE PANEL SHUT: LET ESC AND START REACH THE PANEL TOO",
                   vec2(PANEL_X, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_wants_back_bot(const LabWantsBack *s, Input *in, Uint64 tick)
{
    const Uint64 t = tick % 300;   /* a round of five seconds */
    in->down[ACTION_FIRE] = t >= 20 && t < 23;                       /* open */
    in->down[ACTION_MENU] = s->menu_too && t >= 120 && t < 123;      /* counted only with ALT on */
    in->down[ACTION_BACK] = t >= 200 && t < 203;                     /* shut */
    in->down[ACTION_ALT]  = (tick % 600) >= 250 && (tick % 600) < 253;   /* every other round: switch */
}

/* The WANTS BACK lab: its answer follows its panel, BACK shuts it, MENU is
 * counted only once ALT lets it through; and the bot opens and shuts it. */
static void lab_wants_back_check(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    lab_world_start(&w, 10);
    world_open_lab(&w, lab_find("wants_back"));
    const LabWantsBack *s = LAB_AS(LabWantsBack, &w.lab_state);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_BACK);   /* shut: in play this paused; the lab ignores it */
    CHECK(!s->panel_open && s->backs == 0 && world_wants_back(&w) == GAME_BACK_PAUSES);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_FIRE);
    CHECK(s->panel_open && s->opens == 1 && world_wants_back(&w) == GAME_BACK_TO_WORLD);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_MENU);   /* Start: in play it paused; not counted */
    CHECK(s->panel_open && s->menus == 0);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_BACK);
    CHECK(!s->panel_open && s->backs == 1 && world_wants_back(&w) == GAME_BACK_PAUSES);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_ALT);    /* Esc and Start through too */
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_FIRE);
    CHECK(s->menu_too && world_wants_back(&w) == GAME_BACK_AND_MENU_TO_WORLD);
    CHECK(!play_takes_back(world_wants_back(&w), true, true));   /* Esc reaches the lab */
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_MENU);
    CHECK(s->panel_open && s->menus == 1);
    /* The bot: each round of five seconds opens and shuts the panel; ALT
     * switches at the end of the first round and of the third, so the
     * second sends MENU through (and the fourth does not). */
    static LabRun run;
    run_lab(&run, lab_find("wants_back"), 3, 600);
    const LabWantsBack *b = LAB_AS(LabWantsBack, &run.state);
    CHECK(b->opens == 2 && b->backs == 2 && !b->panel_open && b->menu_too && b->menus == 1);
    run_lab(&run, lab_find("wants_back"), 3, 1200);
    CHECK(b->opens == 4 && b->backs == 4 && b->menus == 2 && !b->menu_too);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(wants_back, LabWantsBack, "WANTS BACK", "BACKSPACE OR PAD B SHUTS A PANEL THE WORLD DRAWS", "controls", lab_wants_back_check);
