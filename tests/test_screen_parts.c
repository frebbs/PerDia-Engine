/* =============================================================================
 * tests/test_screen_parts.c: the parts every screen's table shares beyond
 * the title's (ui/screen_layout.h): the VEIL and the PANEL, a backdrop
 * drawn in code, the colour roles and a part's opacity, a drawing made for
 * one box shown in another (screen_fit_begin), a menu whose rows are in
 * the real font (ui/menu.h), the theme's face and layer for every
 * screen's words (screen_part, screen_text), and a menu's rows as a game
 * sees them: where each is (screen_layout_rows, screen_menu_rows), a row
 * whose words the game draws (ScreenContent.draw_row) and a screen's own
 * chosen colour and marker (a MENU part's 'look')
 *
 * Headless: everything is drawn into a collecting renderer and the
 * vertices are looked at. The table itself and the title's parts are
 * tests/test_title.c; each screen's own table tests/test_screens_menus.c and
 * tests/test_screens_pages.c.
 * ============================================================================= */

#include "screen_test.h"

#include "core/tuning.h"   /* tune.holo_*: the holographic menu's numbers */
#include "render/font.h"
#include "render/neon.h"
#include "render/sdffont.h"
#include "states/screen_tables.h"
#include "ui/theme.h"
#include "ui/ui_backdrop.h"

/* A table with the one part 'p', drawn with content 'c' into st_r; returns the vertex count. */
static Uint32 draw_one(const ScreenPart *p, const ScreenContent *c)
{
    ScreenLayout l;
    screen_layout_clear(&l);
    screen_layout_add(&l, p);
    screen_layout_draw(st_collect(), &l, c);
    return st_collected();
}

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 0.01f;
}

/* ---- The veil and the panel --------------------------------------------------------- */

static void test_veil_and_panel(void)
{
    const ScreenContent c = { .light = 1.0f };
    /* No size: the whole screen, one rectangle, black at half strength. */
    ScreenPart veil = screen_part(SCREEN_PART_VEIL, 0, HUD_TOP_CENTRE, vec2(0.0f, 0.0f), 0.0f);
    CHECK(draw_one(&veil, &c) == 6);
    ScreenBox b = st_bounds(0, 6);
    CHECK(b.x == 0.0f && b.y == 0.0f && b.w == (float)GAME_WIDTH && b.h == (float)GAME_HEIGHT);
    CHECK(st_buffer[0].r == 0.0f && st_buffer[0].a == 0.5f);
    b = screen_part_box(&veil);
    CHECK(b.w == (float)GAME_WIDTH && b.h == (float)GAME_HEIGHT);
    /* A size: its box, round its place; its own colour. */
    veil = screen_part(SCREEN_PART_VEIL, 0, HUD_MIDDLE_LEFT, vec2(300.0f, 40.0f), 0.0f);
    veil.width = 600.0f;
    veil.height = 200.0f;
    veil.words.color = (Color){ 0.1f, 0.2f, 0.3f, 0.8f };
    CHECK(draw_one(&veil, &c) == 6);
    b = st_bounds(0, 6);
    CHECK(near(b.x, 0.0f) && near(b.y, 480.0f) && near(b.w, 600.0f) && near(b.h, 200.0f));
    CHECK(st_buffer[3].g == 0.2f && st_buffer[3].a == 0.8f);
    const ScreenBox box = screen_part_box(&veil);
    CHECK(near(box.x, b.x) && near(box.y, b.y) && near(box.w, b.w) && near(box.h, b.h));

    /* The panel: what neon_panel draws at the part's place, in the role's colour. */
    ScreenPart panel = screen_part(SCREEN_PART_PANEL, 0, HUD_CENTRE, vec2(-100.0f, 50.0f), 0.0f);
    panel.width = 500.0f;
    panel.height = 300.0f;
    panel.pad = 0.9f;
    neon_panel(st_collect(), vec2(860.0f, 590.0f), vec2(500.0f, 300.0f), ui_theme()->subtitle, 0.9f);
    const Uint32 n = st_collected();
    SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
    CHECK(n > 6 && draw_one(&panel, &c) == n && same_bytes(st_reference, st_buffer, n * sizeof st_buffer[0]));
    b = st_bounds(0, n);
    const ScreenBox pb = screen_part_box(&panel);
    CHECK(b.x >= pb.x - 30.0f && b.x + b.w <= pb.x + pb.w + 30.0f && b.y >= pb.y - 30.0f && b.y + b.h <= pb.y + pb.h + 30.0f);
    /* A layer of its own: the vertices land there, and the scene is in force again. */
    panel.words.layer = RENDER_LAYER_UI;
    CHECK(draw_one(&panel, &c) == n && renderer_layer_vertices(&st_r, RENDER_LAYER_UI) == n && renderer_layer(&st_r) == RENDER_LAYER_SCENE);
}

/* ---- Colours ------------------------------------------------------------------------ */

static void test_roles(void)
{
    ScreenWords w;
    SDL_memset(&w, 0, sizeof w);
    const UiTheme *t = ui_theme();
    w.role = SCREEN_ROLE_WARNING;
    const Color warning = screen_words_color(&w, 1.0f);
    CHECK(same_bytes(&warning, &t->warning, sizeof warning));
    w.role = SCREEN_ROLE_BEST;
    CHECK(screen_words_color(&w, 1.0f).r == t->best.r && screen_words_color(&w, 1.0f).g == t->best.g);
    w.role = SCREEN_ROLE_LETTER;
    CHECK(screen_words_color(&w, 1.0f).b == t->letter.b && screen_words_color(&w, 1.0f).a == t->letter.a);
    /* An opacity of the part's own: the role's colour, that see-through; then the light, on the colour alone. */
    w.role = SCREEN_ROLE_HINT;
    w.alpha = 0.8f;
    CHECK(screen_words_color(&w, 1.0f).a == 0.8f && screen_words_color(&w, 1.0f).r == t->hint.r);
    w.lit = true;
    CHECK(screen_words_color(&w, 2.0f).a == 0.8f && screen_words_color(&w, 2.0f).r == t->hint.r * 2.0f);
}

/* ---- A backdrop drawn in code ------------------------------------------------------- */

static void test_code_backdrop(void)
{
    /* The part's picture, at the content's time: exactly what ui_backdrop_draw draws. */
    ScreenPart p = screen_part(SCREEN_PART_BACKDROP, 0, HUD_TOP_LEFT, vec2(0.0f, 0.0f), 0.0f);
    p.backdrop = SCREEN_BACKDROP_CODE;
    static const float TIMES[] = { 0.0f, 3.5f };
    for (int kind = 0; kind < 3; kind++) {
        p.code = kind == 0 ? ui_backdrop_stars(7u) : kind == 1 ? ui_backdrop_grid() : ui_backdrop_nebula(3u);
        for (int k = 0; k < 2; k++) {
            ui_backdrop_draw(st_collect(), &p.code, TIMES[k]);
            const Uint32 n = st_collected();
            SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
            const ScreenContent c = { .light = 1.0f, .time = TIMES[k] };
            CHECK(n > 6 && n <= UI_BACKDROP_MAX_VERTICES && draw_one(&p, &c) == n);
            CHECK(same_bytes(st_reference, st_buffer, n * sizeof st_buffer[0]));
            CHECK(renderer_layer_vertices(&st_r, RENDER_LAYER_SCENE) == n && renderer_layer(&st_r) == RENDER_LAYER_SCENE);
        }
    }
    /* A table with a sky first and a DIM later in the order: two code backdrops, each its own part's. */
    ScreenLayout l;
    screen_layout_clear(&l);
    p.code = ui_backdrop_gradient((Color){ 0.0f, 0.0f, 0.2f, 1.0f }, (Color){ 0.2f, 0.0f, 0.0f, 1.0f });
    screen_layout_add(&l, &p);
    ScreenPart words = screen_part(SCREEN_PART_TEXT, 0, HUD_CENTRE, vec2(0.0f, 0.0f), 40.0f);
    screen_part_set_text(&words, "UNDER THE VEIL");
    screen_layout_add(&l, &words);
    p.code = ui_backdrop_dim(0.6f, 0.0f);
    screen_layout_add(&l, &p);
    const ScreenContent c = { .light = 1.0f, .time = 1.0f };
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 n = st_collected();
    CHECK(n > 12 && renderer_layer_vertices(&st_r, RENDER_LAYER_UI) == 6);   /* the veil: one rectangle in the interface's layer */
    CHECK(renderer_layer(&st_r) == RENDER_LAYER_SCENE);
    const ScreenBox sky = st_bounds(0, 6);
    CHECK(sky.w == (float)GAME_WIDTH && sky.h == (float)GAME_HEIGHT);   /* the sky is drawn first: under the words */
    /* The other two choices still draw what they drew: the game's callback, or nothing. */
    p.backdrop = SCREEN_BACKDROP_NONE;
    CHECK(draw_one(&p, &c) == 0);
    p.backdrop = SCREEN_BACKDROP_GAME;
    CHECK(draw_one(&p, &c) == 0);   /* (no callback in this content) */
}

/* ---- A drawing made for one box, shown in another ----------------------------------- */

/* Something written for the box (400, 300) 600 x 200: a rectangle that fills it and words in it. */
static const ScreenBox MADE = { 400.0f, 300.0f, 600.0f, 200.0f };
static void draw_made(Renderer *r)
{
    renderer_rect(r, vec2(700.0f, 400.0f), 600.0f, 200.0f, (Color){ 0.1f, 0.1f, 0.1f, 1.0f });
    font_draw_text(r, "MADE FOR A BOX", vec2(700.0f, 380.0f), 40.0f, FONT_ALIGN_CENTER, ui_theme()->text);
}

static void test_fit(void)
{
    Renderer *r = st_collect();
    draw_made(r);
    const Uint32 n = st_collected();
    SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);

    /* The same box: nothing is done, bit for bit. */
    r = st_collect();
    ScreenFit fit = screen_fit_begin(r, MADE, MADE);
    CHECK(!fit.on);
    draw_made(r);
    screen_fit_end(r, &fit);
    CHECK(st_collected() == n && same_bytes(st_reference, st_buffer, n * sizeof st_buffer[0]));

    /* The same size somewhere else: every vertex moved by the same step. */
    const ScreenBox moved = { 100.0f, 700.0f, 600.0f, 200.0f };
    r = st_collect();
    fit = screen_fit_begin(r, MADE, moved);
    CHECK(fit.on);
    draw_made(r);
    screen_fit_end(r, &fit);
    CHECK(st_collected() == n);
    for (Uint32 i = 0; i < n; i++) CHECK(near(st_buffer[i].x, st_reference[i].x - 300.0f) && near(st_buffer[i].y, st_reference[i].y + 400.0f));

    /* Half as wide, a quarter as high: scaled by the smaller ratio, about the box's middle. */
    const ScreenBox small = { 1000.0f, 100.0f, 300.0f, 50.0f };
    r = st_collect();
    fit = screen_fit_begin(r, MADE, small);
    draw_made(r);
    screen_fit_end(r, &fit);
    ScreenBox b = st_bounds(0, 6);   /* the rectangle that filled the box */
    CHECK(near(b.w, 150.0f) && near(b.h, 50.0f) && near(b.x + b.w * 0.5f, 1150.0f) && near(b.y, 100.0f));
    b = st_bounds(0, n);
    CHECK(b.x >= small.x && b.x + b.w <= small.x + small.w && b.y >= small.y - 1.0f && b.y + b.h <= small.y + small.h + 1.0f);
    /* The scale that was in force is in force again: the next shape is drawn plain. */
    renderer_rect(r, vec2(50.0f, 50.0f), 20.0f, 20.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    b = st_bounds(n, 6);
    CHECK(near(b.x, 40.0f) && near(b.w, 20.0f));

    /* Inside a frame drawn smaller (a lab's), the fitted drawing lands where the frame puts its box. */
    r = st_collect();
    const RendererScale frame = renderer_push_scale(r, vec2(0.0f, 0.0f), 0.5f);
    fit = screen_fit_begin(r, MADE, moved);
    draw_made(r);
    screen_fit_end(r, &fit);
    renderer_pop_scale(r, frame);
    b = st_bounds(0, 6);
    CHECK(near(b.x, 50.0f) && near(b.y, 350.0f) && near(b.w, 300.0f) && near(b.h, 100.0f));
}

/* ---- A menu in the real font -------------------------------------------------------- */

static void test_menu_real_face(void)
{
    static const MenuItemView ITEMS[3] = { { .label = "Resume" }, { .label = "Sound", .value = "On" }, { .label = "Quit" } };
    static Menu m;
    SDL_memset(&m, 0, sizeof m);
    menu_init(&m, 3, 2);   /* the last row selected: its chevrons come last */
    ScreenLayout l;
    screen_layout_clear(&l);
    ScreenPart part = screen_part(SCREEN_PART_MENU, 0, HUD_TOP_LEFT, vec2(200.0f, 300.0f), 30.0f);
    part.width = 500.0f;
    part.height = 60.0f;
    part.words.face = SCREEN_FACE_REAL_BOLD;
    part.words.layer = RENDER_LAYER_UI;
    screen_layout_add(&l, &part);
    CHECK(screen_layout_place_menu(&l, &m) && m.face == MENU_FACE_REAL_BOLD && m.align == MENU_ALIGN_LEFT && m.x == 200.0f);

    /* The real font draws one quad a letter (a vector word is many strokes): 6 + 5 + 2 + 4 letters, and the chevrons' four lines. */
    const ScreenContent c = { .menu = &m, .items = ITEMS, .light = 1.0f, .time = 0.5f };
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 n = st_collected();
    const Uint32 letters = (6 + 5 + 2 + 4) * 6;
    neon_line(st_collect(), vec2(0.0f, 0.0f), vec2(10.0f, 10.0f), 3.0f, ui_theme()->selected);
    const Uint32 line = st_collected();
    CHECK(n == letters + 4 * line);
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(renderer_layer_vertices(&st_r, RENDER_LAYER_UI) == n && renderer_layer(&st_r) == RENDER_LAYER_SCENE);   /* crisp: after the bloom */

    /* The rows are where a vector menu's would be: the valued row's ends, the plain rows from x. */
    const ScreenBox sound = st_bounds(6 * 6, (5 + 2) * 6);
    CHECK(sound.x >= 200.0f - 4.0f && sound.x < 215.0f && sound.x + sound.w > 680.0f && sound.x + sound.w <= 704.0f);
    CHECK(sound.y > 360.0f - 12.0f && sound.y + sound.h < 360.0f + 30.0f + 14.0f);
    /* The chevrons stand either side of the selected row's words, as wide as the real font makes them. */
    const float wide = sdffont_text_width(SDFFONT_SEMIBOLD, "Quit", 30.0f, 0);
    const ScreenBox quit = st_bounds((6 + 5 + 2) * 6, 4 * 6);
    const ScreenBox chevrons = st_bounds(letters, 4 * line);
    CHECK(wide > 20.0f && quit.w > wide - 8.0f && quit.w < wide + 30.0f);   /* (a letter's quad has a margin round its ink) */
    CHECK(chevrons.x < quit.x && chevrons.x + chevrons.w > quit.x + quit.w);
    CHECK(near(chevrons.x + chevrons.w * 0.5f, 200.0f + wide * 0.5f));   /* centred on the words' middle */

    /* The regular weight measures differently; the vector faces are as they were (a zeroed face is the display one: test_title.c). */
    m.face = MENU_FACE_REAL;
    menu_draw(&m, st_collect(), ITEMS, 300.0f, 500.0f, 0.5f);
    CHECK(st_collected() == n);
    m.face = MENU_FACE_ROUND;
    menu_draw(&m, st_collect(), ITEMS, 300.0f, 500.0f, 0.5f);
    CHECK(st_collected() > n);
}

/* ---- Every screen's default table ---------------------------------------------------- */

static void test_default_tables(void)
{
    static void (*const MAKE[])(ScreenLayout *) = { launch_layout_default, pause_layout_default, settings_layout_default, access_layout_default,
                                                    controls_layout_default, howto_layout_default, hiscores_layout_default,
                                                    achievements_layout_default, name_entry_layout_default };
    static const bool HAS_MENU[] = { true, true, true, true, true, false, false, false, false };
    for (int k = 0; k < (int)SDL_arraysize(MAKE); k++) {
        ScreenLayout l;
        SDL_memset(&l, 0xff, sizeof l);   /* rubbish first: the function clears the table itself */
        MAKE[k](&l);
        CHECK(l.count >= 4 && l.count < SCREEN_PARTS_MAX);   /* room left for a game's own parts */
        CHECK((screen_layout_find(&l, SCREEN_PART_MENU, -1) >= 0) == HAS_MENU[k]);
        CHECK(screen_layout_find(&l, SCREEN_PART_HEADING, -1) >= 0);
        int menus = 0;
        for (int i = 0; i < l.count; i++) menus += l.parts[i].kind == SCREEN_PART_MENU ? 1 : 0;
        CHECK(menus <= 1);
    }
    /* The pause menu has no backdrop of its own (the game is under it); the others open with one. */
    ScreenLayout l;
    pause_layout_default(&l);
    CHECK(l.parts[0].kind == SCREEN_PART_VEIL && l.parts[1].kind == SCREEN_PART_PANEL && screen_layout_find(&l, SCREEN_PART_BACKDROP, -1) < 0);
    howto_layout_default(&l);
    CHECK(l.parts[0].kind == SCREEN_PART_BACKDROP && l.parts[1].kind == SCREEN_PART_VEIL);
    /* A screen's own kinds are found by their names. */
    CHECK(screen_layout_part(&l, (ScreenPartKind)HOWTO_PART_ROWS, -1) != NULL && screen_layout_part(&l, (ScreenPartKind)HOWTO_PART_DOTS, -1) != NULL);
    hiscores_layout_default(&l);
    CHECK(screen_layout_part(&l, (ScreenPartKind)HISCORES_PART_TABLE, -1) != NULL && screen_layout_find(&l, SCREEN_PART_TEXT, HISCORES_TEXT_DATE) >= 0);
    name_entry_layout_default(&l);
    const ScreenPart *prompt = screen_layout_part(&l, SCREEN_PART_TEXT, NAME_ENTRY_TEXT_PROMPT);
    CHECK(prompt != NULL && prompt->text[0] != '\0');   /* words of its own */
}

/* The theme's face and layer: in the neon look every part and screen_text
 * draw exactly what the vector font draws, in the scene; with the real font
 * on the interface layer, a new part's words and screen_text follow it. */
static void test_theme_face(void)
{
    UiTheme neon;
    ui_theme_neon(&neon);
    ui_theme_set(&neon);   /* the arcade look (NULL would give the game's hook again) */
    ScreenPart heading = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, 100.0f), 60.0f);
    CHECK(heading.words.face == SCREEN_FACE_DISPLAY && heading.words.layer == RENDER_LAYER_SCENE);
    const Color c = { 1.0f, 0.5f, 0.2f, 1.0f };
    font_draw_text(st_collect(), "SCORE 123", vec2(400.0f, 300.0f), 28.0f, FONT_ALIGN_RIGHT, c);
    const Uint32 vector_n = st_collected();
    screen_text(st_collect(), "SCORE 123", vec2(400.0f, 300.0f), 28.0f, FONT_ALIGN_RIGHT, c);
    CHECK(st_collected() == vector_n && screen_text_width("SCORE 123", 28.0f) == font_text_width("SCORE 123", 28.0f));

    UiTheme t = *ui_theme();   /* a copy, changed and set */
    t.face = MENU_FACE_REAL;
    t.heading_face = MENU_FACE_REAL_BOLD;
    t.layer = RENDER_LAYER_UI;
    ui_theme_set(&t);
    heading = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, 100.0f), 60.0f);
    const ScreenPart text = screen_part(SCREEN_PART_TEXT, 0, HUD_TOP_CENTRE, vec2(0.0f, 200.0f), 30.0f);
    const ScreenPart veil = screen_part(SCREEN_PART_VEIL, 0, HUD_CENTRE, vec2(0.0f, 0.0f), 0.0f);
    CHECK(heading.words.face == SCREEN_FACE_REAL_BOLD && text.words.face == SCREEN_FACE_REAL);
    CHECK(heading.words.layer == RENDER_LAYER_UI && text.words.layer == RENDER_LAYER_UI);
    CHECK(veil.words.face == SCREEN_FACE_DISPLAY && veil.words.layer == RENDER_LAYER_SCENE);   /* no words: untouched */
    /* The real font: one quad a letter (8 letters, the space none), on the interface layer, the scene's put back. */
    screen_text(st_collect(), "SCORE 123", vec2(400.0f, 300.0f), 28.0f, FONT_ALIGN_RIGHT, c);
    CHECK(st_collected() == 8u * 6u);
    CHECK(renderer_layer_vertices(&st_r, RENDER_LAYER_UI) == 8u * 6u && renderer_layer(&st_r) == RENDER_LAYER_SCENE);
    CHECK(screen_text_width("SCORE 123", 28.0f) == sdffont_text_width(SDFFONT_REGULAR, "SCORE 123", 28.0f, 0));
    ui_theme_set(&neon);
}

/* The holographic look (the engine's default theme): the words in the real
 * font on the interface layer; a menu framed, numbered and marked, with
 * nothing that pulses; a heading between two strokes; a faceted panel. */
static void test_holo_look(void)
{
    UiTheme holo;
    ui_theme_defaults(&holo);
    ui_theme_set(&holo);
    const ScreenPart heading = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, 100.0f), 60.0f);
    CHECK(heading.words.face == SCREEN_FACE_REAL_BOLD && heading.words.layer == RENDER_LAYER_UI);

    /* A title-like menu: three plain rows in a 620-wide block, the second selected. */
    static const MenuItemView ITEMS[3] = { { .label = "PLAY" }, { .label = "SETTINGS" }, { .label = "QUIT" } };
    static Menu m;
    SDL_memset(&m, 0, sizeof m);
    menu_init(&m, 3, 1);
    m.face = MENU_FACE_REAL;
    m.row_height = 66.0f;
    menu_draw(&m, st_collect(), ITEMS, 400.0f, 620.0f, 0.3f);
    const Uint32 n = st_collected();
    const Uint32 letters = (4 + 8 + 4) * 6, numbers = 3 * 2 * 6;
    CHECK(n > letters + numbers + 8 * 6);   /* the words, 01..03, the frame's eight lines, the marker, the bar, the scan line */
    CHECK(renderer_stats(&st_r).dropped == 0);
    const ScreenBox all = st_bounds(0, n);
    /* The frame stands round the 620-wide block (centred on the screen), the numbers to its left. */
    CHECK(all.x < (float)GAME_WIDTH * 0.5f - 310.0f - tune.holo_number_gap && all.x > (float)GAME_WIDTH * 0.5f - 420.0f);
    CHECK(all.x + all.w > (float)GAME_WIDTH * 0.5f + 310.0f && all.x + all.w < (float)GAME_WIDTH * 0.5f + 360.0f);
    CHECK(all.y < 400.0f && all.y + all.h > menu_row_y(&m, 400.0f, 2) + 30.0f);
    /* Later, the same vertices but the scan line's: the look is calm, only one thin line drifts. */
    SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
    menu_draw(&m, st_collect(), ITEMS, 400.0f, 620.0f, 1.4f);
    CHECK(st_collected() == n);
    Uint32 moved = 0;
    for (Uint32 i = 0; i < n; i++) moved += same_bytes(&st_reference[i], &st_buffer[i], sizeof st_buffer[0]) ? 0u : 1u;
    CHECK(moved > 0 && moved <= 6);
    /* UI_SELECT_BAR: nothing moves at all. */
    UiTheme bar = holo;
    bar.selector = UI_SELECT_BAR;
    ui_theme_set(&bar);
    menu_draw(&m, st_collect(), ITEMS, 400.0f, 620.0f, 0.3f);
    const Uint32 bar_n = st_collected();
    SDL_memcpy(st_reference, st_buffer, bar_n * sizeof st_buffer[0]);
    menu_draw(&m, st_collect(), ITEMS, 400.0f, 620.0f, 2.9f);
    CHECK(bar_n < n && st_collected() == bar_n && same_bytes(st_reference, st_buffer, bar_n * sizeof st_buffer[0]));
    /* No frame and no numbers: the words, the marker, the bar and the scan line only. */
    UiTheme bare = holo;
    bare.frame = UI_FRAME_NONE;
    bare.row_numbers = false;
    ui_theme_set(&bare);
    menu_draw(&m, st_collect(), ITEMS, 400.0f, 620.0f, 0.3f);
    CHECK(st_collected() < n - numbers);

    /* The heading's strokes: two lines more than the words alone. */
    ui_theme_set(&holo);
    ScreenLayout l;
    screen_layout_clear(&l);
    screen_layout_add(&l, &heading);
    const ScreenContent c = { .heading = "PERDIA", .light = 1.0f };
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 with = st_collected();
    UiTheme plain = holo;
    plain.heading_strokes = false;
    ui_theme_set(&plain);
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 without = st_collected();
    CHECK(without == 6u * 6u && with > without);
    const ScreenBox words = st_bounds(0, without);
    screen_layout_draw(st_collect(), &l, &c);
    ui_theme_set(&holo);
    screen_layout_draw(st_collect(), &l, &c);
    const ScreenBox strokes = st_bounds(without, st_collected() - without);
    CHECK(strokes.x < words.x && strokes.x + strokes.w > words.x + words.w);   /* one stroke either side */

    /* The faceted frame: eight lines, inside the box it is given. */
    ui_faceted_frame(st_collect(), vec2(100.0f, 200.0f), vec2(300.0f, 80.0f), 14.0f, 1.5f, holo.line);
    const Uint32 frame_n = st_collected();
    const ScreenBox fb = st_bounds(0, frame_n);
    CHECK(frame_n > 0 && frame_n % 8 == 0);
    CHECK(fb.x > 97.0f && fb.y > 197.0f && fb.x + fb.w < 403.0f && fb.y + fb.h < 283.0f);
    ui_theme_set(&holo);
}


/* ---- A menu's rows, as a game sees and draws them -------------------------------------- */

/* What the callbacks below saw: the rows handed to a row's drawing, and the
 * rows screen_menu_rows gave inside a GAME part. 'static': the callbacks
 * are plain functions with no state of their own. */
static MenuRow mr_seen[SCREEN_ROWS_MAX];
static int     mr_seen_n;
static MenuRow mr_query[SCREEN_ROWS_MAX];
static int     mr_query_n = -1;
static bool    mr_odd_only;   /* the row drawing takes the odd rows only */

/* A row's drawing that draws nothing and says it drew the words (all rows,
 * or the odd ones), remembering what it was handed. */
static bool mr_take_rows(Renderer *r, const MenuRow *row, float time, void *user)
{
    (void)r; (void)time; (void)user;
    if (mr_seen_n < SCREEN_ROWS_MAX) mr_seen[mr_seen_n++] = *row;
    return !mr_odd_only || row->index % 2 == 1;
}
/* One that always leaves the row to the engine. */
static bool mr_leave_rows(Renderer *r, const MenuRow *row, float time, void *user)
{
    (void)r; (void)row; (void)time; (void)user;
    return false;
}
/* A GAME part's drawing that asks for the screen's rows, as a game's GAME_SCREEN_DRAW would. */
static void mr_game_part(Renderer *r, int part_id, ScreenBox box, float time, void *user)
{
    (void)r; (void)part_id; (void)box; (void)time; (void)user;
    mr_query_n = screen_menu_rows(mr_query, SCREEN_ROWS_MAX);
}

static bool mr_same_row(const MenuRow *a, const MenuRow *b)
{
    return a->index == b->index && a->chosen == b->chosen && a->item == b->item && a->left == b->left && a->top == b->top
        && a->width == b->width && a->height == b->height && a->text_at.x == b->text_at.x && a->text_at.y == b->text_at.y
        && a->text_size == b->text_size && a->text_align == b->text_align && a->value_x == b->value_x;
}

static void test_menu_rows(void)
{
    UiTheme neon;   /* the arcade look first (test_holo_look leaves the holographic one in force) */
    ui_theme_neon(&neon);
    ui_theme_set(&neon);
    static const MenuItemView ITEMS[4] = {
        { .label = "PLAY" }, { .label = "VOLUME", .bar = 3, .bar_max = 8 }, { .label = "SOUND", .value = "ON" }, { .label = "QUIT" },
    };
    static Menu m;
    SDL_memset(&m, 0, sizeof m);
    menu_init(&m, 4, 2);
    ScreenLayout l;
    screen_layout_clear(&l);
    ScreenPart game = screen_part(SCREEN_PART_GAME, 5, HUD_CENTRE, vec2(0.0f, 0.0f), 0.0f);
    game.width = 400.0f;
    game.height = 300.0f;
    screen_layout_add(&l, &game);   /* drawn before the menu: what lies under the rows */
    ScreenPart menu = screen_part(SCREEN_PART_MENU, 0, HUD_TOP_CENTRE, vec2(0.0f, 420.0f), 40.0f);
    menu.width = 640.0f;
    menu.height = 70.0f;
    screen_layout_add(&l, &menu);
    CHECK(screen_layout_place_menu(&l, &m));
    ScreenContent c = { .menu = &m, .items = ITEMS, .light = 1.0f, .time = 0.5f, .draw_game = mr_game_part };

    /* The rows: one a menu row, in order, the selected one chosen; each band's middle is that row for the pointer. */
    MenuRow rows[SCREEN_ROWS_MAX];
    const int n = screen_layout_rows(&l, &c, rows, SCREEN_ROWS_MAX);
    REQUIRE(n == 4);
    for (int i = 0; i < n; i++) {
        CHECK(rows[i].index == i && rows[i].chosen == (i == 2) && rows[i].item == &ITEMS[i]);
        CHECK(menu_row_at(&m, rows[i].left + rows[i].width * 0.5f, rows[i].top + rows[i].height * 0.5f) == i);
        CHECK(near(rows[i].width, 640.0f) && near(rows[i].height, 70.0f) && near(rows[i].text_size, 40.0f));
        CHECK(near(rows[i].text_at.y, menu_row_y(&m, m.area_top, i)) && rows[i].text_width > 0.0f);
    }
    CHECK(rows[2].color.r == ui_theme()->selected.r && rows[0].color.r == ui_theme()->item.r);
    CHECK(rows[0].text_align == FONT_ALIGN_CENTER && rows[2].text_align == FONT_ALIGN_LEFT && near(rows[2].value_x, 960.0f + 320.0f));
    CHECK(screen_layout_rows(&l, &c, rows, 2) == 2 && screen_layout_rows(&l, NULL, rows, SCREEN_ROWS_MAX) == 0);

    /* Asked from inside a GAME part's drawing: the same rows; outside a draw: none. */
    CHECK(screen_menu_rows(rows, SCREEN_ROWS_MAX) == 0);
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 plain_n = st_collected();
    SDL_memcpy(st_reference, st_buffer, plain_n * sizeof st_buffer[0]);
    REQUIRE(mr_query_n == n);
    screen_layout_rows(&l, &c, rows, SCREEN_ROWS_MAX);
    for (int i = 0; i < n; i++) CHECK(mr_same_row(&mr_query[i], &rows[i]));
    CHECK(screen_menu_rows(rows, SCREEN_ROWS_MAX) == 0);

    /* A row's drawing that leaves every row to the engine: the same vertices, byte for byte. */
    c.draw_row = mr_leave_rows;
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(st_collected() == plain_n && same_bytes(st_reference, st_buffer, plain_n * sizeof st_buffer[0]));
    /* One that takes the odd rows (the bar and the last): handed every row, in order, as screen_layout_rows has them. */
    c.draw_row = mr_take_rows;
    mr_seen_n = 0;
    mr_odd_only = true;
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 odd_n = st_collected();
    REQUIRE(mr_seen_n == n);
    for (int i = 0; i < n; i++) CHECK(mr_same_row(&mr_seen[i], &rows[i]));
    CHECK(odd_n < plain_n && odd_n > 0);
    /* Every row's words taken and no marker: nothing at all is drawn (the arcade look: the chevrons were the only mark). */
    mr_odd_only = false;
    l.parts[1].look.marker = MENU_MARKER_NONE;
    screen_layout_place_menu(&l, &m);
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(st_collected() == 0);

    /* The screen's own marker and colour. No marker: the chevrons' four lines fewer. */
    c.draw_row = NULL;
    neon_line(st_collect(), vec2(0.0f, 0.0f), vec2(10.0f, 10.0f), 3.0f, ui_theme()->selected);
    const Uint32 line = st_collected();
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(st_collected() == plain_n - 4 * line);
    /* A chosen colour of its own: the chosen row's words and its chevrons take it, the other rows do not. */
    const Color blood = { 0.6f, 0.0f, 0.05f, 1.0f };
    l.parts[1].look.marker = MENU_MARKER_THEME;
    l.parts[1].look.chosen = blood;
    screen_layout_place_menu(&l, &m);
    CHECK(m.look.chosen.r == blood.r && m.look.marker == MENU_MARKER_THEME);
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(st_collected() == plain_n);
    Uint32 recoloured = 0;
    for (Uint32 i = 0; i < plain_n; i++) recoloured += same_bytes(&st_reference[i], &st_buffer[i], sizeof st_buffer[0]) ? 0u : 1u;
    CHECK(recoloured > 4 * line && recoloured < plain_n / 2);   /* the chevrons and "SOUND" (its value keeps the value colour) */
    CHECK(same_bytes(st_reference, st_buffer, sizeof st_buffer[0]));   /* the first row's words: the theme's item colour */
    CHECK(same_bytes(&st_reference[plain_n - 1], &st_buffer[plain_n - 1], sizeof st_buffer[0]));   /* the last row's too */
    l.parts[1].look = (MenuLook){ 0 };
    screen_layout_place_menu(&l, &m);
    screen_layout_draw(st_collect(), &l, &c);
    CHECK(st_collected() == plain_n && same_bytes(st_reference, st_buffer, plain_n * sizeof st_buffer[0]));   /* zero: the theme's */

    /* In the holographic look: the marker NONE drops the triangle, the bar and the scan line; HOLO puts them back
     * in a theme whose own selector is the bar; the rows keep the holographic layout either way. */
    UiTheme holo;
    ui_theme_defaults(&holo);
    holo.selector = UI_SELECT_BAR;
    ui_theme_set(&holo);
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 bar_n = st_collected();
    l.parts[1].look.marker = MENU_MARKER_HOLO;
    screen_layout_place_menu(&l, &m);
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 holo_n = st_collected();
    l.parts[1].look.marker = MENU_MARKER_NONE;
    screen_layout_place_menu(&l, &m);
    screen_layout_draw(st_collect(), &l, &c);
    const Uint32 none_n = st_collected();
    CHECK(none_n == bar_n - 6 && holo_n > bar_n);   /* the bar is one rectangle; HOLO adds the triangle and the scan line */
    CHECK(screen_layout_rows(&l, &c, rows, SCREEN_ROWS_MAX) == n && rows[0].text_align == FONT_ALIGN_LEFT);   /* framed: from the left */
    ui_theme_set(&neon);

#ifndef GAME_SCREEN_ROW_DRAW
    /* A game with no row hook: the engine draws every row. */
    CHECK(!app_screen_draw_row(&st_app, st_collect(), SCREEN_TITLE, &rows[0], 0.0f));
#endif
}

int main(void)
{
    printf("test_screen_parts\n");
    /* The parts' mechanics, checked in the neon arcade look (their sums
     * were written for it), whatever the game's GAME_UI_THEME sets:
     * ui/theme.h. test_holo_look checks the engine's default look. */
    UiTheme neon;
    ui_theme_neon(&neon);
    ui_theme_set(&neon);
    test_veil_and_panel();
    test_roles();
    test_code_backdrop();
    test_fit();
    test_menu_real_face();
    test_default_tables();
    test_theme_face();
    test_holo_look();
    test_menu_rows();
    return test_finish();
}
