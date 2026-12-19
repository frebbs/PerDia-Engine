/* =============================================================================
 * game/lab_menu_rows.c: the MENU ROWS lab
 *
 * What it shows: a screen's menu restyled by the game that owns it, while
 * the engine keeps the rows' places, the keys, the pointer and the sounds
 * (ui/screen_layout.h, ui/menu.h):
 *   - the MENU part's LOOK: this screen's own colour for the chosen row and
 *     for the others, and its own marker (here none: the engine draws no
 *     bar, triangle or chevrons);
 *   - a GAME part under the menu that asks where the rows are while it is
 *     drawn (screen_menu_rows) and lays a smear of red behind the chosen
 *     row, as a game's GAME_SCREEN_DRAW hook would;
 *   - the rows' words drawn by the lab itself (ScreenContent.draw_row, what
 *     a game's GAME_SCREEN_ROW_DRAW hook does): letter by letter, each
 *     letter a little off its line by an amount fixed for that row and
 *     letter (it never shimmers), each row in a colour of its own, and a
 *     scratched line under the chosen one.
 *   ALT              the restyled menu, or the same table with the engine's
 *                    own rows (the theme's look)
 *   UP / DOWN, the pointer on a row, Enter or a click: the menu, in both
 * The screen is drawn smaller, in a frame, as the TITLE LAYOUT lab draws
 * its title; the pointer is moved into the frame's units for the menu.
 *
 * The state keeps only numbers (which look, the Menu, what was chosen): the
 * table is made again from them in the update (to place the menu for the
 * pointer) and in the draw.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/menu.h"
#include "ui/screen_layout.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "ui/theme.h"

enum { ROW_COUNT = 5, PART_SMEAR = 1 };   /* PART_SMEAR: the GAME part's id (a game numbers its own parts) */

typedef struct LabMenuRows {
    bool  plain;     /* true: the engine's own rows; false (the start): the restyled ones */
    Menu  menu;      /* the screen's menu: its selection, its place (set from the table every tick) */
    int   chosen;    /* the row last chosen (meaning nothing while 'choices' is 0) */
    int   choices;   /* how many times a row was chosen */
    int   looks;     /* how many times ALT changed the look (the tests read it) */
} LabMenuRows;

/* Starts the lab: the restyled menu, the first row. */
static void lab_menu_rows_start(LabMenuRows *s, Uint64 seed);

/* One tick: ALT changes the look; the menu takes the keys and the pointer. */
static void lab_menu_rows_update(LabMenuRows *s, const LabTick *t);

/* The screen in its frame, and a line saying which look it is. */
static void lab_menu_rows_draw(const LabMenuRows *s, Renderer *r, float alpha, float time);

/* Steps down the menu, chooses now and then, and changes the look. */
static void lab_menu_rows_bot(const LabMenuRows *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units. */
static const float FRAME_SCALE = 0.8f;      /* the screen is drawn this much smaller ... */
static const float FRAME_X     = 960.0f;    /* ... about this point: the bottom's middle */
static const float FRAME_Y     = 1080.0f;
static const float STATUS_Y    = 112.0f;    /* the lab's own two lines, between its header and the frame */
static const float STATUS_SIZE = 24.0f;
static const float HELP_Y      = 160.0f;
static const float HELP_SIZE   = 20.0f;
static const float MENU_Y      = 380.0f;    /* the menu's top, from the screen's top */
static const float ROW_SIZE    = 48.0f;     /* the rows' words */
static const float ROW_HEIGHT  = 86.0f;
static const float JITTER      = 4.0f;      /* the most a letter sits off its line, up or down */
static const float SMEAR_PAD   = 46.0f;     /* how far the smear reaches past the words, either side */
static const float PUSH        = 0.5f;      /* how far up / down counts as a step */

/* Colours: art direction, so they stay in code. */
static const Color FRAME   = { 0.35f, 0.12f, 0.1f, 1.0f };
static const Color STATUS  = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color HELP    = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color DARK    = { 0.03f, 0.0f, 0.0f, 0.92f };
static const Color SMEAR   = { 0.42f, 0.02f, 0.02f, 0.85f };
static const Color CLOT    = { 0.2f, 0.0f, 0.0f, 0.9f };
static const Color CHOSEN  = { 0.98f, 0.86f, 0.8f, 1.0f };
static const Color SCRATCH = { 0.75f, 0.1f, 0.06f, 1.0f };
/* Each row's own colour (the engine's look gives every unchosen row the same one). */
static const Color ROW_COLORS[ROW_COUNT] = {
    { 0.78f, 0.74f, 0.66f, 1.0f }, { 0.66f, 0.6f, 0.52f, 1.0f }, { 0.72f, 0.5f, 0.42f, 1.0f },
    { 0.6f, 0.62f, 0.6f, 1.0f },   { 0.55f, 0.32f, 0.28f, 1.0f },
};

static const char *const ROWS[ROW_COUNT] = { "NEW GAME", "CONTINUE", "SETTINGS", "EXTRAS", "QUIT" };

/* A small integer hash: the same numbers for the same inputs, every frame. */
static Uint32 mix(Uint32 a, Uint32 b)
{
    Uint32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
static float unit(Uint32 h) { return (float)(h & 0xFFFFu) / 65535.0f; }   /* 0..1 */

/* The table the lab draws now, written into '*l' (out): a dark veil, the
 * smear under the menu (restyled only), a heading, the menu, a hint. */
static void build(const LabMenuRows *s, ScreenLayout *l)
{
    screen_layout_clear(l);
    ScreenPart veil = screen_part(SCREEN_PART_VEIL, 0, HUD_TOP_CENTRE, vec2(0.0f, 0.0f), 0.0f);
    veil.words.role = SCREEN_ROLE_OWN;
    veil.words.color = DARK;
    screen_layout_add(l, &veil);
    if (!s->plain) {
        ScreenPart smear = screen_part(SCREEN_PART_GAME, PART_SMEAR, HUD_CENTRE, vec2(0.0f, 0.0f), 0.0f);
        smear.width = (float)GAME_WIDTH;
        smear.height = (float)GAME_HEIGHT;
        screen_layout_add(l, &smear);   /* before the menu in the order: under its rows */
    }
    const ScreenPart heading = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, 140.0f), 90.0f);
    screen_layout_add(l, &heading);
    ScreenPart menu = screen_part(SCREEN_PART_MENU, 0, HUD_TOP_CENTRE, vec2(0.0f, MENU_Y), ROW_SIZE);
    menu.height = ROW_HEIGHT;
    if (!s->plain) {
        /* This screen's own look: no marker, its own colours (the words themselves are drawn by draw_row). */
        menu.look.marker = MENU_MARKER_NONE;
        menu.look.chosen = CHOSEN;
        menu.look.item = ROW_COLORS[0];
    }
    screen_layout_add(l, &menu);
    const ScreenPart hint = screen_part(SCREEN_PART_HINT, 0, HUD_BOTTOM_CENTRE, vec2(0.0f, -170.0f), 26.0f);
    screen_layout_add(l, &hint);
}

static Vec2 to_screen(Vec2 p)
{
    return vec2(FRAME_X + (p.x - FRAME_X) * FRAME_SCALE, FRAME_Y + (p.y - FRAME_Y) * FRAME_SCALE);
}

static void lab_menu_rows_start(LabMenuRows *s, Uint64 seed)
{
    (void)seed;   /* nothing random here: the letters' offsets are fixed by a hash */
    menu_init(&s->menu, ROW_COUNT, 0);
}

static void lab_menu_rows_update(LabMenuRows *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_ALT)) {
        s->plain = !s->plain;
        s->looks++;
        lab_emit(t, EVT_LAB_CHANGED, s->plain ? 1 : 0, FRAME_X);
        return;
    }
    ScreenLayout layout;   /* made afresh on the stack each tick: a few kilobytes, gone after */
    build(s, &layout);
    screen_layout_place_menu(&layout, &s->menu);
    /* The menu reads a COPY of the tick's Input, the pointer moved into the
     * framed screen's own units, the lab's up / down as the menu's. */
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

/* The GAME part, as a game's GAME_SCREEN_DRAW draws it: it is handed only
 * its box, and asks the screen being drawn where the menu's rows are. A
 * smear behind the chosen row: overlapping strokes with a ragged edge, and
 * a few runs hanging from it. */
static void draw_smear(Renderer *r, int part_id, ScreenBox box, float time, void *user)
{
    (void)box; (void)time; (void)user;
    if (part_id != PART_SMEAR) return;
    MenuRow rows[SCREEN_ROWS_MAX];
    const int n = screen_menu_rows(rows, SCREEN_ROWS_MAX);
    for (int i = 0; i < n; i++) {
        if (!rows[i].chosen) continue;
        const MenuRow *w = &rows[i];
        const float mid = w->text_at.y + w->text_size * 0.5f;   /* the words' middle */
        const float half = w->text_width * 0.5f + SMEAR_PAD;
        const float cx = w->text_align == FONT_ALIGN_LEFT ? w->text_at.x + w->text_width * 0.5f
                       : w->text_align == FONT_ALIGN_RIGHT ? w->text_at.x - w->text_width * 0.5f : w->text_at.x;
        for (int k = 0; k < 7; k++) {   /* the strokes of the brush: each a little shorter, higher or lower */
            const Uint32 h = mix((Uint32)i, (Uint32)k);
            const float dy = (unit(h) - 0.5f) * w->text_size * 0.7f;
            const float len = half * (0.75f + 0.25f * unit(h >> 8));
            const float thick = w->text_size * (0.45f + 0.35f * unit(h >> 16));
            renderer_rect(r, vec2(cx + (unit(h >> 4) - 0.5f) * 30.0f, mid + dy), 2.0f * len, thick, k % 3 == 0 ? CLOT : SMEAR);
        }
        for (int k = 0; k < 5; k++) {   /* runs hanging from its lower edge */
            const Uint32 h = mix((Uint32)i + 50u, (Uint32)k);
            const float x = cx - half + 2.0f * half * unit(h);
            const float top = mid + w->text_size * 0.5f, run = 14.0f + 40.0f * unit(h >> 8);
            renderer_triangle(r, vec2(x - 5.0f, top), vec2(x + 5.0f, top), vec2(x, top + run), SMEAR);
        }
    }
}

/* The rows' words, as a game's GAME_SCREEN_ROW_DRAW draws them: letter by
 * letter in the menu's face, each a little off its line (fixed by the row
 * and the letter: it does not move), each row in its own colour, the
 * chosen one in the look's and scratched underneath. Returns true: every
 * row's words are drawn here. */
static bool draw_row(Renderer *r, const MenuRow *row, float time, void *user)
{
    (void)time; (void)user;
    const char *label = row->item->label;
    ScreenWords words = screen_words_theme(row->chosen ? row->color : ROW_COLORS[row->index % ROW_COUNT]);
    words.face = screen_face_of(row->face);
    const float size = row->text_size;
    const float wide = screen_words_width(&words, label, size);
    float left = row->text_at.x;
    if (row->text_align == FONT_ALIGN_CENTER) left -= wide * 0.5f;
    else if (row->text_align == FONT_ALIGN_RIGHT) left -= wide;
    char prefix[64];   /* the label up to the letter being drawn: its width says where that letter starts */
    char letter[2] = { 0, 0 };
    for (int k = 0; label[k] != '\0' && k < (int)sizeof prefix - 1; k++) {
        SDL_memcpy(prefix, label, (size_t)k);
        prefix[k] = '\0';
        letter[0] = label[k];
        const float dy = (unit(mix((Uint32)row->index + 900u, (Uint32)k)) - 0.5f) * 2.0f * JITTER;
        screen_words_draw(r, &words, letter, vec2(left + screen_words_width(&words, prefix, size), row->text_at.y + dy), size,
                          FONT_ALIGN_LEFT, 1.0f);
    }
    if (row->chosen) {   /* the scratch: three thin strokes, a little crooked */
        const float y = row->text_at.y + size * 1.18f;
        for (int k = 0; k < 3; k++) {
            const Uint32 h = mix((Uint32)row->index + 300u, (Uint32)k);
            const float x0 = left - 10.0f + 30.0f * unit(h), x1 = left + wide + 10.0f - 30.0f * unit(h >> 8);
            const float y0 = y + (float)k * 4.0f + (unit(h >> 4) - 0.5f) * 6.0f, y1 = y + (float)k * 3.0f + (unit(h >> 12) - 0.5f) * 6.0f;
            renderer_line(r, vec2(x0, y0), vec2(x1, y1), k == 0 ? 2.5f : 1.5f, SCRATCH);
        }
    }
    return true;
}

/* The content the table is drawn with: the rows' views go into 'items'
 * (the caller's array of ROW_COUNT), the menu is the caller's copy. */
static ScreenContent content_of(const LabMenuRows *s, const Menu *menu, MenuItemView items[ROW_COUNT], float time)
{
    SDL_memset(items, 0, ROW_COUNT * sizeof items[0]);   /* 'items' is a pointer here: sizeof items[0] is one view */
    for (int i = 0; i < ROW_COUNT; i++) items[i].label = ROWS[i];
    const ScreenContent c = {
        .heading   = "MENU ROWS",
        .hint      = "UP / DOWN: CHOOSE   ENTER: OK",
        .menu      = menu,
        .items     = items,
        .light     = 1.0f,
        .sweep     = -1.0f,
        .time      = time,
        .draw_game = draw_smear,
        .draw_row  = s->plain ? NULL : draw_row,
    };
    return c;
}

static void lab_menu_rows_draw(const LabMenuRows *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between ticks */
    char text[128];
    if (s->choices > 0) snprintf(text, sizeof text, "%s     CHOSEN: %s (%d)", s->plain ? "THE ENGINE'S ROWS" : "THE SCREEN'S OWN ROWS", ROWS[s->chosen], s->choices);
    else snprintf(text, sizeof text, "%s", s->plain ? "THE ENGINE'S ROWS" : "THE SCREEN'S OWN ROWS");
    font_draw_text(r, text, vec2(FRAME_X, STATUS_Y), STATUS_SIZE, FONT_ALIGN_CENTER, STATUS);
    font_draw_text(r, "ALT: LOOK   UP / DOWN OR POINTER: MENU   ENTER / CLICK: CHOOSE", vec2(FRAME_X, HELP_Y), HELP_SIZE,
                   FONT_ALIGN_CENTER, HELP);

    ScreenLayout layout;
    build(s, &layout);
    Menu menu = s->menu;   /* a copy to place: the draw only reads the state */
    screen_layout_place_menu(&layout, &menu);
    MenuItemView items[ROW_COUNT];
    const ScreenContent content = content_of(s, &menu, items, time);

    const RendererScale before = renderer_push_scale(r, vec2(FRAME_X, FRAME_Y), FRAME_SCALE);
    const float w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT;
    neon_line(r, vec2(0.0f, 0.0f), vec2(w, 0.0f), 2.0f, FRAME);
    neon_line(r, vec2(0.0f, 0.0f), vec2(0.0f, h), 2.0f, FRAME);
    neon_line(r, vec2(w, 0.0f), vec2(w, h), 2.0f, FRAME);
    screen_layout_draw(r, &layout, &content);
    renderer_pop_scale(r, before);
}

static void lab_menu_rows_bot(const LabMenuRows *s, Input *in, Uint64 tick)
{
    (void)s;   /* the script is the clock's */
    const Uint64 beat = tick % 40;
    in->axis[AXIS_LOOK_Y] = beat < 4 ? 1.0f : 0.0f;                        /* a short push down the menu */
    in->down[ACTION_ALT]  = (tick % 300) >= 290 && (tick % 300) < 293;     /* the other look */
    in->down[ACTION_FIRE] = (tick % 170) >= 160 && (tick % 170) < 163;     /* choose a row */
}

/* One tick of the lab: action 'a' held (ACTION_COUNT: none), the pointer
 * at 'at' on the real screen, moved there, 'click' pressing. */
static void menu_rows_tick(LabMenuRows *s, Action a, Vec2 at, bool click)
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
    lab_menu_rows_update(s, &t);
}

/* The MENU ROWS lab: the bot changes the look and chooses; in both looks
 * the pointer on a row's band (as screen_layout_rows gives it) picks that
 * row, and the restyled rows are drawn by the lab, not the engine. */
static void lab_menu_rows_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("menu_rows"), 1, LAB_TEST_TICKS);
    CHECK(LAB_AS(LabMenuRows, &run.state)->looks > 0 && LAB_AS(LabMenuRows, &run.state)->choices > 0);

    static LabMenuRows s;
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    SDL_memset(&s, 0, sizeof s);
    lab_menu_rows_start(&s, 1);
    Uint32 drawn[2] = { 0, 0 };
    for (int look = 0; look < 2; look++) {
        CHECK(s.plain == (look == 1));
        menu_rows_tick(&s, ACTION_COUNT, vec2(5.0f, 5.0f), false);   /* places the menu; the pointer far from it */
        ScreenLayout l;
        build(&s, &l);
        MenuItemView items[ROW_COUNT];
        const ScreenContent c = content_of(&s, &s.menu, items, 1.0f);
        MenuRow rows[SCREEN_ROWS_MAX];
        REQUIRE(screen_layout_rows(&l, &c, rows, SCREEN_ROWS_MAX) == ROW_COUNT);
        for (int row = 0; row < ROW_COUNT; row++) {
            const Vec2 on = vec2(rows[row].left + rows[row].width * 0.5f, rows[row].top + rows[row].height * 0.5f);
            menu_rows_tick(&s, ACTION_COUNT, to_screen(on), false);
            CHECK(s.menu.selected == row);
        }
        renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
        screen_layout_draw(&r, &l, &c);
        drawn[look] = renderer_stats(&r).vertices;
        CHECK(drawn[look] > 0 && renderer_stats(&r).dropped == 0);
        menu_rows_tick(&s, ACTION_ALT, vec2(5.0f, 5.0f), false);
    }
    CHECK(drawn[0] != drawn[1] && s.looks == 2 && !s.plain);   /* the restyled rows are another drawing */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(menu_rows, LabMenuRows, "MENU ROWS", "A SCREEN'S MENU IN ITS OWN STYLE: A SMEAR - LETTERS SET BY HAND. ALT: LOOK", "ui", lab_menu_rows_check);
