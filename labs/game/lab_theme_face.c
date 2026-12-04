/* =============================================================================
 * game/lab_theme_face.c: the THEME FACE lab: every screen's words in the
 * theme's face and layer (ui/theme.h, engine 0.56)
 *
 * What it shows: one screen's worth of words, drawn the ways the engine's
 * screens draw them: a heading and menu rows made as a screen's table makes
 * its parts (ui/screen_layout.h's screen_part, which takes the theme's face
 * and layer), a score table and a DEMO label drawn as a screen draws its own
 * words (screen_text); the rows are a real Menu (ui/menu.h's menu_draw), so
 * the theme's way of marking the selected row shows too. FIRE steps the
 * theme through six looks: the arcade's display face in the bloomed scene,
 * the round face, the reading face on the interface layer, the real font
 * on the interface layer (semibold headings), and the two whole looks the
 * engine ships: ui_theme_neon (the arcade: pulsing chevrons) and
 * ui_theme_defaults (the holographic HUD: a faceted frame, row numbers, a
 * triangle and a slow scan line on the selected row). Everything on the
 * page changes together: no part is restyled one by one.
 *
 * The state's rules are the labs' (game/lab_hello.c). The theme in use is
 * the engine's one static copy; the lab sets its look only while it draws
 * and puts the one before back, so leaving the lab leaves nothing changed.
 *
 * The draw makes a copy of the theme in use, changes only its face,
 * heading face and layer to the state's look (or, for the last two looks,
 * takes a whole preset), sets it (ui_theme_set), draws the page, and sets
 * the copy back. The page is drawn exactly as the
 * engine's screens draw: parts from screen_part, drawn with
 * screen_words_draw; a screen's own words with screen_text.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render/layer.h"   /* renderer_set_layer: the menu in the theme's layer */
#include "ui/menu.h"
#include "ui/screen_layout.h"
#include "ui/theme.h"

enum { LAB_THEME_FACE_LOOKS = 6 };

typedef struct LabThemeFace {
    int look;      /* which of the LAB_THEME_FACE_LOOKS looks the theme has */
    int presses;   /* how many times FIRE changed it (the tests read it) */
} LabThemeFace;

/* Starts the lab on its first look: the display face in the scene. */
static void lab_theme_face_start(LabThemeFace *s, Uint64 seed);

/* One tick: FIRE goes on to the next look. */
static void lab_theme_face_update(LabThemeFace *s, const LabTick *t);

/* The page of words, in the state's look. */
static void lab_theme_face_draw(const LabThemeFace *s, Renderer *r, float alpha, float time);

/* Taps FIRE every two seconds. */
static void lab_theme_face_bot(const LabThemeFace *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units. */
static const float HEADING_Y    = 170.0f;   /* the heading's top */
static const float HEADING_SIZE = 72.0f;
static const float MENU_X       = 560.0f;   /* the menu's rows: their middle line, top, size and spacing */
static const float MENU_TOP     = 360.0f;
static const float MENU_SIZE    = 34.0f;
static const float MENU_STEP    = 56.0f;
static const float TABLE_X      = 1180.0f;  /* the score table: its left edge (the rank's right edge), top ... */
static const float TABLE_TOP    = 360.0f;
static const float TABLE_SIZE   = 28.0f;
static const float TABLE_STEP   = 46.0f;
static const float SCORE_X      = 1620.0f;  /* ... and the scores' right edge */
static const float DEMO_Y       = 880.0f;   /* the DEMO label's top */
static const float DEMO_SIZE    = 30.0f;
static const float HELP_Y       = 980.0f;
static const float HELP_SIZE    = 22.0f;

/* The looks: their names; the first four's faces and layers (the last two
 * are whole presets: LOOK_NEON and LOOK_HOLO). */
enum { LOOK_FACES_ONLY = 4, LOOK_NEON = 4, LOOK_HOLO = 5 };
static const char *const LOOK_NAMES[LAB_THEME_FACE_LOOKS] = {
    "DISPLAY FACE, IN THE SCENE", "ROUND FACE, IN THE SCENE", "READING FACE, INTERFACE LAYER",
    "REAL FONT, INTERFACE LAYER", "UI_THEME_NEON: THE ARCADE", "UI_THEME_DEFAULTS: THE HOLOGRAPHIC HUD",
};
static const MenuFace LOOK_FACES[LOOK_FACES_ONLY] = {
    MENU_FACE_DISPLAY, MENU_FACE_ROUND, MENU_FACE_READING, MENU_FACE_REAL,
};
static const MenuFace LOOK_HEADINGS[LOOK_FACES_ONLY] = {
    MENU_FACE_DISPLAY, MENU_FACE_ROUND, MENU_FACE_READING, MENU_FACE_REAL_BOLD,
};
static const RenderLayer LOOK_LAYERS[LOOK_FACES_ONLY] = {
    RENDER_LAYER_SCENE, RENDER_LAYER_SCENE, RENDER_LAYER_UI, RENDER_LAYER_UI,
};

static void lab_theme_face_start(LabThemeFace *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->look = 0;
}

static void lab_theme_face_update(LabThemeFace *s, const LabTick *t)
{
    if (!input_pressed(t->in, ACTION_FIRE)) return;
    s->look = (s->look + 1) % LAB_THEME_FACE_LOOKS;
    s->presses++;
}

/* The heading, made as a screen's table makes it, and the menu's rows: a
 * real Menu in the theme's face and layer, drawn by menu_draw (the theme's
 * selected-row marks, frame and numbers with it). */
static void draw_parts(Renderer *r, float time)
{
    const ScreenPart heading = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, HEADING_Y), HEADING_SIZE);
    screen_words_draw(r, &heading.words, "THEME FACE", vec2((float)GAME_WIDTH * 0.5f, HEADING_Y), HEADING_SIZE,
                      FONT_ALIGN_CENTER, 1.0f);
    static const MenuItemView ROWS[] = { { .label = "PLAY" }, { .label = "HOW TO PLAY" }, { .label = "HIGH SCORES" },
                                         { .label = "SETTINGS" }, { .label = "QUIT" } };
    Menu m;
    SDL_memset(&m, 0, sizeof m);   /* zeroed, as ui/menu.h asks: no stray sizes from the stack */
    menu_init(&m, (int)SDL_arraysize(ROWS), 0);
    m.x = MENU_X;
    m.face = ui_theme()->face;
    m.text_size = MENU_SIZE;
    m.row_height = MENU_STEP;
    const RenderLayer before = renderer_layer(r);
    if (ui_theme()->layer != before) renderer_set_layer(r, ui_theme()->layer);
    menu_draw(&m, r, ROWS, MENU_TOP, 0.0f, time);
    if (renderer_layer(r) != before) renderer_set_layer(r, before);
}

/* A score table and the DEMO label, drawn as a screen draws its own words. */
static void draw_own_words(Renderer *r)
{
    const UiTheme *t = ui_theme();
    screen_text(r, "NAME", vec2(TABLE_X + 30.0f, TABLE_TOP - TABLE_STEP), TABLE_SIZE * 0.7f, FONT_ALIGN_LEFT, t->hint);
    screen_text(r, "SCORE", vec2(SCORE_X, TABLE_TOP - TABLE_STEP), TABLE_SIZE * 0.7f, FONT_ALIGN_RIGHT, t->hint);
    static const char *const NAMES[] = { "ADA", "BOB", "CY", "DEE", "EVE" };
    for (int i = 0; i < (int)(sizeof NAMES / sizeof NAMES[0]); i++) {
        char text[16];   /* snprintf never writes past 'sizeof text' bytes */
        const float y = TABLE_TOP + TABLE_STEP * (float)i;
        const Color c = i == 0 ? t->best : t->row;
        snprintf(text, sizeof text, "%d", i + 1);
        screen_text(r, text, vec2(TABLE_X, y), TABLE_SIZE, FONT_ALIGN_RIGHT, c);
        screen_text(r, NAMES[i], vec2(TABLE_X + 30.0f, y), TABLE_SIZE, FONT_ALIGN_LEFT, c);
        snprintf(text, sizeof text, "%07d", 98000 - i * 12345);
        screen_text(r, text, vec2(SCORE_X, y), TABLE_SIZE, FONT_ALIGN_RIGHT, c);
    }
    const float demo_w = screen_text_width("DEMO", DEMO_SIZE);
    const float left = (float)GAME_WIDTH * 0.5f - (demo_w + 24.0f + screen_text_width("PRESS ANY KEY", DEMO_SIZE * 0.6f)) * 0.5f;
    screen_text(r, "DEMO", vec2(left, DEMO_Y), DEMO_SIZE, FONT_ALIGN_LEFT, t->heading);
    screen_text(r, "PRESS ANY KEY", vec2(left + demo_w + 24.0f, DEMO_Y + DEMO_SIZE * 0.2f), DEMO_SIZE * 0.6f,
                FONT_ALIGN_LEFT, t->subtitle);
}

static void lab_theme_face_draw(const LabThemeFace *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    const UiTheme before = *ui_theme();   /* a copy: put back after the page */
    UiTheme look = before;
    const int k = SDL_clamp(s->look, 0, LAB_THEME_FACE_LOOKS - 1);
    if (k == LOOK_NEON) {
        ui_theme_neon(&look);
    } else if (k == LOOK_HOLO) {
        ui_theme_defaults(&look);
    } else {
        look.face = LOOK_FACES[k];
        look.heading_face = LOOK_HEADINGS[k];
        look.layer = LOOK_LAYERS[k];
    }
    ui_theme_set(&look);
    draw_parts(r, time);
    draw_own_words(r);
    ui_theme_set(&before);
    char help[96];
    snprintf(help, sizeof help, "FIRE: THE NEXT LOOK.  NOW: %s", LOOK_NAMES[k]);
    font_draw_text(r, help, vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, before.hint);
}

static void lab_theme_face_bot(const LabThemeFace *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 120) < 3;   /* a short tap every two seconds */
}

/* THEME FACE: FIRE steps the look round its six; drawing leaves the
 * theme in use as it was. */
static void lab_theme_face_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("theme_face"), 1, LAB_TEST_TICKS);
    const LabThemeFace *s = LAB_AS(LabThemeFace, &run.state);
    CHECK(s->presses == (LAB_TEST_TICKS + 119) / 120 && s->look == s->presses % LAB_THEME_FACE_LOOKS);
    const UiTheme before = *ui_theme();
    (void)draw_lab(lab_find("theme_face"), &run.state);
    CHECK(ui_theme()->face == before.face && ui_theme()->layer == before.layer);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(theme_face, LabThemeFace, "THEME FACE", "EVERY SCREEN'S WORDS IN THE THEME'S FACE AND LAYER. FIRE: THE NEXT LOOK", "ui", lab_theme_face_check);
