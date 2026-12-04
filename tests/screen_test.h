/* =============================================================================
 * tests/screen_test.h: what the tests of the engine's screens share
 * (test_title.c, test_screens_menus.c, test_screens_pages.c, test_screen_parts.c)
 *
 * THE METHOD by which a screen is turned into a table of parts
 * (ui/screen_layout.h) WITHOUT CHANGING IT:
 *   1. Before the screen's code is touched, its test is a RECORDER: on a
 *      zeroed App (st_app: unattended, so no player file is read or
 *      written) it calls the state's 'enter', sets the menus' clock and the
 *      screen's selection for a few fixed CASES, draws the state into a
 *      collecting renderer and prints, for each case, the vertex count, the
 *      run count and st_sums of the vertices (run the test with
 *      PERDIA_SCREEN_RECORD=1 in the environment: it prints the lines to
 *      paste). Those lines, for the starter, are the
 *      test's RECORDED table.
 *   2. The old draw function is copied into the test, word for word, as the
 *      REFERENCE (its file-level names given a prefix, nothing else), and
 *      st_same compares it with the state's draw: the same vertices, BIT
 *      FOR BIT. While the code is still the old code this proves the copy.
 *   3. Then the screen is changed. The test passes when the new draw gives
 *      the reference's vertices bit for bit, in every game the test is
 *      built with, and the recorded numbers where there are any.
 * The recorded sums are compared with a tolerance (st_check_recorded), so
 * the last bit of a sine on another machine's maths library does not
 * change the verdict; the bit for bit comparison is the stricter proof.
 *
 * AND THE TABLE IS A TABLE (st_table_checks, for every screen): the state
 * holds the default table unless the game's GAME_SCREEN_LAYOUT hook changed
 * it; moved as a whole, every part is drawn that much further on (so no
 * part's place is still written into a drawing function); a part of the
 * screen's own kind, given half its box somewhere else, is drawn inside
 * that box; and the pointer's rows are where the menu's rows are drawn.
 *
 * Everything is 'static' in this header: each test (one .c file and this)
 * gets its own copy; 'inline' keeps the compiler quiet about a file that
 * uses only some of the functions. The big things (an App holds the World)
 * live in static memory, never on the stack.
 * ============================================================================= */
#pragma once

#include "test_common.h"

#include <stdlib.h>   /* getenv */
#include <SDL3/SDL.h>
#include "core/app.h"
#include "game/game_info.h"   /* GAME_NAME */
#include "render/layer.h"
#include "states/state.h"
#include "ui/screen_layout.h"
#include "ui/theme.h"   /* st_theme_words: the theme's face and layer */

static App      st_app;      /* zeroed: megabytes */
static Renderer st_r;        /* a collecting renderer for drawing without an App */
static Vertex   st_buffer[RENDERER_MAX_VERTICES];
static Vertex   st_reference[RENDERER_MAX_VERTICES];

/* Starts collecting into st_r (st_buffer) and returns it. */
static inline Renderer *st_collect(void)
{
    renderer_begin_collect(&st_r, st_buffer, RENDERER_MAX_VERTICES);
    return &st_r;
}

/* How many vertices st_r has collected. */
static inline Uint32 st_collected(void)
{
    Uint32 n = 0;
    renderer_collected(&st_r, &n);
    return n;
}

/* The smallest box round vertices [first, first + count) of st_buffer. */
static inline ScreenBox st_bounds(Uint32 first, Uint32 count)
{
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (Uint32 i = first; i < first + count; i++) {
        x0 = SDL_min(x0, st_buffer[i].x);
        y0 = SDL_min(y0, st_buffer[i].y);
        x1 = SDL_max(x1, st_buffer[i].x);
        y1 = SDL_max(y1, st_buffer[i].y);
    }
    const ScreenBox b = { x0, y0, x1 - x0, y1 - y0 };
    return b;
}

/* True if 'b' lies in the picture, give or take 'slack' units. */
static inline bool st_inside(ScreenBox b, float slack)
{
    return b.x >= -slack && b.y >= -slack && b.x + b.w <= (float)GAME_WIDTH + slack && b.y + b.h <= (float)GAME_HEIGHT + slack;
}

/* True if a default table's part has the words screen_part gives it: the
 * theme's face (a heading its heading_face) and layer for a part with
 * words, the display face in the scene for the rest (ui/theme.h). With the
 * engine's own theme: the arcade look everywhere. */
static inline bool st_theme_words(const ScreenPart *p)
{
    const UiTheme *t = ui_theme();
    const ScreenPartKind k = p->kind;
    if (k == SCREEN_PART_HEADING || k == SCREEN_PART_TEXT || k == SCREEN_PART_MENU || k == SCREEN_PART_HINT) {
        return p->words.face == screen_face_of(k == SCREEN_PART_HEADING ? t->heading_face : t->face) && p->words.layer == t->layer;
    }
    return p->words.face == SCREEN_FACE_DISPLAY && p->words.layer == RENDER_LAYER_SCENE;
}

/* ---- The recorded numbers: sums with a tolerance, the same on every machine ---- */

/* Why sums and not a hash (decided 2026-12-04): the recorded numbers were a
 * hash of the vertices with each number rounded first (places to 1/8 unit),
 * meant to survive the last bit of a sine on another machine's maths
 * library. Rounding cannot promise that: a value that lies on a rounding
 * boundary (a place on a 1/16 grid, computed one bit low) rounds one way on
 * one machine and the other way on the next, and the whole hash changes.
 * It happened: PerDia Orbit's launch screen at tick 900 drew one place one
 * bit apart under glibc 2.44's sinf and under macOS's, and the hash
 * recorded on the Mac failed on Linux (with every sinf computed as
 * (float)sin((double)x) the Linux build gave the Mac's hash again).
 * So the recorded numbers are now SUMS, compared with a tolerance: for
 * each of a vertex's eight numbers, the sum over the vertices of that
 * number times a weight between 1 and 2 that depends on the vertex's index
 * (so two vertices that swap places change the sums). A last-bit difference
 * moves a sum by far less than ST_TOLERANCE (computing every sinf in double
 * moved PerDia Orbit's sums by 0.013 at most, over 47 cases); a number moved
 * by one step of the old hash's grid (1/8 unit, 1/1024 of a picture, 1/512
 * of a colour) moves its sum by at least 0.125. The tables were recorded
 * again as sums on 2026-12-04, on Linux, from code whose drawing still gave
 * the hashes recorded from the old code (all but that one case). The bit
 * for bit comparison with the reference (st_same) is still the strict
 * proof on each machine. */
enum { ST_SUMS = 8 };   /* x, y, u, v, r, g, b, a */
#define ST_TOLERANCE 0.1      /* how far a recorded sum may be from today's */
#define ST_FAR       8192.0f  /* a place further off the picture counts as this far */

/* What the recorder printed for one case. vertices == 0: not recorded (a
 * case that shows today's date has no number that lasts). */
typedef struct StRecorded {
    Uint32 vertices, runs;
    double sums[ST_SUMS];
} StRecorded;

/* Vertex i's weight: 1 plus 16 bits of a multiplicative hash of i, as a
 * fraction. Whole-number arithmetic, then an exact division by a power of
 * two: the same double on every machine. */
static inline double st_weight(Uint32 i)
{
    return 1.0 + (double)((i * 2654435761u) >> 16) / 65536.0;
}

/* A place, clamped to +-ST_FAR: where a vertex far off the picture lies does
 * not show, and its float's last bit is worth more than the tolerance. */
static inline double st_place(float p)
{
    return (double)SDL_clamp(p, -ST_FAR, ST_FAR);
}

/* The sums of 'n' vertices into 'out'. Each number is scaled so that one
 * step of the old hash's grid is 1/8: places by 1, picture coordinates by
 * 128, colours by 64. */
static inline void st_sums(const Vertex *v, Uint32 n, double out[ST_SUMS])
{
    for (int s = 0; s < ST_SUMS; s++) out[s] = 0.0;
    for (Uint32 i = 0; i < n; i++) {
        const double w = st_weight(i);
        out[0] += w * st_place(v[i].x);
        out[1] += w * st_place(v[i].y);
        out[2] += w * 128.0 * (double)v[i].u;
        out[3] += w * 128.0 * (double)v[i].v;
        out[4] += w * 64.0 * (double)v[i].r;
        out[5] += w * 64.0 * (double)v[i].g;
        out[6] += w * 64.0 * (double)v[i].b;
        out[7] += w * 64.0 * (double)v[i].a;
    }
}

/* Case 'k' of 'screen' against what was recorded: the counts exactly, the
 * sums within ST_TOLERANCE. With PERDIA_SCREEN_RECORD set it first prints
 * the line to paste into the recorded table; a case that differs says which
 * sums and by how much. 'rec' may be NULL (nothing recorded: print only). */
static inline void st_check_recorded(const char *screen, int k, const Vertex *v, Uint32 n, Uint32 runs, const StRecorded *rec)
{
    double sums[ST_SUMS];
    st_sums(v, n, sums);
    if (getenv("PERDIA_SCREEN_RECORD") != NULL) {
        printf("RECORD %s | %s | %d | { %u, %u, { %.4f, %.4f, %.4f, %.4f, %.4f, %.4f, %.4f, %.4f } },\n", GAME_NAME, screen, k, n, runs,
               sums[0], sums[1], sums[2], sums[3], sums[4], sums[5], sums[6], sums[7]);
    }
    if (rec == NULL) return;
    if (n != rec->vertices || runs != rec->runs) {
        fprintf(stderr, "  %s case %d: %u vertices in %u runs, recorded %u in %u\n", screen, k, n, runs, rec->vertices, rec->runs);
    }
    CHECK(n == rec->vertices && runs == rec->runs);
    static const char *const NAMES[ST_SUMS] = { "x", "y", "u", "v", "r", "g", "b", "a" };
    bool near = true;
    for (int s = 0; s < ST_SUMS; s++) {
        if (SDL_fabs(sums[s] - rec->sums[s]) <= ST_TOLERANCE) continue;
        fprintf(stderr, "  %s case %d: the sum of %s is %.4f, recorded %.4f (a drawing changed; PERDIA_SCREEN_RECORD=1 prints the new line)\n",
                screen, k, NAMES[s], sums[s], rec->sums[s]);
        near = false;
    }
    CHECK(near);
}

/* One game's recorded cases of one screen. */
typedef struct StGame {
    const char       *name;    /* GAME_NAME */
    const StRecorded *cases;   /* 'count' of them */
    int               count;
} StGame;

/* Case 'k' as recorded for the game this test is built with, or NULL. */
static inline const StRecorded *st_recorded(const StGame *games, int game_count, int k)
{
    for (int g = 0; g < game_count; g++) {
        if (strcmp(games[g].name, GAME_NAME) != 0) continue;
        return (k < games[g].count && games[g].cases[k].vertices != 0) ? &games[g].cases[k] : NULL;
    }
    return NULL;
}

/* Sets the App's menu clock to 'tick' and starts collecting into its renderer. */
static inline void st_clock(Uint64 tick)
{
    st_app.ui_ticks = tick;
    st_app.ui_time = app_ui_time(tick);
    renderer_begin_collect(&st_app.renderer, st_buffer, RENDERER_MAX_VERTICES);
}

/* Gives the App's pictures stand-ins (art on) or none (off: every shape is
 * its vector one). Only a collecting renderer may be handed such textures. */
static inline void st_art(bool on)
{
    st_app.art.sprites_enabled = on;
    for (int i = 0; i < ART_COUNT; i++) {
        if (on) st_app.art.textures[i] = renderer_test_texture((Uint32)i % RENDERER_TEST_TEXTURES, 64, 64);
        else SDL_memset(&st_app.art.textures[i], 0, sizeof st_app.art.textures[i]);
    }
}

/* The App's bindings for the tests: the default pad buttons and mouse
 * buttons, and for keys one LETTER an action, by hand. SDL names the other
 * keys by platform ("Left Alt" is "Left Option" on a Mac), and the screens
 * that print the keys (controls, how to play) are recorded. */
static inline void st_bindings(void)
{
    input_reset_keys(&st_app.input);
    input_reset_buttons(&st_app.input);
    for (int a = 0; a < ACTION_COUNT; a++) {
        st_app.input.keys[a][0] = (SDL_Scancode)(SDL_SCANCODE_A + a % 26);
        for (int b = 1; b < INPUT_KEYS_PER_ACTION; b++) st_app.input.keys[a][b] = a % 3 == 0 ? (SDL_Scancode)(SDL_SCANCODE_1 + a % 9) : SDL_SCANCODE_UNKNOWN;
    }
}

/* Case 'k' of 'screen' at 'tick': 'old' (the reference) and 'now' (the
 * state's draw) give the same vertices bit for bit, and the recorded
 * numbers if 'rec' is not NULL. With PERDIA_SCREEN_RECORD set it prints the
 * line to paste into the recorded table. Returns the vertex count. */
static inline Uint32 st_same(const char *screen, int k, Uint64 tick, void (*old)(App *, float), void (*now)(App *, float),
                             const StRecorded *rec)
{
    st_clock(tick);
    old(&st_app, 0.0f);
    Uint32 old_n = 0;
    const Vertex *was = renderer_collected(&st_app.renderer, &old_n);
    const Uint32 old_runs = renderer_stats(&st_app.renderer).runs;
    SDL_memcpy(st_reference, was, old_n * sizeof was[0]);

    st_clock(tick);
    now(&st_app, 0.0f);
    Uint32 now_n = 0;
    const Vertex *is = renderer_collected(&st_app.renderer, &now_n);
    const Uint32 now_runs = renderer_stats(&st_app.renderer).runs;
    const bool same = now_n == old_n && now_runs == old_runs && same_bytes(st_reference, is, old_n * sizeof is[0]);
    if (!same) fprintf(stderr, "  %s case %d: %u vertices in %u runs, the reference %u in %u\n", screen, k, now_n, now_runs, old_n, old_runs);
    CHECK(same);   /* vertex for vertex, bit for bit */
    CHECK(old_n > 0 && renderer_stats(&st_app.renderer).dropped == 0);
    st_check_recorded(screen, k, is, now_n, now_runs, rec);
    return now_n;
}

/* ---- The table is a table ---------------------------------------------------------- */

/* One screen for st_table_checks. */
typedef struct StScreen {
    const char     *name;
    ScreenId        id;
    const StateDef *def;
    ScreenLayout   *layout;                    /* the state's table, inside st_app */
    Menu           *menu;                      /* its menu, if the table places one; else NULL */
    void          (*make)(ScreenLayout *l);    /* its default table */
    bool            own_follow_menu;           /* its own parts stand in the menu's rows (controls): not fitted to their box */
} StScreen;

/* Draws the state at 'tick' with 'l' as its table (the menu placed by it)
 * into st_app's renderer; the state's own table is put back after.
 * Returns the vertex count; the vertices are in st_buffer. */
static inline Uint32 st_draw_with(const StScreen *sc, const ScreenLayout *l, Uint64 tick)
{
    const ScreenLayout kept = *sc->layout;   /* a struct copy: the whole table, by value */
    *sc->layout = *l;
    if (sc->menu != NULL) screen_layout_place_menu(sc->layout, sc->menu);
    st_clock(tick);
    sc->def->draw(&st_app, 0.0f);
    Uint32 n = 0;
    renderer_collected(&st_app.renderer, &n);
    *sc->layout = kept;
    if (sc->menu != NULL) screen_layout_place_menu(sc->layout, sc->menu);
    return n;
}

/* True for the parts that cover the screen whatever their place. */
static inline bool st_covers_screen(const ScreenPart *p)
{
    return p->kind == SCREEN_PART_BACKDROP || (p->kind == SCREEN_PART_VEIL && (p->width <= 0.0f || p->height <= 0.0f));
}

/* The table moved as a whole by (dx, dy): every vertex moves with it. */
static inline void st_check_moved(const StScreen *sc, const ScreenLayout *made)
{
    const float dx = 64.0f, dy = -24.0f;
    ScreenLayout base = *made, moved;
    if (base.count < 0 || base.count > SCREEN_PARTS_MAX) return;   /* a broken table: the checks before have failed on it */
    for (int i = base.count - 1; i >= 0; i--) {
        if (st_covers_screen(&base.parts[i])) screen_layout_remove(&base, i);
    }
    moved = base;
    for (int i = 0; i < moved.count; i++) {
        moved.parts[i].offset.x += dx;
        moved.parts[i].offset.y += dy;
    }
    const Uint32 n = st_draw_with(sc, &base, 300);
    SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
    const Uint32 m = st_draw_with(sc, &moved, 300);
    CHECK(n > 0 && m == n);
    int strays = 0;
    for (Uint32 i = 0; i < SDL_min(n, m); i++) {
        if (SDL_fabsf(st_buffer[i].x - st_reference[i].x - dx) > 0.02f || SDL_fabsf(st_buffer[i].y - st_reference[i].y - dy) > 0.02f) strays++;
    }
    if (strays != 0) fprintf(stderr, "  %s: %d of %u vertices did not move with the table\n", sc->name, strays, n);
    CHECK(strays == 0);
}

/* Each part of the screen's own kinds alone in a table, at half its size
 * somewhere else: what it draws lies in the box it was given. */
static inline void st_check_own_parts(const StScreen *sc, const ScreenLayout *made)
{
    for (int i = 0; i < made->count; i++) {
        if ((int)made->parts[i].kind < (int)SCREEN_PART_OWN) continue;
        ScreenLayout one;
        screen_layout_clear(&one);
        ScreenPart p = made->parts[i];
        const ScreenBox was = screen_part_box(&p);
        CHECK(was.w > 0.0f && was.h > 0.0f && st_inside(was, 0.0f));
        /* Alone in its default box: this is how far its drawing reaches beyond the box (glows, strokes). */
        screen_layout_add(&one, &p);
        Uint32 n = st_draw_with(sc, &one, 300);
        if (n == 0) continue;   /* a part of another page (the achievements' stats), or one with nothing to show now */
        const ScreenBox full = st_bounds(0, n);
        const float over = SDL_max(SDL_max(was.x - full.x, full.x + full.w - was.x - was.w), SDL_max(was.y - full.y, full.y + full.h - was.y - was.h));
        if (over > 48.0f) fprintf(stderr, "  %s: own part %d reaches %.0f units beyond its default box\n", sc->name, (int)p.kind, (double)over);
        CHECK(over <= 48.0f);
        if (sc->own_follow_menu) continue;
        /* Half the size, anchored at the screen's middle and pushed up and left. */
        p.anchor = HUD_CENTRE;
        p.offset = vec2(-200.0f, -120.0f);
        p.width *= 0.5f;
        p.height *= 0.5f;
        screen_layout_clear(&one);
        screen_layout_add(&one, &p);
        const ScreenBox box = screen_part_box(&p);
        n = st_draw_with(sc, &one, 300);
        CHECK(n > 0);
        const ScreenBox drawn = st_bounds(0, n);
        const float slack = SDL_max(over, 0.0f) * 0.5f + 1.0f;   /* what reached beyond reaches half as far */
        const bool in = drawn.x >= box.x - slack && drawn.x + drawn.w <= box.x + box.w + slack
                     && drawn.y >= box.y - slack && drawn.y + drawn.h <= box.y + box.h + slack;
        if (!in) fprintf(stderr, "  %s: own part %d drawn at %.0f %.0f %.0f x %.0f, its box %.0f %.0f %.0f x %.0f\n", sc->name, (int)p.kind,
                         (double)drawn.x, (double)drawn.y, (double)drawn.w, (double)drawn.h, (double)box.x, (double)box.y, (double)box.w, (double)box.h);
        CHECK(in);
        CHECK(drawn.w > box.w * 0.2f || drawn.h > box.h * 0.2f);   /* and it is not a dot: it was scaled, not lost */
    }
}

/* The pointer's rows are where the table draws the menu's rows. */
static inline void st_check_pointer(const StScreen *sc)
{
    const Menu *m = sc->menu;
    const int at = screen_layout_find(sc->layout, SCREEN_PART_MENU, -1);
    REQUIRE(at >= 0 && m->area_set && m->count > 0);
    const ScreenContent c = { .menu = m };
    const ScreenBox box = screen_layout_box(sc->layout, at, &c);
    CHECK(box.w > 0.0f && box.h > 0.0f);
    const float size = m->text_size > 0.0f ? m->text_size : 34.0f;   /* (the standard words: tune.menu_text_size's default) */
    for (int i = 0; i < m->count; i++) {
        const float y = menu_row_y(m, box.y, i) + size * 0.5f;
        CHECK(menu_row_at(m, box.x + box.w * 0.5f, y) == i);
        CHECK(menu_row_at(m, box.x - 300.0f, y) == -1 && menu_row_at(m, box.x + box.w + 300.0f, y) == -1);
    }
}

/* Everything above for one screen, after its 'enter'. Returns true if the
 * state holds the DEFAULT table (the game's hook, if any, left it alone):
 * the caller then compares it with the reference. */
static inline bool st_table_checks(const StScreen *sc)
{
    ScreenLayout made;
    sc->make(&made);
    ScreenLayout again;
    sc->make(&again);
    CHECK(made.count > 0 && made.count <= SCREEN_PARTS_MAX && same_bytes(&made, &again, sizeof made));   /* made twice, the same bytes */
    for (int i = 0; i < made.count; i++) CHECK(st_theme_words(&made.parts[i]));   /* the theme's face and layer */
    const bool is_default = same_bytes(sc->layout, &made, sizeof made);
#ifndef GAME_SCREEN_LAYOUT
    CHECK(is_default);   /* no hook: the default, to the byte */
#endif
    /* The table the state holds (the default, or the game's): usable. */
    CHECK(sc->layout->count > 0 && sc->layout->count <= SCREEN_PARTS_MAX);
    if (sc->menu != NULL) {
        CHECK(screen_layout_find(sc->layout, SCREEN_PART_MENU, -1) >= 0);
        st_check_pointer(sc);
    }
    for (int i = 0; i < sc->layout->count; i++) {
        const ScreenPart *p = &sc->layout->parts[i];
        if (p->kind == SCREEN_PART_GAME || p->kind == SCREEN_PART_VEIL || p->kind == SCREEN_PART_PANEL || (int)p->kind >= (int)SCREEN_PART_OWN) {
            CHECK(st_inside(screen_part_box(p), 0.0f));
        }
    }
    const Uint32 n = st_draw_with(sc, sc->layout, 300);
    CHECK(n > 100 && renderer_stats(&st_app.renderer).dropped == 0);
    /* The default table (whichever the state holds) moves and resizes as a table should. */
    st_check_moved(sc, &made);
    st_check_own_parts(sc, &made);
    return is_default;
}
