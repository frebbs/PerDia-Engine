/* =============================================================================
 * game/lab_screen_layout.c: the SCREEN LAYOUT lab
 *
 * What it shows: the engine's screens other than the title as tables of
 * parts (ui/screen_layout.h; each screen's default table and its own kinds
 * of part: states/screen_tables.h). A screen is drawn small, in a frame,
 * from its ScreenLayout and a content made up here: it is not the engine's
 * state, only its table.
 *   FIRE   the next screen: pause, settings, high scores, name entry, launch
 *   ALT    the default table (the screen as every game has had it), or one
 *          the lab changed, as a game's GAME_SCREEN_LAYOUT hook would:
 *          parts moved and resized, one removed, a PANEL added, words in
 *          another face or in the interface's layer, a backdrop drawn in
 *          code (ui/ui_backdrop.h)
 *   the menu, where the screen has one, works in both: up / down (the
 *   arrows, W / S), the pointer on a row, Enter or a click to choose
 * What only one screen has (the table of scores, the letters, the craft) is
 * a part of that screen's OWN KIND. The state that owns the screen draws it;
 * here the lab stands in for the state and draws a few made-up lines in
 * the BOX the table gives the part, with the box's corners marked, so a
 * moved or resized part is seen to take its drawing with it.
 *
 * The state keeps only numbers (which screen, which table, the Menu): the
 * table is made again from them whenever it is needed, in the update (to
 * place the menu for the pointer) and in the draw. So the state has no
 * bytes the rules did not write, and two runs compare byte for byte.
 *
 * build makes the table: a screen's default (states/screen_tables.h, from
 * the tuned numbers, as the screen's state gets it) and, for the lab's own
 * table, the changes a game's hook would make, one small function a screen.
 * The update places the lab's Menu by that table, so the pointer's boxes
 * are where the rows are drawn. The draw fills a ScreenContent with words
 * made up here, stands in for the state where a part is of the screen's
 * own kind (draw_own), and has the table drawn inside a smaller frame
 * (renderer_push_scale), the way the engine's screens draw theirs full size.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/menu.h"
#include "ui/screen_layout.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "core/tuning.h"
#include "ui/theme.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "states/screen_tables.h"   /* each screen's default table, its lines and its own kinds */

/* The screens FIRE steps through. */
enum { LAB_SCREEN_LAYOUT_SCREENS = 5 };

typedef struct LabScreenLayout {
    int   which;      /* the screen: 0 pause, 1 settings, 2 high scores, 3 name entry, 4 launch */
    int   restyled;   /* 0: the engine's default table; 1: the lab's own (an int, not a bool: no padding byte in the state) */
    Menu  menu;       /* the screen's menu (no rows on a screen without one): its selection, its place */
    int   chosen;     /* the row last chosen (meaning nothing while 'choices' is 0) */
    int   choices;    /* how many times a row was chosen */
    int   steps;      /* how many times FIRE went to the next screen (the tests read it) */
} LabScreenLayout;

/* Starts the lab: the pause menu's default table. */
static void lab_screen_layout_start(LabScreenLayout *s, Uint64 seed);

/* One tick: FIRE steps the screen, ALT switches the table; the menu takes
 * the keys and the pointer. */
static void lab_screen_layout_update(LabScreenLayout *s, const LabTick *t);

/* The screen in its frame, and a line saying which screen and table it is. */
static void lab_screen_layout_draw(const LabScreenLayout *s, Renderer *r, float alpha, float time);

/* Steps down the menu, and now and then to the next screen and the other table. */
static void lab_screen_layout_bot(const LabScreenLayout *s, Input *in, Uint64 tick);

/* The table the lab draws now, written into '*l' (out): screen 'which',
 * the default or the lab's own. */
static void lab_screen_layout_build(const LabScreenLayout *s, ScreenLayout *l);

/* How many rows screen 'which' has in its menu here (0: it has no menu). */
static int lab_screen_layout_rows(int which);

/* Where a point of the framed screen is on the real screen (the screen is
 * drawn smaller): what a test needs to put the pointer on a row. */
static Vec2 lab_screen_layout_to_screen(Vec2 screen_point);

enum { SHOW_PAUSE, SHOW_SETTINGS, SHOW_HISCORES, SHOW_NAME_ENTRY, SHOW_LAUNCH };
enum { ROWS_MAX = 6, OWN_LINES = 4 };

/* The lab's numbers: screen units and seconds. */
static const float FRAME_SCALE  = 0.8f;      /* the screen is drawn this much smaller ... */
static const float FRAME_X      = 960.0f;    /* ... about this point: the bottom's middle */
static const float FRAME_Y      = 1080.0f;
static const float STATUS_Y     = 112.0f;    /* the lab's own two lines, between its header and the frame */
static const float STATUS_SIZE  = 24.0f;
static const float HELP_Y       = 160.0f;
static const float HELP_SIZE    = 20.0f;
static const float PUSH         = 0.5f;      /* how far up / down counts as a step */
static const float COLUMN_X     = 140.0f;    /* the left column of the lab's own tables */
static const float CORNER       = 26.0f;     /* the length of an own part's corner marks */

/* Colours: art direction, so they stay in code. */
static const Color FRAME    = { 0.25f, 0.35f, 0.5f, 1.0f };
static const Color STATUS   = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color HELP     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color OWN      = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color PAPER    = { 0.92f, 0.95f, 1.0f, 1.0f };
static const Color SKY_TOP  = { 0.02f, 0.03f, 0.10f, 1.0f };
static const Color SKY_LOW  = { 0.10f, 0.02f, 0.12f, 1.0f };

/* One screen as the lab shows it: its name, its default table, the rows of
 * its menu (none: no menu), its heading and hint, and the made-up lines
 * the lab draws in a part of the screen's own kind. */
typedef struct Show {
    const char *name;
    void      (*make)(ScreenLayout *l);
    int         rows;
    const char *row[ROWS_MAX];
    const char *value[ROWS_MAX];
    const char *heading, *hint;
    const char *own[OWN_LINES];
} Show;

static const Show SHOWS[LAB_SCREEN_LAYOUT_SCREENS] = {
    [SHOW_PAUSE] = { "PAUSE", pause_layout_default, 3, { "RESUME", "SETTINGS", "QUIT TO TITLE" }, { NULL }, "PAUSED", NULL, { NULL } },
    [SHOW_SETTINGS] = { "SETTINGS", settings_layout_default, 6, { "GRAPHICS", "GLOW", "VOLUME", "FULLSCREEN", "CONTROLS", "BACK" },
                        { "VECTOR", "ON", "7", "OFF", NULL, NULL }, "SETTINGS", "LEFT / RIGHT: CHANGE   ESC: BACK", { NULL } },
    [SHOW_HISCORES] = { "HIGH SCORES", hiscores_layout_default, 0, { NULL }, { NULL }, "HIGH SCORES",
                        "LEFT / RIGHT: MODE   UP / DOWN: DIFFICULTY   ESC: BACK",
                        { "1   AAA   0090000   12", "2   BEE   0082999   11", "3   CAT   0075998   10", "THE SCREEN'S OWN PART: THE TABLE" } },
    [SHOW_NAME_ENTRY] = { "NAME ENTRY", name_entry_layout_default, 0, { NULL }, { NULL }, "NEW HIGH SCORE",
                          "TYPE OR UP / DOWN: LETTER   ENTER: NEXT / OK", { "A  B  C   OK", "THE SCREEN'S OWN PART: THE LETTERS", NULL, NULL } },
    [SHOW_LAUNCH] = { "LAUNCH", launch_layout_default, 4, { "MODE", "DIFFICULTY", "CRAFT", "START" }, { "< CLASSIC >", "< NORMAL >", "< LANCER >", NULL },
                      "LAUNCH", "UP / DOWN: CHOOSE   LEFT / RIGHT: CHANGE   ENTER: START", { "LANCER", "A STEADY ALL-ROUNDER", "SHOTS 2   RATE 6", "THE SCREEN'S OWN PART: THE CRAFT" } },
};

static int lab_screen_layout_rows(int which)
{
    return (which >= 0 && which < LAB_SCREEN_LAYOUT_SCREENS) ? SHOWS[which].rows : 0;
}

/* ---- The lab's own tables: what a game's GAME_SCREEN_LAYOUT hook would do ---------- */

/* Moves the first part of 'kind' with 'id' (-1: any) to 'anchor' plus
 * (x, y), lined up to suit the anchor; NULL if the table has none. */
static ScreenPart *put(ScreenLayout *l, int kind, int id, HudAnchor anchor, float x, float y)
{
    ScreenPart *p = screen_layout_part(l, (ScreenPartKind)kind, id);
    if (p == NULL) return NULL;
    p->anchor = anchor;
    p->offset = vec2(x, y);
    p->align = hud_align(anchor);
    return p;
}

/* The BACKDROP part given a picture drawn in code. */
static void code_backdrop(ScreenLayout *l, UiBackdrop picture)
{
    ScreenPart *p = screen_layout_part(l, SCREEN_PART_BACKDROP, -1);
    if (p == NULL) return;
    p->backdrop = SCREEN_BACKDROP_CODE;
    p->code = picture;
}

/* Pause: down the left; the veil over that column only, the panel gone. */
static void own_pause(ScreenLayout *l)
{
    ScreenPart *p = put(l, SCREEN_PART_VEIL, -1, HUD_MIDDLE_LEFT, 400.0f, 0.0f);
    if (p != NULL) {
        p->width = 800.0f;   /* a veil with a size darkens its box: its place is the box's middle */
        p->height = (float)GAME_HEIGHT;
        p->words.color.a = 0.75f;
    }
    screen_layout_remove(l, screen_layout_find(l, SCREEN_PART_PANEL, -1));
    put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, COLUMN_X, 200.0f);
    p = put(l, SCREEN_PART_MENU, -1, HUD_MIDDLE_LEFT, COLUMN_X, 60.0f);
    if (p != NULL) p->height = 64.0f;
}

/* Settings: over the grid, in the real font after the bloom, rows from the left. */
static void own_settings(ScreenLayout *l)
{
    code_backdrop(l, ui_backdrop_grid());
    ScreenPart *p = put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, COLUMN_X, 150.0f);
    if (p != NULL) {
        p->words.face = SCREEN_FACE_REAL_BOLD;
        p->words.layer = RENDER_LAYER_UI;
        p->words.role = SCREEN_ROLE_OWN;
        p->words.color = PAPER;
    }
    p = put(l, SCREEN_PART_MENU, -1, HUD_TOP_LEFT, COLUMN_X, 300.0f);
    if (p != NULL) {
        p->words.face = SCREEN_FACE_REAL;   /* a menu's rows in the real font */
        p->words.layer = RENDER_LAYER_UI;
        p->width = 760.0f;
        p->height = 62.0f;
        p->size = 34.0f;
    }
    p = put(l, SCREEN_PART_HINT, -1, HUD_BOTTOM_LEFT, COLUMN_X, -90.0f);
    if (p != NULL) {
        p->words.face = SCREEN_FACE_REAL;
        p->words.layer = RENDER_LAYER_UI;
    }
}

/* High scores: over stars; the heading to the left, the table smaller on
 * the right with a PANEL of the lab's own behind it. */
static void own_hiscores(ScreenLayout *l)
{
    code_backdrop(l, ui_backdrop_stars(11u));
    put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, COLUMN_X, 120.0f);
    put(l, SCREEN_PART_RULE, -1, HUD_TOP_LEFT, COLUMN_X, 226.0f);
    ScreenPart *name = put(l, SCREEN_PART_TEXT, HISCORES_TEXT_TABLE, HUD_TOP_LEFT, COLUMN_X, 270.0f);
    if (name != NULL) name->width = 640.0f;   /* the room it has beside the table: drawn smaller to fit */
    ScreenPart *table = put(l, HISCORES_PART_TABLE, -1, HUD_MIDDLE_RIGHT, -480.0f, 20.0f);
    if (table == NULL) return;
    table->width *= 0.7f;    /* its drawing is scaled to fit and keeps its shape */
    table->height *= 0.7f;
    ScreenPart panel = screen_part(SCREEN_PART_PANEL, 0, HUD_MIDDLE_RIGHT, vec2(-480.0f, 20.0f), 0.0f);
    panel.width = table->width + 80.0f;
    panel.height = table->height + 80.0f;
    panel.pad = 0.85f;
    const int at = screen_layout_add(l, &panel);   /* added last; then moved in the order to just under the table */
    if (at >= 0) screen_layout_move(l, at, screen_layout_find(l, (ScreenPartKind)HISCORES_PART_TABLE, -1));
}

/* Name entry: over a nebula; the lines in the round face, the letters larger and lower. */
static void own_name_entry(ScreenLayout *l)
{
    code_backdrop(l, ui_backdrop_nebula(5u));
    for (int i = 0; i < l->count; i++) {
        if (l->parts[i].kind == SCREEN_PART_TEXT || l->parts[i].kind == SCREEN_PART_HEADING) l->parts[i].words.face = SCREEN_FACE_ROUND;
    }
    ScreenPart *p = put(l, NAME_ENTRY_PART_LETTERS, -1, HUD_BOTTOM_CENTRE, 0.0f, -300.0f);
    if (p != NULL) {
        p->width *= 1.3f;
        p->height *= 1.3f;
    }
}

/* Launch: the craft on the left, the menu's rows ending at the right edge. */
static void own_launch(ScreenLayout *l)
{
    code_backdrop(l, ui_backdrop_gradient(SKY_TOP, SKY_LOW));
    put(l, LAUNCH_PART_CRAFT, -1, HUD_MIDDLE_LEFT, 420.0f, 0.0f);
    ScreenPart *p = put(l, SCREEN_PART_MENU, -1, HUD_MIDDLE_RIGHT, -160.0f, -60.0f);
    if (p != NULL) p->width = 700.0f;
}

static void lab_screen_layout_build(const LabScreenLayout *s, ScreenLayout *l)
{
    static void (*const OWN_TABLE[LAB_SCREEN_LAYOUT_SCREENS])(ScreenLayout *) = { own_pause, own_settings, own_hiscores, own_name_entry, own_launch };
    const int which = SDL_clamp(s->which, 0, LAB_SCREEN_LAYOUT_SCREENS - 1);
    SHOWS[which].make(l);
    if (s->restyled != 0) OWN_TABLE[which](l);
}

static Vec2 lab_screen_layout_to_screen(Vec2 p)
{
    return vec2(FRAME_X + (p.x - FRAME_X) * FRAME_SCALE, FRAME_Y + (p.y - FRAME_Y) * FRAME_SCALE);
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_screen_layout_start(LabScreenLayout *s, Uint64 seed)
{
    (void)seed;   /* nothing random here */
    menu_init(&s->menu, SHOWS[SHOW_PAUSE].rows, 0);
}

static void lab_screen_layout_update(LabScreenLayout *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) {   /* (FIRE also confirms in a menu: here it is the lab's, so the menu is not asked this tick) */
        s->which = (s->which + 1) % LAB_SCREEN_LAYOUT_SCREENS;
        s->steps++;
        menu_init(&s->menu, SHOWS[s->which].rows, 0);
        lab_emit(t, EVT_LAB_CHANGED, s->which, FRAME_X);
        return;
    }
    if (input_pressed(t->in, ACTION_ALT)) {
        s->restyled = 1 - s->restyled;
        lab_emit(t, EVT_LAB_CHANGED, s->restyled, FRAME_X);
        return;
    }
    if (s->menu.count <= 0) return;   /* a screen with no menu: nothing more to do */

    /* The menu, placed by the table as it is now. */
    ScreenLayout layout;   /* made afresh on the stack each tick: a few kilobytes, gone after */
    lab_screen_layout_build(s, &layout);
    screen_layout_place_menu(&layout, &s->menu);
    /* The menu reads an Input: a COPY of the tick's, with the pointer moved
     * from the real screen into the framed screen's own units, and the
     * lab's up / down (the arrows or W / S) as the menu's. */
    Input in = *t->in;
    in.mouse_x = FRAME_X + (in.mouse_x - FRAME_X) / FRAME_SCALE;
    in.mouse_y = FRAME_Y + (in.mouse_y - FRAME_Y) / FRAME_SCALE;
    const float y = in.axis[AXIS_LOOK_Y] + in.axis[AXIS_MOVE_Y];
    if (in.menu_y == 0.0f) in.menu_y = y > PUSH ? 1.0f : (y < -PUSH ? -1.0f : 0.0f);
    switch (menu_update(&s->menu, &in, t->dt)) {
    case MENU_EVENT_MOVED:
        lab_emit(t, EVT_LAB_PING, s->menu.selected, FRAME_X);
        break;
    case MENU_EVENT_CONFIRM:
        s->chosen = s->menu.selected;
        s->choices++;
        lab_emit(t, EVT_LAB_BOOM, s->chosen, FRAME_X);
        break;
    default:
        break;
    }
}

/* ---- The drawing -------------------------------------------------------------------- */

/* A part of the screen's own kind, as the lab stands in for the state: the
 * box's corners, and the screen's made-up lines spread down the box. */
static void draw_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    (void)part;
    const Show *show = user;
    for (int c = 0; c < 4; c++) {
        const float x = (c % 2 == 0) ? box.x : box.x + box.w, y = (c < 2) ? box.y : box.y + box.h;
        const float dx = (c % 2 == 0) ? CORNER : -CORNER, dy = (c < 2) ? CORNER : -CORNER;
        neon_line(r, vec2(x, y), vec2(x + dx, y), 2.0f, color_scale(OWN, 0.5f));
        neon_line(r, vec2(x, y), vec2(x, y + dy), 2.0f, color_scale(OWN, 0.5f));
    }
    int lines = 0;
    while (lines < OWN_LINES && show->own[lines] != NULL) lines++;
    if (lines == 0) return;
    const float step = box.h / (float)lines;
    for (int i = 0; i < lines; i++) {
        /* As large as the row allows, and never wider than the box. */
        const float size = font_fit_size(show->own[i], SDL_min(step * 0.45f, 44.0f), SDL_max(box.w - 2.0f * CORNER, 1.0f));
        font_draw_text(r, show->own[i], vec2(box.x + box.w * 0.5f, box.y + step * ((float)i + 0.5f) - size * 0.5f), size, FONT_ALIGN_CENTER,
                       i == lines - 1 ? color_scale(OWN, 0.7f) : OWN);
    }
}

static void lab_screen_layout_draw(const LabScreenLayout *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between two ticks */
    const int which = SDL_clamp(s->which, 0, LAB_SCREEN_LAYOUT_SCREENS - 1);
    const Show *show = &SHOWS[which];
    char text[128];
    snprintf(text, sizeof text, "SCREEN %d/%d: %s     TABLE: %s", which + 1, LAB_SCREEN_LAYOUT_SCREENS, show->name,
             s->restyled != 0 ? "CHANGED AS A GAME'S HOOK WOULD" : "THE ENGINE'S DEFAULT");
    font_draw_text(r, text, vec2(FRAME_X, STATUS_Y), STATUS_SIZE, FONT_ALIGN_CENTER, STATUS);
    font_draw_text(r, "FIRE: SCREEN   ALT: TABLE   UP / DOWN OR POINTER: MENU   ENTER / CLICK: CHOOSE", vec2(FRAME_X, HELP_Y), HELP_SIZE,
                   FONT_ALIGN_CENTER, HELP);

    ScreenLayout layout;
    lab_screen_layout_build(s, &layout);
    Menu menu = s->menu;   /* a copy to place: the draw only reads the state */
    screen_layout_place_menu(&layout, &menu);
    MenuItemView items[ROWS_MAX];
    SDL_memset(items, 0, sizeof items);
    for (int i = 0; i < show->rows; i++) {
        items[i].label = show->row[i];
        items[i].value = show->value[i];
    }
    if (which == SHOW_SETTINGS) {   /* the volume row: a bar, as the settings draw it */
        items[2].value = NULL;
        items[2].bar = 7;
        items[2].bar_max = 10;
    }
    char chosen[48];
    snprintf(chosen, sizeof chosen, "CHOSEN: %s  (%d)", s->choices > 0 && s->chosen < show->rows ? show->row[s->chosen] : "-", s->choices);
    /* The lines of words the screens' TEXT parts show, by each screen's ids
     * (states/screen_tables.h). One array serves every screen here: the ids
     * count from 0 in each. */
    ScreenContent content = {
        .heading = show->heading,
        .hint    = show->hint,
        .menu    = show->rows > 0 ? &menu : NULL,
        .items   = items,
        .light   = which == SHOW_NAME_ENTRY ? 1.2f + 0.2f * SDL_sinf(time * 5.0f) : 1.2f,
        .time    = time,
        .draw_own = draw_own,
        .user    = (void *)show,   /* only read by draw_own: the cast drops a 'const' the callback's type cannot carry */
    };
    if (which == SHOW_HISCORES) {
        content.words[HISCORES_TEXT_TABLE] = "< CLASSIC >      < NORMAL >";
    } else if (which == SHOW_NAME_ENTRY) {
        content.words[NAME_ENTRY_TEXT_RANK] = "NUMBER 2 IN CLASSIC NORMAL";
        content.words[NAME_ENTRY_TEXT_SCORE] = "0082999   WAVE 11";
    } else if (which == SHOW_LAUNCH) {
        content.words[LAUNCH_TEXT_HISCORE] = chosen;
        content.words[LAUNCH_TEXT_ABOUT] = "THE CLASSIC RUN: TEN WAVES AND A BOSS";
    }

    /* The whole screen, smaller, about the bottom's middle; its frame first. */
    const RendererScale before = renderer_push_scale(r, vec2(FRAME_X, FRAME_Y), FRAME_SCALE);
    const float w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT;
    neon_line(r, vec2(0.0f, 0.0f), vec2(w, 0.0f), 2.0f, FRAME);
    neon_line(r, vec2(0.0f, 0.0f), vec2(0.0f, h), 2.0f, FRAME);
    neon_line(r, vec2(w, 0.0f), vec2(w, h), 2.0f, FRAME);
    screen_layout_draw(r, &layout, &content);
    renderer_pop_scale(r, before);
}

static void lab_screen_layout_bot(const LabScreenLayout *s, Input *in, Uint64 tick)
{
    (void)s;   /* the script is the clock's */
    const Uint64 beat = tick % 40;
    in->axis[AXIS_LOOK_Y] = beat < 4 ? 1.0f : 0.0f;                       /* a short push down the menu */
    in->down[ACTION_FIRE] = (tick % 110) >= 100 && (tick % 110) < 103;    /* the next screen */
    in->down[ACTION_ALT]  = (tick % 170) >= 150 && (tick % 170) < 153;    /* the other table */
}

/* One tick of the SCREEN LAYOUT lab: action 'a' held (ACTION_COUNT: none),
 * the pointer at 'at' on the real screen, moved there, 'click' pressing. */
static void screen_layout_tick(LabScreenLayout *s, Action a, Vec2 at, bool click)
{
    static Input in;
    static EventQueue events;
    static Rng rng;
    lab_input_begin(&in);
    if (a != ACTION_COUNT) in.down[a] = true;
    lab_input_end(&in);
    in.mouse_seen = in.mouse_moved = true;
    in.mouse_x = at.x;
    in.mouse_y = at.y;
    in.mouse_pressed[INPUT_MOUSE_LEFT] = click;
    events_clear(&events);
    const LabTick t = { .in = &in, .dt = GAME_TICK_DT, .events = &events, .rng = &rng };
    lab_screen_layout_update(s, &t);
}

/* The SCREEN LAYOUT lab: the bot goes through the screens and both tables;
 * in each, every part with a box lies in the picture, the screen draws,
 * and the pointer picks the row the table draws under it. */
static void lab_screen_layout_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("screen_layout"), 1, LAB_TEST_TICKS);
    CHECK(LAB_AS(LabScreenLayout, &run.state)->steps >= LAB_SCREEN_LAYOUT_SCREENS && run.events_seen > 0);

    static LabScreenLayout s;
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    SDL_memset(&s, 0, sizeof s);
    lab_screen_layout_start(&s, 1);
    for (int k = 0; k < LAB_SCREEN_LAYOUT_SCREENS * 2; k++) {
        CHECK(s.which == k / 2 && s.restyled == k % 2 && s.menu.count == lab_screen_layout_rows(s.which));
        ScreenLayout l, made;
        lab_screen_layout_build(&s, &l);
        const LabScreenLayout plain = { .which = s.which };
        lab_screen_layout_build(&plain, &made);
        CHECK((SDL_memcmp(&l, &made, sizeof l) == 0) == (s.restyled == 0));   /* ALT changes the table, and only ALT */
        for (int i = 0; i < l.count; i++) {
            const ScreenPart *p = &l.parts[i];
            if (p->kind != SCREEN_PART_VEIL && p->kind != SCREEN_PART_PANEL && (int)p->kind < (int)SCREEN_PART_OWN) continue;
            const ScreenBox box = screen_part_box(p);
            CHECK(box.w > 0.0f && box.h > 0.0f && box.x >= 0.0f && box.y >= 0.0f && box.x + box.w <= (float)GAME_WIDTH && box.y + box.h <= (float)GAME_HEIGHT);
        }
        renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
        lab_screen_layout_draw(&s, &r, 0.5f, 2.0f);
        CHECK(renderer_stats(&r).vertices > 500 && renderer_stats(&r).dropped == 0);
        /* The lab's own tables put some parts after the bloom or over a code backdrop: more than words are drawn.
         * (A theme on the interface layer, the engine's default, puts every word there too.) */
        const bool ui_words = ui_theme()->layer == RENDER_LAYER_UI;
        if (s.which == 1) CHECK((renderer_layer_vertices(&r, RENDER_LAYER_UI) > 0) == (s.restyled != 0 || ui_words));

        screen_layout_tick(&s, ACTION_COUNT, vec2(5.0f, 5.0f), false);   /* places the menu; the pointer far from it */
        if (s.menu.count > 0) {
            const ScreenContent c = { .menu = &s.menu };
            const ScreenBox box = screen_layout_box(&l, screen_layout_find(&l, SCREEN_PART_MENU, -1), &c);
            const float half = (s.menu.text_size > 0.0f ? s.menu.text_size : tune.menu_text_size) * 0.5f;
            for (int row = 0; row < s.menu.count; row++) {
                const Vec2 on = vec2(box.x + box.w * 0.5f, menu_row_y(&s.menu, box.y, row) + half);
                screen_layout_tick(&s, ACTION_COUNT, lab_screen_layout_to_screen(on), false);
                CHECK(s.menu.selected == row);
            }
            const int before = s.choices;
            screen_layout_tick(&s, ACTION_COUNT, lab_screen_layout_to_screen(vec2(box.x + box.w * 0.5f, menu_row_y(&s.menu, box.y, 1) + half)), true);
            CHECK(s.choices == before + 1 && s.chosen == 1);
        }
        /* On: ALT to the lab's own table, then ALT back and FIRE to the next screen. */
        screen_layout_tick(&s, ACTION_ALT, vec2(5.0f, 5.0f), false);
        screen_layout_tick(&s, ACTION_COUNT, vec2(5.0f, 5.0f), false);
        if (k % 2 == 1) {
            screen_layout_tick(&s, ACTION_FIRE, vec2(5.0f, 5.0f), false);
            screen_layout_tick(&s, ACTION_COUNT, vec2(5.0f, 5.0f), false);
        }
    }
    CHECK(s.which == 0 && s.restyled == 0 && s.steps == LAB_SCREEN_LAYOUT_SCREENS);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(screen_layout, LabScreenLayout, "SCREEN LAYOUT", "THE OTHER SCREENS AS TABLES OF PARTS: DEFAULT OR CHANGED. FIRE: SCREEN  ALT: TABLE", "ui", lab_screen_layout_check);
