/* =============================================================================
 * game/lab_ui_screen.h: the UI SCREEN lab: pins on a world, a screen over
 * it, backdrops, and styles read from text
 *
 * What it shows, all on the interface's pieces (ui/ui.h):
 *   PINS (ui_pin_button). A few bodies circle in 3D while the camera
 *     swings from side to side. Each carries a label pinned to it through
 *     a UiView (render/uiview.h): its name and how far it is. A body that
 *     leaves the picture, or passes behind the camera, becomes an arrow at
 *     the edge. Point at a pin and click, or walk the focus to it and
 *     confirm: the body is PICKED and the readout shows it.
 *   A SCREEN (ui/ui_screen.h). ALT opens an overlay of three pages:
 *     OPTIONS (real controls: they change the scene behind), LOOK (the
 *     interface's style, and what lies behind the screen) and HELP (key
 *     prompts and a wrapped paragraph). ALT again, BACKSPACE or pad B shuts it.
 *   BACKDROPS (ui/ui_backdrop.h). The LOOK page steps through them: the live
 *     world under a dark veil, or a picture made in code that hides it (a
 *     gradient, stars, a grid to the horizon, a nebula).
 *   STYLES FROM TEXT (ui_style_parse). The four looks on the LOOK page are
 *     text files baked into the program (labs/game.cmake): the engine's
 *     neon.style, clean.style and round.style (the vector font's round
 *     face), and the labs' own dusk.style.
 *
 * Everything works with the pointer, with the keys, and with a gamepad
 * alone (the d-pad, A and B).
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns
 * (the Ui's renderer pointer is NULL between passes), zeroed before start.
 *
 * Three parts, as every lab has: start / update (the rules), draw, the bot.
 * The interface is ONE function, lab_pieces, called from the update with
 * the tick's input (the pieces act) and from the draw with the renderer
 * (they draw): the pins, the readout, and last the screen, so it lies over
 * the rest. The screen's three pages are three small functions the screen
 * calls back; they change this lab's own fields through the 'ctx' pointer.
 *
 * The world is a few points on circles and a camera that turns its head:
 * just enough for a pin to be in the picture, off its edge and behind the
 * eye in turn. Its view is a UiView filled from plain numbers
 * (ui_view_perspective); a game hands the pins the view of whichever
 * renderer drew its world.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "states/play_back.h"
#include "ui/ui.h"
#include "ui/ui_screen.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"
#include "game/lab_ui_screen.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/neon.h"
#include "render/uiview.h"
#include "ui/ui_backdrop.h"
#include "baked/lab_style_clean.h"   /* the four looks as text, written by the build (labs/game.cmake) */
#include "baked/lab_style_dusk.h"
#include "baked/lab_style_neon.h"
#include "baked/lab_style_round.h"

/* The lab's four functions (see game/lab.h): static, called through the table LAB_DEFINE registers. */
/* Starts the lab: the neon look, every body with its path, the screen shut. */
static void lab_ui_screen_start(LabUiScreen *s, Uint64 seed);

/* One tick: the bodies and the camera move, ALT opens or shuts the screen, the pieces act. */
static void lab_ui_screen_update(LabUiScreen *s, const LabTick *t);

/* The bodies, their pins and the readout; over them the screen and its backdrop. */
static void lab_ui_screen_draw(const LabUiScreen *s, Renderer *r, float alpha, float time);

/* Opens the screen and uses it with the keys alone (OPTIONS and LOOK on
 * one lap, HELP and LOOK on the next), shuts it with BACK, then points at
 * a pin and clicks it. */
static void lab_ui_screen_bot(const LabUiScreen *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians and screen units. */
static const float ORBIT_RATE   = 0.35f;    /* the bodies' turn at speed 1, radians a second (the innermost) */
static const float SWING_RATE   = 0.25f;    /* how fast the camera looks from side to side */
static const float SWING_REACH  = 0.55f;    /* how far to each side, radians */
static const float EYE_HEIGHT   = 4.0f;     /* the camera above the bodies' plane */
static const float EYE_BACK     = 10.0f;    /* and behind the middle of their circles */
static const float EYE_PITCH    = 0.33f;    /* looking down by this much */
static const float VIEW_FOV     = 1.25f;    /* the view's field across the whole picture */
static const float BODY_SIZE    = 13.0f;    /* a body's ring on the screen */
static const float PATH_WIDTH   = 1.5f;
static const float MARGIN       = 40.0f;    /* the readout's distance from the picture's right edge */
static const float READ_TOP     = 130.0f;   /* and from its top: under the labs' own header, clear of most pins */
static const float READ_WIDTH   = 430.0f;
static const float PAGE_HEIGHT  = 330.0f;   /* the least height of a page of the screen */
static const float DIM_STRENGTH = 0.6f;     /* the veil over the live world */
enum { PATH_PIECES = 64 };                  /* straight pieces of a body's drawn path */

/* The bodies: a name, the radius of its circle, where on it it starts. The
 * last one's circle passes BEHIND the camera. */
static const char *const NAMES[LAB_UI_SCREEN_BODIES] = { "ALDER", "BRINE", "CINDER", "DUNE", "EMBER" };
static const float RADIUS[LAB_UI_SCREEN_BODIES] = { 2.2f, 3.8f, 5.4f, 7.2f, 13.5f };
static const float PHASE[LAB_UI_SCREEN_BODIES]  = { 0.4f, 2.6f, 4.4f, 1.3f, 3.4f };
static const Color BODY_COLORS[LAB_UI_SCREEN_BODIES] = {
    { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.4f, 0.8f, 1.0f }, { 1.0f, 0.8f, 0.3f, 1.0f }, { 0.5f, 1.0f, 0.5f, 1.0f }, { 0.7f, 0.6f, 1.0f, 1.0f },
};
static const Color SKY_TOP    = { 0.0f, 0.0f, 0.015f, 1.0f };
static const Color SKY_BOTTOM = { 0.01f, 0.015f, 0.05f, 1.0f };
static const Color PATH_COLOR = { 0.3f, 0.5f, 0.8f, 0.8f };

/* The looks, in the order of the LOOK page's list. The texts are the
 * program's own constant arrays (baked files): pointers to them are fine
 * in a static table. */
static const char *const STYLE_NAMES[] = { "NEON", "CLEAN", "DUSK", "ROUND" };
static const char *const STYLE_TEXTS[] = { lab_style_neon, lab_style_clean, lab_style_dusk, lab_style_round };
enum { STYLE_COUNT = sizeof STYLE_NAMES / sizeof STYLE_NAMES[0] };   /* bytes of the table / bytes of one pointer */

/* What lies behind the screen, in the order of the LOOK page's stepper. */
static const char *const BACKDROP_NAMES[] = { "THE WORLD, DIMMED", "A GRADIENT", "STARS", "A GRID", "A NEBULA" };
enum { BACKDROP_COUNT = sizeof BACKDROP_NAMES / sizeof BACKDROP_NAMES[0] };

static const UiKeyHelp FOOTER[] = { { "BACKSPACE", "SHUT" }, { "LEFT RIGHT", "CHANGE" }, { "ENTER", "SELECT" } };
enum { FOOTER_COUNT = sizeof FOOTER / sizeof FOOTER[0] };
static const UiKeyHelp HELP_KEYS[] = {
    { "ALT", "OPEN OR SHUT THIS SCREEN" }, { "UP DOWN", "MOVE THE FOCUS" },
    { "LEFT RIGHT", "CHANGE WHAT IS IN FOCUS" }, { "ENTER", "CHOOSE IT" },
    { "POINTER", "POINT AND CLICK ANYTHING" }, { "PAD", "D-PAD - A - B - SHOULDERS" },
};
enum { HELP_KEY_COUNT = sizeof HELP_KEYS / sizeof HELP_KEYS[0] };
static const char HELP_TEXT[] =
    "Every label on a body is a pin: it follows its point of the world through the camera, and turns into an arrow at "
    "the edge when the point leaves the picture or passes behind the eye. Choose a pin to pick its body.\n"
    "This screen is one panel of ordinary pieces. Its pages are functions of the lab, its look is a text file, and "
    "what lies behind it is drawn in code.";

/* ---- The world ---------------------------------------------------------------- */

/* Where body 'i' is when the bodies' common angle is 'orbit': on a circle
 * in the ground plane. The outer ones turn more slowly. */
static DVec3 body_at(int i, float orbit)
{
    const float a = PHASE[i] + orbit * 2.2f / RADIUS[i];
    return dvec3((double)(SDL_cosf(a) * RADIUS[i]), 0.0, (double)(SDL_sinf(a) * RADIUS[i]));
}

/* The camera's view when its clock is at 'swing': behind and above the
 * circles, looking down a little, its head turned left or right. */
static UiView lab_view(float swing)
{
    const float yaw = SDL_sinf(swing * SWING_RATE) * SWING_REACH;
    const float cp = SDL_cosf(EYE_PITCH), sp = SDL_sinf(EYE_PITCH);
    const Vec3 forward = vec3(SDL_sinf(yaw) * cp, -sp, SDL_cosf(yaw) * cp);
    const Vec3 right = vec3(SDL_cosf(yaw), 0.0f, -SDL_sinf(yaw));
    const Vec3 up = vec3_cross(forward, right);
    return ui_view_perspective(dvec3(0.0, (double)EYE_HEIGHT, (double)-EYE_BACK), right, up, forward,
                               ui_view_focal(VIEW_FOV, (float)GAME_WIDTH), 0.1f,
                               vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f));
}

/* UiBackdrop 'index' of the LOOK page. 0 is the veil over the live world. */
static UiBackdrop lab_backdrop(int index)
{
    switch (index) {
    case 1:  return ui_backdrop_gradient((Color){ 0.02f, 0.0f, 0.08f, 1.0f }, (Color){ 0.1f, 0.03f, 0.02f, 1.0f });
    case 2:  return ui_backdrop_stars(7u);
    case 3:  return ui_backdrop_grid();
    case 4:  return ui_backdrop_nebula(3u);
    default: return ui_backdrop_dim(DIM_STRENGTH, 0.0f);
    }
}

/* ---- The interface ------------------------------------------------------------ */

/* The Ui takes look 'index': its text is parsed over the neon look (a file
 * that names every field, or starts with 'base', does not depend on that). */
static void use_style(LabUiScreen *s, int index)
{
    UiStyle style = ui_style_neon();
    if (!ui_style_parse(&style, STYLE_TEXTS[index], NULL, 0)) s->style_errors++;   /* refused: the neon look stays */
    ui_set_style(&s->ui, &style);
    s->style_set = index;
}

static void page_options(Ui *ui, void *ctx)
{
    LabUiScreen *s = ctx;   /* 'void *' turns into any object pointer without a cast in C */
    ui_toggle(ui, "ORBITS", &s->orbits);
    ui_toggle(ui, "EDGE ARROWS", &s->arrows);
    ui_slider(ui, "SPEED", &s->speed, 0.0f, 2.0f, 0.1f);
    ui_stepper(ui, "BODIES", &s->bodies, 1, LAB_UI_SCREEN_BODIES);
    ui_note(ui, "EACH CHANGES THE WORLD BEHIND THIS SCREEN AT ONCE", UI_ROLE_DIM);
}

static void page_look(Ui *ui, void *ctx)
{
    LabUiScreen *s = ctx;
    ui_heading(ui, "STYLE");
    ui_list(ui, STYLE_NAMES, STYLE_COUNT, &s->style);
    if (s->style_errors > 0) ui_note(ui, "A STYLE FILE WAS REFUSED", UI_ROLE_WARN);
    ui_gap(ui, 8.0f);
    ui_heading(ui, "BEHIND THIS SCREEN");
    ui_stepper(ui, "BACKDROP", &s->backdrop, 0, BACKDROP_COUNT - 1);
    ui_note(ui, BACKDROP_NAMES[SDL_clamp(s->backdrop, 0, BACKDROP_COUNT - 1)], UI_ROLE_DIM);
}

static void page_help(Ui *ui, void *ctx)
{
    (void)ctx;   /* this page changes nothing */
    ui_help(ui, HELP_KEYS, HELP_KEY_COUNT, 2, HELP_TEXT);
}

static const UiScreenPage PAGES[] = { { "OPTIONS", page_options }, { "LOOK", page_look }, { "HELP", page_help } };
enum { PAGE_COUNT = sizeof PAGES / sizeof PAGES[0] };

/* The pins: one a body, with its distance from the camera. While the
 * screen is open they only show; shut, they can be chosen. */
static void lab_pins(LabUiScreen *s, const UiView *view, bool open)
{
    Ui *ui = &s->ui;
    ui_set_pin_arrows(ui, s->arrows);
    for (int i = 0; i < s->bodies; i++) {
        const DVec3 at = body_at(i, s->orbit);
        char far[24];   /* snprintf never writes past 'sizeof far' bytes */
        snprintf(far, sizeof far, "%.1f M", dvec3_distance(at, view->eye));
        if (open) {
            ui_pin(ui, view, at, NAMES[i], far);
        } else if (ui_pin_button(ui, view, at, NAMES[i], far)) {
            s->picked = i;
            s->picks++;
        }
    }
}

/* The interface, whole: the pins, the readout, the screen. */
static void lab_pieces(LabUiScreen *s)
{
    Ui *ui = &s->ui;
    const UiView view = lab_view(s->swing);
    const bool open = ui_screen_is_open(&s->screen);
    /* A picture behind the screen hides the world, so its pins go too. */
    const bool hidden = s->screen.shown > 0.0f && s->backdrop != 0;
    if (!hidden) lab_pins(s, &view, open);

    if (!hidden) {
        ui_panel_begin(ui, HUD_TOP_RIGHT, MARGIN, READ_TOP, READ_WIDTH, "PICKED");
        const bool any = s->picked >= 0 && s->picked < s->bodies;
        char text[32];
        ui_value(ui, "BODY", any ? NAMES[s->picked] : "NONE");
        snprintf(text, sizeof text, "%.1f M", any ? (double)RADIUS[s->picked] : 0.0);
        ui_value(ui, "CIRCLE", any ? text : "-");
        ui_row(ui, 2);
        ui_prompt(ui, "ALT", "OPTIONS");
        ui_prompt(ui, "CLICK", "PICK A PIN");
        ui_panel_end(ui);
    }

    const UiBackdrop behind = lab_backdrop(s->backdrop);
    const UiScreenDesc desc = { .title = "SETTINGS", .pages = PAGES, .page_count = PAGE_COUNT, .prompts = FOOTER,
                                .prompt_count = FOOTER_COUNT, .backdrop = &behind, .min_height = PAGE_HEIGHT };
    ui_screen(&s->screen, ui, &desc, s);
}

/* ---- Start, update, draw ------------------------------------------------------ */

static void lab_ui_screen_start(LabUiScreen *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    use_style(s, 0);
    s->orbits = true;
    s->arrows = true;
    s->speed = 1.0f;
    s->bodies = LAB_UI_SCREEN_BODIES;
    s->picked = -1;
}

static void lab_ui_screen_update(LabUiScreen *s, const LabTick *t)
{
    s->prev_orbit = s->orbit;
    s->prev_swing = s->swing;
    s->orbit += ORBIT_RATE * s->speed * t->dt;
    s->swing += t->dt;

    if (input_pressed(t->in, ACTION_ALT)) {
        if (ui_screen_is_open(&s->screen)) {
            ui_screen_close(&s->screen);
        } else {
            ui_screen_open(&s->screen, 0);
            s->opens++;
            lab_emit(t, EVT_LAB_PING, s->opens, (float)GAME_WIDTH * 0.5f);
        }
    }
    /* The tick's pass: no renderer, this tick's input. Every result is
     * applied here, in the update, so the lab replays the same. */
    UiInput in;
    ui_input_from_actions(&in, t->in);
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_pieces(s);
    ui_end(&s->ui);
    if (s->style != s->style_set) use_style(s, SDL_clamp(s->style, 0, STYLE_COUNT - 1));   /* the LOOK page chose another */
}

/* The world's own drawing: a sky, the bodies' paths, the bodies. */
static void draw_world(const LabUiScreen *s, Renderer *r, const UiView *view, float orbit)
{
    const UiBackdrop sky = ui_backdrop_gradient(SKY_TOP, SKY_BOTTOM);
    ui_backdrop_draw(r, &sky, 0.0f);
    for (int i = 0; i < s->bodies; i++) {
        if (s->orbits) {
            Vec2 from = { 0.0f, 0.0f };
            bool have = false;   /* 'from' holds the piece's start: false after a point the camera cannot show */
            for (int k = 0; k <= PATH_PIECES; k++) {
                const float a = (float)k * (2.0f * SDL_PI_F / (float)PATH_PIECES);
                Vec2 to;
                const bool seen = ui_view_project(view, dvec3((double)(SDL_cosf(a) * RADIUS[i]), 0.0, (double)(SDL_sinf(a) * RADIUS[i])), &to, NULL);
                if (seen && have) renderer_line(r, from, to, PATH_WIDTH, PATH_COLOR);
                from = to;
                have = seen;
            }
        }
        Vec2 at;
        if (!ui_view_project(view, body_at(i, orbit), &at, NULL)) continue;   /* behind the camera: its pin says where */
        const bool picked = i == s->picked;
        renderer_glow(r, at, BODY_SIZE * (picked ? 3.4f : 2.2f), color_scale(BODY_COLORS[i], 0.5f));
        neon_ring(r, at, BODY_SIZE, 20, picked ? 4.0f : 2.5f, BODY_COLORS[i]);
    }
}

static void lab_ui_screen_draw(const LabUiScreen *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the lab's own clocks are in its state */
    /* The frame's pass runs on a copy ('s' is const, and the pieces take
     * pointers to what they may change): the copy is also moved to where
     * the world is between the two ticks, so the pins sit on the bodies. */
    LabUiScreen now = *s;
    now.orbit = lerpf(s->prev_orbit, s->orbit, alpha);
    now.swing = lerpf(s->prev_swing, s->swing, alpha);
    const UiView view = lab_view(now.swing);
    draw_world(&now, r, &view, now.orbit);
    ui_begin(&now.ui, r, NULL, 0.0f);
    lab_pieces(&now);
    ui_end(&now.ui);
}

GameBack lab_ui_screen_answer(const LabUiScreen *s)
{
    return ui_screen_is_open(&s->screen) ? GAME_BACK_TO_WORLD : GAME_BACK_PAUSES;
}

/* ---- The bot ------------------------------------------------------------------ */

/* A key the bot taps: held for three ticks from tick 'at' of the lap. */
static bool tap(Uint64 now, Uint64 at)
{
    return now >= at && now < at + 3;
}

/* The even laps: OPTIONS with the keys alone (down to ORBITS and flip it,
 * down twice to SPEED and hold right, down to BODIES and one fewer, up to
 * the tabs again), then LOOK: the second look, and two backdrops on. */
static void bot_lap_options(Input *in, Uint64 at)
{
    const bool down = tap(at, 60) || tap(at, 100) || tap(at, 110) || tap(at, 170)
                   || tap(at, 270) || tap(at, 280) || tap(at, 300) || tap(at, 310) || tap(at, 320);
    const bool up = tap(at, 200) || tap(at, 210) || tap(at, 220) || tap(at, 230);
    const bool right = (at >= 120 && at < 150) || tap(at, 250) || tap(at, 330) || tap(at, 345);   /* 250: the LOOK page */
    in->menu_y = down ? 1.0f : up ? -1.0f : 0.0f;
    in->menu_x = right ? 1.0f : tap(at, 180) ? -1.0f : 0.0f;
    in->down[ACTION_FIRE] = tap(at, 80) || tap(at, 290);   /* ORBITS; the look under the focus */
}

/* The odd laps: across to HELP and a while there, back to LOOK, the fourth
 * look (the round one), and one backdrop back. */
static void bot_lap_help(Input *in, Uint64 at)
{
    const bool down = tap(at, 215) || tap(at, 225) || tap(at, 235) || tap(at, 245) || tap(at, 270);
    in->menu_y = down ? 1.0f : 0.0f;
    in->menu_x = (tap(at, 60) || tap(at, 80)) ? 1.0f : (tap(at, 200) || tap(at, 290)) ? -1.0f : 0.0f;
    in->down[ACTION_FIRE] = tap(at, 255);
}

static void lab_ui_screen_bot(const LabUiScreen *s, Input *in, Uint64 tick)
{
    const Uint64 at = tick % 600;   /* a lap of ten seconds */
    in->down[ACTION_ALT] = tap(at, 20);   /* open: the focus is on the tabs, the OPTIONS page shown */
    if ((tick / 600) % 2 == 0) bot_lap_options(in, at);
    else bot_lap_help(in, at);
    in->down[ACTION_BACK] = tap(at, 400);   /* shut */
    if (at < 440 || at >= 520) return;
    /* The pointer goes to the pin of the first body that is well inside
     * the picture (the bot is handed the state, so it knows where the
     * bodies are) and clicks it. */
    const UiView view = lab_view(s->swing);
    for (int i = 0; i < s->bodies; i++) {
        Vec2 pin;
        if (!ui_view_project(&view, body_at(i, s->orbit), &pin, NULL)) continue;
        if (pin.x < 80.0f || pin.x > (float)GAME_WIDTH - 80.0f || pin.y < 80.0f || pin.y > (float)GAME_HEIGHT - 80.0f) continue;
        in->mouse_seen = true;
        in->mouse_moved = true;
        in->mouse_x = pin.x;
        in->mouse_y = pin.y;
        in->mouse_down[INPUT_MOUSE_LEFT] = at >= 470 && at < 474;
        return;
    }
}

/* UI SCREEN: in its first lap the bot, with the keys alone, opens the
 * screen, flips ORBITS, raises SPEED, takes a body away, turns to LOOK,
 * chooses the second look and steps the backdrop twice, shuts the screen
 * with BACK, and then clicks a pin. The four baked style files parse. */
static void lab_ui_screen_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_screen"), 1, LAB_TEST_TICKS);
    const LabUiScreen *s = LAB_AS(LabUiScreen, &run.state);
    CHECK(s->opens == 1 && !ui_screen_is_open(&s->screen) && s->screen.shown == 0.0f && s->screen.page == 1);
    CHECK(!s->orbits && s->arrows && s->speed > 1.15f && s->bodies == LAB_UI_SCREEN_BODIES - 1);
    CHECK(s->style == 1 && s->style_set == 1 && s->backdrop == 2 && s->style_errors == 0);
    CHECK(s->picks == 1 && s->picked >= 0 && s->picked < s->bodies);
    run_lab(&run, lab_find("ui_screen"), 1, LAB_TEST_TICKS * 2);   /* the second lap: HELP, the fourth look, a backdrop back */
    CHECK(s->opens == 2 && s->style == 3 && s->backdrop == 1 && s->style_errors == 0 && s->picks >= 1);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ui_screen, LabUiScreen, "UI SCREEN", "PINS ON A WORLD - AN OPTIONS SCREEN OVER IT - BACKDROPS - STYLES FROM TEXT. ALT: OPEN", "ui", lab_ui_screen_check);
