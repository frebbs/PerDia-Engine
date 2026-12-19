/* =============================================================================
 * game/lab_names.c: the NAMES lab: names pinned to the things of a lit 3D world
 *
 * What it shows: ui/ui_names.h, the one way to put a word on a point of a 3D
 * world. A sun and some bodies go round it, drawn in the lit pass
 * (render3d/glow3d.h), and every one has a name that the interface chooses
 * and places:
 *   - the names have RANKS: the sun's is the highest, so it is placed first
 *     and keeps its place;
 *   - a MOON sits so near its planet that the two marks fall within
 *     UI_NAME_CROWD_PX: the lower name (the moon's) is left out;
 *   - DUSK has a SPAN (a size in the world) that is small: its name shows
 *     only while the camera, which swings in and out, makes the span look
 *     UI_NAME_MIN_PX wide;
 *   - the OUTPOST lies off the picture, and asks for an ARROW at the edge;
 *   - SWIFT, the inner body, is FAST when FIRE speeds the orbits up: it moves
 *     several of its own widths a frame, so its name is HELD on a calm place
 *     of its orbit (width, travel, calm), and does not jump with it.
 * FIRE toggles the speed-up; the bot presses it twice.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The Ui is in the state (a
 * plain value, as lab_ui_screen.c has it) and the names are made again every
 * pass by ONE function (build_names), called from the tick's pass (no
 * renderer: it only counts) and from the frame's pass (it draws), with the
 * view of the same camera. The frame's pass runs on a COPY of the Ui: the
 * draw must not write the state.
 *
 * The draw side: the bodies are glow3_ball and glow3_point meshes made on the
 * labs' lit pass the first time a frame has one; glow3_release is handed to
 * lab_gpu_on_release so they go before the pass. Without a GPU the lab still
 * draws its names and its help (the tests).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/glow3d.h"
#include "render3d/uiview_lit.h"
#include "ui/ui.h"
#include "ui/ui_names.h"
#include "game/labs_gpu.h"

/* The bodies, in the order of the names. */
enum { BODY_SUN, BODY_SWIFT, BODY_AURA, BODY_MOON, BODY_DUSK, BODY_OUTPOST, BODY_COUNT };

typedef struct LabNames {
    Ui    ui;                    /* the interface's own state (focus, style): a plain value */
    float time, prev_time;       /* the lab's clock, seconds (the camera swings by it) */
    float angle[BODY_COUNT];     /* each body's place on its circle, radians */
    float prev_angle[BODY_COUNT];
    bool  fast;                  /* the orbits sped up */
    int   toggles;               /* how many times FIRE switched it */
    float travel;                /* how far SWIFT went along its orbit in the last tick, world units */
    float hold_peak;             /* the most SWIFT's name was held on its calm place (0 .. 1) */
    int   placed;                /* names the last pass placed */
} LabNames;

/* Starts the lab: the bodies spread round their circles, the orbits at their slow speed. */
static void lab_names_start(LabNames *s, Uint64 seed);

/* One tick: the clock and the bodies move; the tick's pass of the names runs (no renderer). */
static void lab_names_update(LabNames *s, const LabTick *t);

/* The lit world with its bodies, then the frame's pass of the names over it. */
static void lab_names_draw(const LabNames *s, Renderer *r, float alpha, float time);

/* Presses FIRE twice: the orbits speed up for a while, then slow down again. */
static void lab_names_bot(const LabNames *s, Input *in, Uint64 tick);

/* The lab's numbers: world units, seconds and radians. */
static const float ORBIT_RADIUS[BODY_COUNT] = { 0.0f, 1.6f, 3.0f, 0.12f, 4.8f, 0.0f };   /* the moon's is round its planet */
static const float ORBIT_RATE   = 1.0f;     /* radians a second at one unit's radius: slower farther out (r^-1.5) */
static const float FAST_FACTOR  = 40.0f;    /* FIRE: the orbits this many times faster */
static const float MOON_RATE    = 5.0f;     /* the moon's own turn round its planet, radians a second */
static const float BODY_SIZE[BODY_COUNT] = { 0.5f, 0.08f, 0.16f, 0.03f, 0.2f, 0.12f };   /* radii */
static const Vec3  OUTPOST_AT   = { 28.0f, 0.0f, 6.0f };   /* off the right of the picture */
static const float DUSK_SPAN    = 0.45f;    /* a size in the world: shows only when it looks UI_NAME_MIN_PX wide */
static const float EYE_HEIGHT   = 8.0f;
static const float EYE_BACK     = 14.0f;    /* the camera sits behind the sun (negative z) and above */
static const float SWING_DIST   = 4.0f;     /* the camera swings this far in and out ... */
static const float SWING_RATE   = 0.5f;     /* ... at this rate, radians a second (a whole swing in about 12 s) */
static const float VIEW_FOV     = 1.0f;     /* the view's field across the picture, radians */
static const float ORBIT_LINE   = 0.01f;    /* the orbit lines' width */
enum { ORBIT_SEGMENTS = 64, WAY_POINTS = 12 };
static const float HELP_Y       = 1020.0f;
static const float HELP_SIZE    = 24.0f;

/* Ranks: how much each name matters. */
static const float RANK[BODY_COUNT] = { 9.0f, 3.0f, 6.0f, 2.0f, 5.0f, 4.0f };
static const char *const NAME[BODY_COUNT] = { "SUN", "SWIFT", "AURA", "MOON", "DUSK", "OUTPOST" };

/* Colours: art direction, so they stay in code. */
static const Color SUN_COLOUR = { 4.0f, 3.2f, 2.0f, 1.0f };
static const Color BODY_COLOUR[BODY_COUNT] = {
    { 4.0f, 3.2f, 2.0f, 1.0f }, { 0.9f, 0.5f, 0.3f, 1.0f }, { 0.3f, 0.6f, 1.0f, 1.0f },
    { 0.8f, 0.8f, 0.8f, 1.0f }, { 0.7f, 0.3f, 0.8f, 1.0f }, { 0.4f, 1.0f, 0.5f, 1.0f },
};
static const Color ORBIT_COLOUR = { 0.25f, 0.3f, 0.45f, 1.0f };
static const Color HELP_COLOUR  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The world: places and the camera --------------------------------------------- */

/* Body 'i' on its circle at 'angle' (the moon: round the planet at 'planet_angle'). */
static Vec3 place_at(int i, float angle, float planet_angle)
{
    if (i == BODY_SUN) return vec3(0.0f, 0.0f, 0.0f);
    if (i == BODY_OUTPOST) return OUTPOST_AT;
    const float r = ORBIT_RADIUS[i];
    const Vec3 round = vec3(SDL_cosf(angle) * r, 0.0f, SDL_sinf(angle) * r);
    if (i != BODY_MOON) return round;
    const float pr = ORBIT_RADIUS[BODY_AURA];
    return vec3_add(vec3(SDL_cosf(planet_angle) * pr, 0.0f, SDL_sinf(planet_angle) * pr), round);
}

/* Where body 'i' is 'alpha' of the way from last tick's place to this one's. */
static Vec3 body_pos(const LabNames *s, int i, float alpha)
{
    return place_at(i, lerpf(s->prev_angle[i], s->angle[i], alpha), lerpf(s->prev_angle[BODY_AURA], s->angle[BODY_AURA], alpha));
}

/* The lit scene of the camera when the lab's clock reads 'time': behind the
 * sun and above, looking at it, swinging in and out. */
static void make_scene(Depth3Scene *scene, float time)
{
    depth3_scene_default(scene);
    const float k = 1.0f + SWING_DIST / 14.0f * SDL_cosf(time * SWING_RATE);   /* far at 0, near half a swing later */
    depth3_look_at(scene, vec3(0.0f, EYE_HEIGHT * k, -EYE_BACK * k), vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f));
    scene->fov_x = VIEW_FOV;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->sky_box = 400.0f;
    scene->fog_density = 0.0f;
    scene->sun = (Color){ 0.9f, 0.85f, 0.75f, 1.0f };
    scene->sun_dir = vec3(0.3f, 0.8f, -0.5f);
    scene->ambient = (Color){ 0.14f, 0.15f, 0.2f, 1.0f };
}

/* ---- The names ---------------------------------------------------------------------- */

/* The names of a pass and what they borrow (the two ways of SWIFT's name). */
typedef struct NameSet {
    UiName names[BODY_COUNT];
    Vec3   way[WAY_POINTS];          /* from SWIFT to its calm place, the shorter way round its orbit */
    Vec3   other[WAY_POINTS];        /* ... and the other way */
} NameSet;

/* The orbit's calm place: where a long exposure shows the body most (its orbit's far side, on +x). */
static Vec3 calm_place(void)
{
    return vec3(ORBIT_RADIUS[BODY_SWIFT], 0.0f, 0.0f);
}

/* The two ways round SWIFT's orbit from where it is to the calm place (angle 0). */
static void fill_ways(NameSet *n, float angle)
{
    float to = -SDL_fmodf(angle, 2.0f * SDL_PI_F);   /* the turn to angle 0, in (-2 pi, 2 pi) */
    if (to > SDL_PI_F) to -= 2.0f * SDL_PI_F;
    if (to < -SDL_PI_F) to += 2.0f * SDL_PI_F;
    const float round = to >= 0.0f ? to - 2.0f * SDL_PI_F : to + 2.0f * SDL_PI_F;   /* the same, the other way */
    for (int k = 0; k < WAY_POINTS; k++) {
        const float f = (float)k / (float)(WAY_POINTS - 1);
        n->way[k] = place_at(BODY_SWIFT, angle + to * f, 0.0f);
        n->other[k] = place_at(BODY_SWIFT, angle + round * f, 0.0f);
    }
}

/* Every name of the lab, 'alpha' of the way through the tick. */
static void build_names(const LabNames *s, float alpha, NameSet *n)
{
    for (int i = 0; i < BODY_COUNT; i++) {
        n->names[i] = (UiName){ .at = body_pos(s, i, alpha), .text = NAME[i], .rank = RANK[i] };
    }
    n->names[BODY_AURA].span = ORBIT_RADIUS[BODY_AURA];
    n->names[BODY_AURA].sub = "A PLANET";
    n->names[BODY_DUSK].span = DUSK_SPAN;
    n->names[BODY_OUTPOST].arrow = true;
    UiName *swift = &n->names[BODY_SWIFT];
    fill_ways(n, lerpf(s->prev_angle[BODY_SWIFT], s->angle[BODY_SWIFT], alpha));
    swift->width = BODY_SIZE[BODY_SWIFT] * 2.0f;
    swift->travel = s->travel;
    swift->calm = calm_place();
    swift->way = n->way;
    swift->way_other = n->other;
    swift->way_count = WAY_POINTS;
}

/* The lab's camera as the interface sees it, at the lab's clock. */
static UiView lab_view(float time)
{
    Depth3Scene scene;
    make_scene(&scene, time);
    return ui_view_from_depth3(&scene);
}

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_names_start(LabNames *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    for (int i = 0; i < BODY_COUNT; i++) s->angle[i] = s->prev_angle[i] = 1.3f * (float)i;
}

static void lab_names_update(LabNames *s, const LabTick *t)
{
    s->prev_time = s->time;
    for (int i = 0; i < BODY_COUNT; i++) s->prev_angle[i] = s->angle[i];
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->fast = !s->fast;
        s->toggles++;
        lab_emit(t, EVT_LAB_PING, s->toggles, (float)GAME_WIDTH * 0.5f);
    }
    const float speed = s->fast ? FAST_FACTOR : 1.0f;
    s->time += t->dt;
    for (int i = BODY_SWIFT; i <= BODY_DUSK; i++) {
        const float r = ORBIT_RADIUS[i];
        s->angle[i] += (i == BODY_MOON ? MOON_RATE : ORBIT_RATE / (r * SDL_sqrtf(r))) * speed * t->dt;
        s->angle[i] = SDL_fmodf(s->angle[i], 2.0f * SDL_PI_F);
        if (s->angle[i] < s->prev_angle[i]) s->prev_angle[i] -= 2.0f * SDL_PI_F;   /* kept together across the wrap */
    }
    s->travel = ORBIT_RADIUS[BODY_SWIFT] * (s->angle[BODY_SWIFT] - s->prev_angle[BODY_SWIFT]);

    /* The tick's pass: no renderer; the view of the camera as the frame draws it. */
    NameSet n;
    build_names(s, 1.0f, &n);
    const UiView view = lab_view(s->time);
    UiInput in;
    ui_input_from_actions(&in, t->in);
    ui_begin(&s->ui, NULL, &in, t->dt);
    s->placed = ui_names(&s->ui, &view, n.names, BODY_COUNT);
    ui_end(&s->ui);
    s->hold_peak = SDL_max(s->hold_peak, ui_name_hold(&view, &n.names[BODY_SWIFT]));
}

/* ---- The draw side ------------------------------------------------------------------ */

static bool g_made;   /* glow3d's meshes are made on the labs' pass, and released through lab_gpu_on_release */

/* lab_gpu_on_release: the shared meshes go before the pass. */
static void release_meshes(void)
{
    glow3_release();
    g_made = false;
}

/* The orbit of radius 'radius' round the sun as a thin line. */
static void draw_orbit(Depth3 *d, float radius)
{
    for (int k = 0; k < ORBIT_SEGMENTS; k++) {
        const float a = 2.0f * SDL_PI_F * (float)k / (float)ORBIT_SEGMENTS, b = 2.0f * SDL_PI_F * (float)(k + 1) / (float)ORBIT_SEGMENTS;
        glow3_line(d, vec3(SDL_cosf(a) * radius, 0.0f, SDL_sinf(a) * radius), vec3(SDL_cosf(b) * radius, 0.0f, SDL_sinf(b) * radius),
                   ORBIT_LINE, ORBIT_COLOUR);
    }
}

/* The lit world: the sun, the bodies on their circles, the outpost far off. */
static void draw_world(const LabNames *s, Depth3 *d, Renderer *r, float alpha)
{
    if (!glow3_ready(d)) return;
    if (!g_made) {
        g_made = true;
        (void)lab_gpu_on_release(release_meshes);
    }
    if (!depth3_begin(d, r)) return;
    for (int i = BODY_SWIFT; i <= BODY_DUSK; i++) {
        if (i != BODY_MOON) draw_orbit(d, ORBIT_RADIUS[i]);
    }
    for (int i = 0; i < BODY_COUNT; i++) {
        const Vec3 at = body_pos(s, i, alpha);
        if (i == BODY_SUN) glow3_ball(d, at, BODY_SIZE[i], SUN_COLOUR, 1.0f);
        else glow3_ball(d, at, BODY_SIZE[i], BODY_COLOUR[i], 0.0f);
    }
    Depth3Scene scene;
    make_scene(&scene, lerpf(s->prev_time, s->time, alpha));
    depth3_end(d, r, &scene);
}

static void lab_names_draw(const LabNames *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the lab's own clock is in its state */
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    const float now = lerpf(s->prev_time, s->time, alpha);
    if (d != NULL) draw_world(s, d, r, alpha);
    /* The frame's pass, on a copy of the Ui ('s' is const), with the bodies where the frame draws them. */
    NameSet n;
    build_names(s, alpha, &n);
    const UiView view = lab_view(now);
    Ui ui = s->ui;
    ui_begin(&ui, r, NULL, 0.0f);
    (void)ui_names(&ui, &view, n.names, BODY_COUNT);
    ui_end(&ui);
    font_draw_text(r, s->fast ? "FIRE: SLOW THE ORBITS DOWN   SWIFT'S NAME IS HELD STILL" : "FIRE: SPEED THE ORBITS UP",
                   vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP_COLOUR);
}

static void lab_names_bot(const LabNames *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick >= 100 && tick < 103) || (tick >= 460 && tick < 463);   /* fast for six seconds */
}

/* NAMES: the pure choice on the lab's own numbers. From the start (the camera
 * far): the sun first, the crowded moon and the too-small DUSK left out, the
 * outpost kept for its arrow. Half a swing later (the camera near): DUSK shows. The bot's
 * two presses left SWIFT's name held on its calm place while the orbits
 * were fast. */
static void lab_names_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("names"), 1, LAB_TEST_TICKS);
    const LabNames *s = LAB_AS(LabNames, &run.state);
    CHECK(s->toggles == 2 && !s->fast && s->hold_peak > 0.99f && s->placed > 0);

    static LabNames now;
    SDL_memset(&now, 0, sizeof now);
    lab_names_start(&now, 1);
    for (int pass = 0; pass < 2; pass++) {
        now.time = now.prev_time = pass == 0 ? 0.0f : SDL_PI_F / SWING_RATE;   /* far, then near */
        NameSet n;
        build_names(&now, 1.0f, &n);
        const UiView view = lab_view(now.time);
        UiNameSeen seen[BODY_COUNT];
        int order[BODY_COUNT];
        for (int i = 0; i < BODY_COUNT; i++) ui_name_see(&view, &n.names[i], &seen[i]);
        const int count = ui_name_choose(n.names, seen, BODY_COUNT, order);
        bool shown[BODY_COUNT] = { false };
        for (int k = 0; k < count; k++) shown[order[k]] = true;
        CHECK(count > 0 && order[0] == BODY_SUN);                     /* the highest rank, placed first */
        CHECK(shown[BODY_AURA] && !shown[BODY_MOON]);                 /* the crowded lower name is dropped */
        CHECK(shown[BODY_OUTPOST] && !seen[BODY_OUTPOST].inside);     /* off the picture, kept for its arrow */
        CHECK(shown[BODY_DUSK] == (pass == 1));                       /* its span looks too small until the camera comes near */
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(names, LabNames, "NAMES", "NAMES ON A LIT WORLD: RANK, SPAN, ARROWS AND A FAST BODY'S HELD NAME. FIRE: SPEED UP", "ui", lab_names_check);
