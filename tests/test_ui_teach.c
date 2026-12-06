/* =============================================================================
 * tests/test_ui_teach.c: the pieces that teach (ui/ui_teach.h), with no
 * window and no GPU
 *
 * Interaction from UiInput values made by hand, one a tick; drawing read
 * back from the renderer's COLLECTING mode, as tests/test_ui_panel.c does.
 * What is checked:
 *   - TIP: nothing before the pointer has rested UI_TIP_DELAY on the piece;
 *     then the frame's pass draws the card (more vertices) and copies the
 *     words; a pointer that moves to another piece starts the clock again;
 *     a held piece (a slider dragged) shows none; the keys' focus shows one;
 *   - MORE: shut at first, a click opens and a second shuts; the section's
 *     rows appear only while open; ui_more_set / ui_more_is_open; past
 *     UI_MAX_MORE open the oldest is dropped;
 *   - SPOTLIGHT: found for an acting piece, a readout and a panel's title,
 *     with the piece's own box; not found when nothing is named, and a
 *     frame's pass draws its frames;
 *   - COACH: the card stands right of the lit-up piece (left of one at the
 *     right edge), END TOUR is a click, the frame's pass returns nothing,
 *     and a frame's pass writes nothing of the caller's;
 *   - CARD BUTTON: a click is true once; a sub line makes it taller;
 *     ui_last_box is the last piece's box.
 *
 * The names start with uit_ (UIT_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_teach.h"

static Renderer g_uit_r;
static Vertex   g_uit_batch[RENDERER_MAX_VERTICES];

static const float UIT_DT = 1.0f / 60.0f;
static const float UIT_X = 100.0f, UIT_Y = 100.0f, UIT_W = 500.0f;

typedef struct UitState {
    float  strength;
    int    clicks;
    bool   section_rows;   /* the section's row was put in this pass */
    UiRect slider, button, value;
} UitState;

static void uit_hud(Ui *ui, UitState *s)
{
    ui_panel_begin_at(ui, vec2(UIT_X, UIT_Y), UIT_W, "PANEL");
    (void)ui_slider(ui, "STRENGTH", &s->strength, 0.0f, 1.0f, 0.05f);
    s->slider = ui_last_box(ui);
    ui_tip(ui, "How stiff the spring is.");
    if (ui_button(ui, "GO")) s->clicks++;
    s->button = ui_last_box(ui);
    ui_tip(ui, "Starts it.");
    ui_value(ui, "SWING", "0.5");
    s->value = ui_last_box(ui);
    s->section_rows = ui_more(ui, "THE MATHS");
    if (s->section_rows) ui_label(ui, "F = -k x");
    ui_panel_end(ui);
}

static UiInput uit_pointer(float x, float y, bool held)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    in.held = held;
    return in;
}

static void uit_tick(Ui *ui, UitState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, UIT_DT);
    uit_hud(ui, s);
    ui_end(ui);
}

/* The vertices a frame's pass draws (on a copy of the Ui), and the copy after it. */
static Uint32 uit_frame(const Ui *ui, const UitState *s, Ui *after)
{
    *after = *ui;
    UitState drawn = *s;
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(after, &g_uit_r, NULL, 0.0f);
    uit_hud(after, &drawn);
    ui_end(after);
    Uint32 count = 0;
    (void)renderer_collected(&g_uit_r, &count);
    CHECK(SDL_memcmp(&drawn, s, sizeof drawn) == 0);   /* the frame's pass wrote nothing of the caller's */
    return count;
}

/* The pointer brought to the middle of 'at' from far off (a pointer must
 * move to wake, ui.h), then held there for 'ticks'. */
static void uit_rest(Ui *ui, UitState *s, UiRect at, int ticks)
{
    UiInput in = uit_pointer(at.x + at.w * 0.5f - 200.0f, at.y + at.h * 0.5f, false);
    uit_tick(ui, s, &in);
    in.pointer_x += 200.0f;
    for (int i = 0; i < ticks; i++) uit_tick(ui, s, &in);
}

static void test_tip(void)
{
    Ui ui, after;
    ui_init(&ui, NULL);
    UitState s = { 0 };
    UiInput none;
    SDL_zero(none);
    uit_tick(&ui, &s, &none);   /* the boxes are known */
    uit_rest(&ui, &s, s.button, 10);
    CHECK(ui.tip_id != 0u && ui.tip_time < UI_TIP_DELAY);
    const Uint32 plain = uit_frame(&ui, &s, &after);   /* hot and in focus, no tip yet */
    CHECK(after.tip_box.w == 0.0f);
    uit_rest(&ui, &s, s.button, 40);
    CHECK(ui.tip_time >= UI_TIP_DELAY);
    CHECK(uit_frame(&ui, &s, &after) > plain);
    CHECK(SDL_strcmp(after.tip_text, "Starts it.") == 0);
    CHECK(after.tip_box.x == s.button.x && after.tip_box.y == s.button.y);
    /* To the slider: the clock starts again for its tip. */
    UiInput in = uit_pointer(s.slider.x + 10.0f, s.slider.y + s.slider.h * 0.5f, false);
    uit_tick(&ui, &s, &in);
    CHECK(ui.tip_time == 0.0f);
    /* Held (pressed on its label, not its track): no tip however long. */
    in.held = true;
    for (int i = 0; i < 60; i++) uit_tick(&ui, &s, &in);
    CHECK(ui.tip_id == 0u);
    /* The keys: the focus walked to GO, the pointer parked; its tip shows. */
    in = uit_pointer(1500.0f, 900.0f, false);
    uit_tick(&ui, &s, &in);
    UiInput keys = in;
    keys.nav_y = 1;
    uit_tick(&ui, &s, &keys);   /* from the slider (in focus since it was pressed) down to GO */
    for (int i = 0; i < 40; i++) uit_tick(&ui, &s, &in);
    CHECK(ui.focus == ui_id(&ui, "GO"));
    CHECK(ui.tip_id == ui_id(&ui, "Starts it.") && ui.tip_time >= UI_TIP_DELAY);
}

static void test_more(void)
{
    Ui ui, after;
    ui_init(&ui, NULL);
    UitState s = { 0 };
    UiInput none;
    SDL_zero(none);
    uit_tick(&ui, &s, &none);
    CHECK(!s.section_rows && !ui_more_is_open(&ui, "THE MATHS"));
    /* The section's row is the panel's last: below SWING. */
    const float y = s.value.y + s.value.h + ui.style.row_gap + ui.style.text_body;
    UiInput in = uit_pointer(UIT_X + 60.0f, y, false);
    uit_tick(&ui, &s, &in);
    in.held = true;
    uit_tick(&ui, &s, &in);
    in.held = false;
    uit_tick(&ui, &s, &in);
    CHECK(ui_more_is_open(&ui, "THE MATHS") && s.section_rows);
    (void)uit_frame(&ui, &s, &after);
    CHECK(ui_more_is_open(&after, "THE MATHS"));
    in.held = true;
    uit_tick(&ui, &s, &in);
    in.held = false;
    uit_tick(&ui, &s, &in);
    CHECK(!ui_more_is_open(&ui, "THE MATHS"));
    /* From the code, and the table full. */
    ui_more_set(&ui, "THE MATHS", true);
    CHECK(ui_more_is_open(&ui, "THE MATHS"));
    char name[16];
    for (int i = 0; i < UI_MAX_MORE; i++) {
        SDL_snprintf(name, sizeof name, "S%d", i);
        ui_more_set(&ui, name, true);
    }
    CHECK(!ui_more_is_open(&ui, "THE MATHS") && ui_more_is_open(&ui, "S0") && ui_more_is_open(&ui, "S15"));
}

static void test_spotlight(void)
{
    static const char *const NAMES[3] = { "GO", "SWING", "PANEL" };
    for (int k = 0; k < 3; k++) {
        Ui ui;
        ui_init(&ui, NULL);
        UitState s = { 0 };
        UiInput none;
        SDL_zero(none);
        ui_begin(&ui, NULL, &none, UIT_DT);
        ui_spotlight(&ui, NAMES[k]);
        uit_hud(&ui, &s);
        UiRect box;
        CHECK(ui_spotlight_box(&ui, &box));
        if (k == 0) CHECK(box.x == s.button.x && box.y == s.button.y && box.w == s.button.w);
        if (k == 1) CHECK(box.x == s.value.x && box.y == s.value.y);
        if (k == 2) CHECK(box.x == UIT_X && box.y == UIT_Y && box.w == UIT_W);
        ui_end(&ui);
        /* Drawn: more than without the light. */
        Ui plain = ui;
        renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
        ui_begin(&plain, &g_uit_r, NULL, 0.0f);
        uit_hud(&plain, &s);
        ui_end(&plain);
        Uint32 without = 0, with = 0;
        (void)renderer_collected(&g_uit_r, &without);
        Ui lit = ui;
        renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
        ui_begin(&lit, &g_uit_r, NULL, 0.0f);
        ui_spotlight(&lit, NAMES[k]);
        uit_hud(&lit, &s);
        ui_end(&lit);
        (void)renderer_collected(&g_uit_r, &with);
        CHECK(with > without);
    }
    Ui ui;
    ui_init(&ui, NULL);
    UitState s = { 0 };
    UiInput none;
    SDL_zero(none);
    ui_begin(&ui, NULL, &none, UIT_DT);
    ui_spotlight(&ui, NULL);
    uit_hud(&ui, &s);
    CHECK(!ui_spotlight_box(&ui, NULL));
    ui_end(&ui);
}

/* One pass with the card after the panel, lighting 'lit'; the card's box. */
static UiCoachAct uit_coach(Ui *ui, UitState *s, const UiInput *in, const char *lit, float x, UiRect *card, UiRect *close)
{
    ui_begin(ui, NULL, in, UIT_DT);
    ui_spotlight(ui, lit);
    ui_panel_begin_at(ui, vec2(x, UIT_Y), UIT_W, "PANEL");
    if (ui_button(ui, "GO")) s->clicks++;
    s->button = ui_last_box(ui);
    ui_panel_end(ui);
    const UiCoach c = { .title = "Look here", .text = "This is a button.", .task = "press GO.", .step = 1, .steps = 3 };
    const UiCoachAct act = ui_coach(ui, &c);
    *close = ui_last_box(ui);   /* the card's last piece: END TOUR */
    *card = ui->taken[ui->taken_count - 1];
    ui_end(ui);
    return act;
}

static void test_coach(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UitState s = { 0 };
    UiInput none;
    SDL_zero(none);
    UiRect card, close;
    for (int i = 0; i < 3; i++) (void)uit_coach(&ui, &s, &none, "GO", UIT_X, &card, &close);
    CHECK(card.x > s.button.x + s.button.w);             /* to the right of the lit-up button */
    CHECK(ui.coach_height > 0.0f && SDL_fabsf(card.h - ui.coach_height) < 0.5f);
    const float far = (float)GAME_WIDTH - UIT_W - 20.0f;  /* a panel at the right edge: the card on its left */
    for (int i = 0; i < 3; i++) (void)uit_coach(&ui, &s, &none, "GO", far, &card, &close);
    CHECK(card.x + card.w < s.button.x);
    /* END TOUR, clicked. */
    for (int i = 0; i < 30; i++) (void)uit_coach(&ui, &s, &none, "GO", UIT_X, &card, &close);
    UiInput in = uit_pointer(close.x + close.w * 0.5f - 100.0f, close.y + close.h * 0.5f, false);
    (void)uit_coach(&ui, &s, &in, "GO", UIT_X, &card, &close);
    in.pointer_x += 100.0f;
    (void)uit_coach(&ui, &s, &in, "GO", UIT_X, &card, &close);
    in.held = true;
    (void)uit_coach(&ui, &s, &in, "GO", UIT_X, &card, &close);
    in.held = false;
    CHECK(uit_coach(&ui, &s, &in, "GO", UIT_X, &card, &close) == UI_COACH_CLOSE);
    CHECK(s.clicks == 0);
    /* The frame's pass: nothing returned. */
    Ui copy = ui;
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&copy, &g_uit_r, NULL, 0.0f);
    const UiCoach c = { .title = "Look here", .text = "This is a button.", .step = 3, .steps = 3 };
    CHECK(ui_coach(&copy, &c) == UI_COACH_NONE);
    ui_end(&copy);
}

static void test_card_button(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UiRect plain = { 0 }, tall = { 0 };
    int clicks = 0;
    UiInput in;
    SDL_zero(in);
    for (int tick = 0; tick < 6; tick++) {
        ui_begin(&ui, NULL, &in, UIT_DT);
        ui_panel_begin_at(&ui, vec2(UIT_X, UIT_Y), UIT_W, NULL);
        if (ui_card_button(&ui, "ONE", NULL, NULL, false)) clicks++;
        plain = ui_last_box(&ui);
        (void)ui_card_button(&ui, "TWO", "A line of smaller words under the title.", "NEW", true);
        tall = ui_last_box(&ui);
        ui_panel_end(&ui);
        ui_end(&ui);
        in = uit_pointer(plain.x + plain.w * 0.5f + (tick < 2 ? (float)(tick * 60) : 60.0f), plain.y + plain.h * 0.5f,
                         tick == 3);
    }
    CHECK(clicks == 1);
    CHECK(tall.h > plain.h && tall.y >= plain.y + plain.h);
    /* Just after a titled panel opens (movable or not): its title row, not the rule under it. */
    ui_begin(&ui, NULL, &in, UIT_DT);
    ui_panel_begin_at(&ui, vec2(UIT_X, UIT_Y), UIT_W, "TITLE");
    const UiRect title = ui_last_box(&ui);
    ui_panel_end(&ui);
    UiPanelPlace place = { 0 };
    (void)ui_panel_begin_movable(&ui, &place, HUD_TOP_LEFT, 600.0f, 100.0f, UIT_W, "MOVABLE");
    const UiRect handle = ui_last_box(&ui);
    ui_panel_end(&ui);
    ui_end(&ui);
    CHECK(title.h >= ui.style.text_heading && handle.h >= ui.style.text_heading);
}

/* A frame at a small size keeps lines a unit thick (a toggle's box at size 0.5). */
static void test_thin_frames(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    ui_set_scale(&ui, 0.5f);
    bool on = false;
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    ui_panel_begin_at(&ui, vec2(UIT_X, UIT_Y), UIT_W, NULL);
    (void)ui_toggle(&ui, "SWITCH", &on);
    ui_panel_end(&ui);
    ui_end(&ui);
    Uint32 count = 0;
    const Vertex *v = renderer_collected(&g_uit_r, &count);
    float thinnest = 1e9f;
    for (Uint32 i = 0; v != NULL && i + 5 < count; i += 6) {   /* each box is two triangles: its extent from six vertices */
        float x0 = v[i].x, x1 = x0, y0 = v[i].y, y1 = y0;
        for (Uint32 k = 1; k < 6; k++) {
            x0 = SDL_min(x0, v[i + k].x); x1 = SDL_max(x1, v[i + k].x);
            y0 = SDL_min(y0, v[i + k].y); y1 = SDL_max(y1, v[i + k].y);
        }
        const float side = SDL_min(x1 - x0, y1 - y0);
        if (side > 0.0f) thinnest = SDL_min(thinnest, side);
    }
    CHECK(thinnest >= 0.999f);
}

int main(void)
{
    test_thin_frames();
    test_tip();
    test_more();
    test_spotlight();
    test_coach();
    test_card_button();
    return test_finish();
}
