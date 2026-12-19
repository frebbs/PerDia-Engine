/* =============================================================================
 * game/lab_story_frontend.c: the STORY FRONT END lab (ui/front_menu.h)
 *
 * What it shows: the title menu a story game would declare, and where each
 * choice leads. The real title is an engine screen (states/title.c), so
 * this lab holds a story's FrontMenu of its own (CONTINUE when there is a
 * save, NEW GAME, LOAD, CHAPTERS for a Debug build, then the engine's
 * HOW TO PLAY, SETTINGS and QUIT) and routes a choice through the same
 * pure front_route the title uses, with a story's flags (no launch screen,
 * no high scores, no demo). Instead of doing it, it says what the title
 * would do: "WOULD START PLAY: A NEW GAME", "WOULD START PLAY: THE WORLD
 * OPENS ITS LOAD SCREEN", "WOULD OPEN THE ENGINE SCREEN: SETTINGS"...
 * On the right, the arcade front end every game has without the hooks
 * (front_menu_default), each row with its route, for comparison.
 *
 * Controls: up / down (the arrows, W / S, the wheel or the pointer) move
 * the marker; FIRE (Space, a click) chooses; ALT (Shift, right click)
 * puts a save on the disk or takes it away, so CONTINUE comes and goes and
 * LOAD finds something or nothing. The labs program's own front end stays
 * the arcade one: it is not a story game.
 *
 * The state is plain data: the FrontMenu keeps its words in arrays inside
 * it, so nothing is owned or pointed at.
 *
 * The rules build a story's FrontMenu (build_menu: what a story game's
 * GAME_FRONT_MENU hook would put in it) and, on a choice, ask the story's
 * answer (story_answer: what its GAME_FRONT_CHOSEN hook would return,
 * filling its setup's 'opening') and then front_route, the engine's pure
 * routing, with a story's flags. The drawing turns the route into the words
 * of what the title would do. Nothing here starts play or opens a screen.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/front_menu.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"

typedef struct LabStoryFrontend {
    FrontMenu  menu;         /* the story's rows, rebuilt when the save comes or goes */
    int        cursor;       /* the row the marker is on */
    float      prev_y;       /* last tick's up / down push: a held key steps once */
    bool       has_save;     /* a save is on the disk (ALT): CONTINUE shows, LOAD finds one */
    int        last_action;  /* the last row chosen's action, -1 before any */
    FrontRoute route;        /* where it led (front_route) */
    int        opening;      /* what the story's setup asked the World to open (STORY_OPEN_*, the .c) */
    int        choices;      /* how many choices were made (the tests read it) */
    float      flash;        /* 1 just after a choice, fading to 0 */
} LabStoryFrontend;

/* Starts the lab: no save yet, the marker on NEW GAME, nothing chosen. */
static void lab_story_frontend_start(LabStoryFrontend *s, Uint64 seed);

/* One tick: up / down move, FIRE routes the row, ALT toggles the save. */
static void lab_story_frontend_update(LabStoryFrontend *s, const LabTick *t);

/* The story menu on the left with the last choice's route under it, the
 * arcade default on the right. */
static void lab_story_frontend_draw(const LabStoryFrontend *s, Renderer *r, float alpha, float time);

/* Walks the menu: a step down, a choice, now and then the save toggled. */
static void lab_story_frontend_bot(const LabStoryFrontend *s, Input *in, Uint64 tick);

/* The story's own actions (a game numbers its own from FRONT_ACTION_GAME). */
enum { STORY_NEW = FRONT_ACTION_GAME, STORY_CONTINUE, STORY_LOAD, STORY_CHAPTERS };

/* What the story's setup asks its World to open first: a field a story
 * game would add to its own GameSetup. Its load list and chapter list are
 * screens the World draws (ui/front_menu.h: a game supplies no states). */
enum { STORY_OPEN_NONE, STORY_OPEN_NEW, STORY_OPEN_LAST_SAVE, STORY_OPEN_LOAD_LIST, STORY_OPEN_CHAPTERS };

/* A story's switches: no launch screen, no high scores, no attract demo
 * (in a game: GAME_FRONT_NO_LAUNCH, _NO_SCORES, _NO_DEMO). */
static const FrontFlags STORY_FLAGS = { .no_launch = true, .no_scores = true, .no_demo = true };

/* The lab's numbers: screen units and seconds. */
static const char  SAVE_LABEL[] = "SCENE 1.3  12 MIN";   /* the CONTINUE row's words on the right */
static const float FLASH_TIME   = 0.5f;     /* seconds a choice's flash lasts */
static const float MENU_X       = 560.0f;   /* the story menu's middle */
static const float MENU_WIDTH   = 760.0f;   /* its rows: words on the left, values on the right */
static const float ARCADE_X     = 1420.0f;  /* the arcade default's middle */
static const float ARCADE_WIDTH = 700.0f;
static const float HEAD_Y       = 150.0f;   /* the two columns' headings */
static const float HEAD_SIZE    = 30.0f;
static const float ROWS_Y       = 230.0f;   /* the first row's top */
static const float ROW_HEIGHT   = 62.0f;
static const float ROW_SIZE     = 30.0f;
static const float ARCADE_SIZE  = 24.0f;
static const float RESULT_Y     = 790.0f;   /* what the title would do */
static const float RESULT_SIZE  = 32.0f;
static const float FLAGS_Y      = 870.0f;
static const float HELP_Y       = 950.0f;
static const float HELP_SIZE    = 22.0f;
static const float PUSH         = 0.5f;     /* how far up / down counts as a step */

/* Colours: art direction, so they stay in code. */
static const Color HEAD   = { 1.0f, 0.3f, 0.85f, 1.0f };
static const Color ROW    = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color MARKER = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color VALUE  = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color DIM    = { 0.35f, 0.45f, 0.6f, 1.0f };
static const Color GOOD   = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color DENIED = { 1.0f, 0.4f, 0.3f, 1.0f };

/* The story's rows, as its GAME_FRONT_MENU hook would make them. */
static void build_menu(LabStoryFrontend *s)
{
    front_menu_clear(&s->menu);
    if (s->has_save) front_menu_add(&s->menu, "CONTINUE", SAVE_LABEL, STORY_CONTINUE);
    front_menu_add(&s->menu, "NEW GAME", "", STORY_NEW);
    front_menu_add(&s->menu, "LOAD", s->has_save ? "1 SAVE" : "NO SAVES", STORY_LOAD);
    front_menu_add(&s->menu, "CHAPTERS", "DEBUG", STORY_CHAPTERS);
    front_menu_add(&s->menu, "HOW TO PLAY", "", FRONT_ACTION_HOWTO);
    front_menu_add(&s->menu, "SETTINGS", "", FRONT_ACTION_SETTINGS);
    front_menu_add(&s->menu, "QUIT", "", FRONT_ACTION_QUIT);
    s->cursor = SDL_clamp(s->cursor, 0, s->menu.count - 1);
}

/* The story's answer to one of its own rows, as its GAME_FRONT_CHOSEN hook
 * would give it: play, with '*opening' (its setup's field) saying what the
 * World opens first; or nothing, when there is no save to go on from. NEW
 * GAME with a save on the disk asks first (FRONT_ROUTE_ASK: the real hook
 * would fill a FrontQuestion, whose YES takes an action answering PLAY). */
static FrontRoute story_answer(int action, bool has_save, int *opening)
{
    *opening = STORY_OPEN_NONE;
    switch (action) {
    case STORY_NEW:
        if (has_save) return FRONT_ROUTE_ASK;   /* the saved story would be lost */
        *opening = STORY_OPEN_NEW;
        return FRONT_ROUTE_PLAY;
    case STORY_CHAPTERS: *opening = STORY_OPEN_CHAPTERS; return FRONT_ROUTE_PLAY;
    case STORY_CONTINUE:
        if (!has_save) return FRONT_ROUTE_NONE;
        *opening = STORY_OPEN_LAST_SAVE;
        return FRONT_ROUTE_PLAY;
    case STORY_LOAD:
        if (!has_save) return FRONT_ROUTE_NONE;
        *opening = STORY_OPEN_LOAD_LIST;
        return FRONT_ROUTE_PLAY;
    default:             return FRONT_ROUTE_NONE;
    }
}

static void lab_story_frontend_start(LabStoryFrontend *s, Uint64 seed)
{
    (void)seed;   /* nothing random here */
    s->last_action = -1;
    s->route = FRONT_ROUTE_NONE;
    build_menu(s);
}

/* Moves the marker one row up (-1) or down (+1), wrapping round. */
static void step_cursor(LabStoryFrontend *s, int step, const LabTick *t)
{
    const int n = s->menu.count;
    s->cursor = ((s->cursor + step) % n + n) % n;   /* '+ n' keeps it positive: in C, -1 % 7 is -1 */
    lab_emit(t, EVT_LAB_PING, s->cursor, MENU_X);
}

static void choose(LabStoryFrontend *s, const LabTick *t)
{
    const int action = front_menu_action(&s->menu, s->cursor);
    const FrontRoute answer = action >= FRONT_ACTION_GAME ? story_answer(action, s->has_save, &s->opening) : FRONT_ROUTE_NONE;
    if (action < FRONT_ACTION_GAME) s->opening = STORY_OPEN_NONE;
    s->route = front_route(action, &STORY_FLAGS, answer);
    s->last_action = action;
    s->choices++;
    s->flash = 1.0f;
    lab_emit(t, s->route == FRONT_ROUTE_NONE ? EVT_LAB_BOOM : EVT_LAB_PING, (int)s->route, MENU_X);
}

static void lab_story_frontend_update(LabStoryFrontend *s, const LabTick *t)
{
    const Input *in = t->in;
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);

    /* ALT: a save appears or goes; the rows follow, as the title's do when it opens. */
    if (input_pressed(in, ACTION_ALT)) {
        s->has_save = !s->has_save;
        build_menu(s);
        lab_emit(t, EVT_LAB_PING, s->has_save ? 1 : 0, MENU_X);
    }

    /* Up / down: the arrows (LOOK_Y) or W / S (MOVE_Y), one step a push. */
    const float y = in->axis[AXIS_LOOK_Y] + in->axis[AXIS_MOVE_Y];
    const int dir = y > PUSH ? 1 : (y < -PUSH ? -1 : 0);
    const int prev_dir = s->prev_y > PUSH ? 1 : (s->prev_y < -PUSH ? -1 : 0);
    if (dir != 0 && dir != prev_dir) step_cursor(s, dir, t);
    s->prev_y = y;
    if (in->wheel != 0.0f) step_cursor(s, in->wheel > 0.0f ? -1 : 1, t);   /* the wheel up: the row above */
    if (in->mouse_moved && SDL_fabsf(in->mouse_x - MENU_X) < MENU_WIDTH * 0.5f) {   /* the row under the pointer */
        const int row = (int)SDL_floorf((in->mouse_y - ROWS_Y) / ROW_HEIGHT);
        if (row >= 0 && row < s->menu.count) s->cursor = row;
    }

    if (input_pressed(in, ACTION_FIRE)) choose(s, t);
}

/* The words for what the title would do after the last choice. */
static void result_text(const LabStoryFrontend *s, char *text, size_t size)
{
    static const char *const OPENING[] = {
        [STORY_OPEN_NONE] = "", [STORY_OPEN_NEW] = "A NEW GAME", [STORY_OPEN_LAST_SAVE] = "FROM THE LAST SAVE",
        [STORY_OPEN_LOAD_LIST] = "THE WORLD OPENS ITS LOAD SCREEN", [STORY_OPEN_CHAPTERS] = "THE WORLD OPENS ITS CHAPTER LIST",
    };
    if (s->last_action < 0) {
        snprintf(text, size, "CHOOSE A ROW");
    } else if (s->route == FRONT_ROUTE_PLAY) {
        snprintf(text, size, "WOULD START PLAY: %s", s->last_action >= FRONT_ACTION_GAME ? OPENING[s->opening] : "THE DEFAULT SETUP");
    } else if (s->route == FRONT_ROUTE_QUIT) {
        snprintf(text, size, "WOULD QUIT THE GAME");
    } else if (s->route == FRONT_ROUTE_NONE) {
        snprintf(text, size, "NOTHING: NO SAVE TO GO ON FROM");
    } else {
        snprintf(text, size, "WOULD OPEN THE ENGINE SCREEN: %s", front_route_name(s->route));
    }
}

/* One column of rows: the words on the left, on the right the row's value
 * or, given 'flags', the route it takes; the marker beside row 'cursor'
 * (-1: none, and the column drawn dim). */
static void draw_rows(Renderer *r, const FrontMenu *m, float x, float width, float size, int cursor,
                      const FrontFlags *flags, float time)
{
    for (int i = 0; i < m->count; i++) {
        const FrontItem *item = &m->items[i];
        const float y = ROWS_Y + ROW_HEIGHT * (float)i;
        const bool on = i == cursor;
        font_draw_text(r, item->words, vec2(x - width * 0.5f, y), size, FONT_ALIGN_LEFT, on ? MARKER : (cursor < 0 ? DIM : ROW));
        /* The arcade column shows each row's route; the story's shows its value. */
        char right[48];
        if (flags != NULL) snprintf(right, sizeof right, "-> %s", front_route_name(front_route(item->action, flags, FRONT_ROUTE_NONE)));
        else snprintf(right, sizeof right, "%s", item->value);
        font_draw_text(r, right, vec2(x + width * 0.5f, y + size * 0.15f), size * 0.8f, FONT_ALIGN_RIGHT, cursor < 0 ? DIM : VALUE);
        if (on) {
            const float pulse = 0.75f + 0.25f * SDL_sinf(time * 6.0f);
            const float left = x - width * 0.5f - 34.0f, mid = y + size * 0.5f;
            neon_line(r, vec2(left, mid - 12.0f), vec2(left + 16.0f, mid), 3.0f, color_scale(MARKER, pulse));
            neon_line(r, vec2(left + 16.0f, mid), vec2(left, mid + 12.0f), 3.0f, color_scale(MARKER, pulse));
        }
    }
}

static void lab_story_frontend_draw(const LabStoryFrontend *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between ticks */
    font_draw_text(r, "A STORY GAME DECLARES", vec2(MENU_X, HEAD_Y), HEAD_SIZE, FONT_ALIGN_CENTER, HEAD);
    font_draw_text(r, "NO HOOKS: THE ARCADE DEFAULT", vec2(ARCADE_X, HEAD_Y), HEAD_SIZE, FONT_ALIGN_CENTER, DIM);
    draw_rows(r, &s->menu, MENU_X, MENU_WIDTH, ROW_SIZE, s->cursor, NULL, time);

    FrontMenu arcade;   /* made each frame: a small value on the stack, gone after the call */
    front_menu_default(&arcade, NULL);
    const FrontFlags none = { 0 };
    draw_rows(r, &arcade, ARCADE_X, ARCADE_WIDTH, ARCADE_SIZE, -1, &none, time);

    char text[96];
    result_text(s, text, sizeof text);
    const Color c = s->last_action >= 0 && s->route == FRONT_ROUTE_NONE ? DENIED : GOOD;
    font_draw_text(r, text, vec2(960.0f, RESULT_Y), font_fit_size(text, RESULT_SIZE, 1800.0f), FONT_ALIGN_CENTER,
                   color_scale(c, 1.0f + 0.6f * s->flash));
    snprintf(text, sizeof text, "STORY FLAGS: NO LAUNCH  NO SCORES  NO DEMO    CHOICES %d", s->choices);
    font_draw_text(r, text, vec2(960.0f, FLAGS_Y), HELP_SIZE, FONT_ALIGN_CENTER, VALUE);
    font_draw_text(r, "UP / DOWN: MOVE   FIRE: CHOOSE   ALT: A SAVE ON DISK OR NONE", vec2(960.0f, HELP_Y), HELP_SIZE,
                   FONT_ALIGN_CENTER, DIM);
}

static void lab_story_frontend_bot(const LabStoryFrontend *s, Input *in, Uint64 tick)
{
    (void)s;   /* the script is the clock's: down a row, choose it, again */
    const Uint64 beat = tick % 45;
    in->axis[AXIS_LOOK_Y] = beat < 4 ? 1.0f : 0.0f;         /* a short push down */
    in->down[ACTION_FIRE] = beat >= 22 && beat < 25;          /* then a choice */
    in->down[ACTION_ALT]  = (tick % 500) >= 480 && (tick % 500) < 483;   /* now and then the save comes or goes */
}

/* Presses one action for a tick (and lets go of everything else). */
/* One tick of the STORY FRONT END lab with action 'a' held (ACTION_COUNT:
 * none) and the arrows' axis at 'look_y'. */
static void story_tick(LabStoryFrontend *s, Action a, float look_y)
{
    static Input in;
    static EventQueue events;
    static Rng rng;
    lab_input_begin(&in);
    if (a != ACTION_COUNT) in.down[a] = true;
    in.axis[AXIS_LOOK_Y] = look_y;
    lab_input_end(&in);
    events_clear(&events);
    const LabTick t = { .in = &in, .dt = GAME_TICK_DT, .events = &events, .rng = &rng };
    lab_story_frontend_update(s, &t);
    /* Let go, so the next press is a new one. */
    lab_input_begin(&in);
    lab_input_end(&in);
    lab_story_frontend_update(s, &t);
}

/* The STORY FRONT END lab: its rows follow the save, and a choice takes
 * the engine's route (ui/front_menu.h) with a story's flags. */
static void lab_story_frontend_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("story_frontend"), 1, LAB_TEST_TICKS);
    CHECK(LAB_AS(LabStoryFrontend, &run.state)->choices > 0);
    CHECK(LAB_AS(LabStoryFrontend, &run.state)->has_save);   /* the bot put a save on the disk at tick 480 */

    static LabStoryFrontend s;
    SDL_memset(&s, 0, sizeof s);
    lab_story_frontend_start(&s, 1);
    CHECK(front_menu_find(&s.menu, FRONT_ACTION_GAME + 1) == -1);   /* no save: no CONTINUE */
    CHECK(s.cursor == 0 && strcmp(s.menu.items[0].words, "NEW GAME") == 0);
    story_tick(&s, ACTION_FIRE, 0.0f);
    CHECK(s.route == FRONT_ROUTE_PLAY && s.choices == 1);   /* NEW GAME: straight into play, no launch screen */
    story_tick(&s, ACTION_COUNT, 1.0f);   /* down to LOAD */
    story_tick(&s, ACTION_FIRE, 0.0f);
    CHECK(s.route == FRONT_ROUTE_NONE);   /* nothing to load yet */
    story_tick(&s, ACTION_ALT, 0.0f);     /* a save appears: CONTINUE on top */
    CHECK(s.has_save && strcmp(s.menu.items[0].words, "CONTINUE") == 0);
    story_tick(&s, ACTION_FIRE, 0.0f);    /* the marker stayed on row 1: now NEW GAME again */
    CHECK(s.route == FRONT_ROUTE_ASK);    /* with a save it asks first: the engine's yes/no screen */
    for (int i = 0; i < s.menu.count; i++) {   /* down to SETTINGS: an engine screen */
        if (s.menu.items[s.cursor].action == FRONT_ACTION_SETTINGS) break;
        story_tick(&s, ACTION_COUNT, 1.0f);
    }
    story_tick(&s, ACTION_FIRE, 0.0f);
    CHECK(s.route == FRONT_ROUTE_SETTINGS);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(story_frontend, LabStoryFrontend, "STORY FRONT END", "A STORY TITLE MENU: NEW GAME - CONTINUE - LOAD AND WHERE EACH LEADS", "ui", lab_story_frontend_check);
