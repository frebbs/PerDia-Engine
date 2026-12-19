/* =============================================================================
 * game/lab_lamp_shadows.c: the LAMP SHADOWS lab, shadows cast by spots and
 * point lamps within a budget, cached while nothing near them moves
 *
 * What it shows: Depth3Lamp.shadow and Depth3Scene.lamp_shadows
 * (render3d/depth3d_lamp_shadow.h). A dark hall with six pillars (copies of
 * one retained mesh), a figure walking a loop between them (streamed boxes)
 * and FIVE lamps that ask to cast: a spot swinging round the hall overhead, a
 * point lamp drifting along the far wall, and three that stand still (a spot
 * on the near wall, two point lamps in the corners). The budget is THREE
 * lamps at once, so two always light without a shadow: which two follows from
 * where the eye is and what it sees, and a lamp near the budget's edge fades
 * its shadow rather than popping. The readout counts what the last frame did:
 * the lamps that cast, those refused, the tiles drawn and the tiles kept.
 *   FIRE: everything STILL (the lamps, the figure, the eye): after two frames
 *         no tile is drawn at all, every one is kept.
 *   ALT:  lamps' shadows off and on, to compare.
 *   MOVE: turn the view.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The pillars' mesh is
 * made by the first draw and released through lab_gpu_on_release.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

typedef struct LabLampShadows {
    bool   still;               /* FIRE: nothing moves */
    bool   off;                 /* ALT: the lamps cast no shadows */
    float  clock, prev_clock;   /* seconds of motion (stands while still; prev_: last tick's) */
    float  yaw, prev_yaw;       /* the view's turn, radians */
    Uint64 ticks;               /* ticks played */
    int    presses;             /* FIRE and ALT presses (the check reads it) */
} LabLampShadows;

/* Starts the lab: moving, shadows on, looking down the hall. */
static void lab_lamp_shadows_start(LabLampShadows *s, Uint64 seed);

/* One tick: FIRE stills or frees everything, ALT turns the shadows off or on, MOVE turns. */
static void lab_lamp_shadows_update(LabLampShadows *s, const LabTick *t);

/* The hall through the lit pass, then the readout. */
static void lab_lamp_shadows_draw(const LabLampShadows *s, Renderer *r, float alpha, float time);

/* Stills everything at 0.5 s and frees it at 6.5 s (every 16 s); shadows off at 12 s, on at 14 s.
 * The first still stretch is the budget run's (tools/budgets.cfg, lab_lamp_shadows: it measures from
 * 1 s to 5 s): every tile kept, the frame's cost with the tiles cached. */
static void lab_lamp_shadows_bot(const LabLampShadows *s, Input *in, Uint64 tick);

enum { LAMPS = 5, PILLARS = 6, PILLAR_VERTICES = 36 };
static const int    BUDGET       = 3;        /* lamps that cast at once (Depth3LampShadows.max_lamps) */
static const float  HALL_HALF    = 7.0f;     /* metres: the hall is 14 x 14, 4.5 high */
static const float  HALL_HEIGHT  = 4.5f;
static const float  PILLAR_HALF  = 0.3f;
static const float  PILLAR_HIGH  = 3.2f;
static const float  EYE_HEIGHT   = 1.7f;
static const float  EYE_BACK     = -6.0f;    /* the eye stands near the south wall, looking north */
static const float  PITCH        = 0.12f;
static const float  TURN_RATE    = 0.5f;
static const float  YAW_MAX      = 0.6f;
static const float  YAW_SWAY     = 0.35f;    /* the eye's own slow sway while moving (radians) */
static const float  FIGURE_LOOP  = 2.4f;     /* the figure's loop's radius, metres */
static const float  FIGURE_SPEED = 0.35f;    /* radians a second round it */
static const Color  WALL         = { 0.5f, 0.48f, 0.45f, 1.0f };
static const Color  FLOOR        = { 0.42f, 0.4f, 0.38f, 1.0f };
static const Color  PILLAR       = { 0.62f, 0.6f, 0.56f, 1.0f };
static const Color  FIGURE       = { 0.7f, 0.25f, 0.2f, 1.0f };
static const Color  BULB         = { 1.0f, 0.9f, 0.7f, 1.0f };
static const Color  HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color  HUD_PANEL    = { 0.0f, 0.0f, 0.0f, 0.55f };
static const Uint64 BOT_STILL_AT = 30;       /* FIRE at 0.5 s and 6.5 s, then every 16 s */
static const Uint64 BOT_EVERY    = 960;
static const Uint64 BOT_FREE     = 360;
static const Uint64 BOT_OFF_AT   = 720;      /* ALT at 12 s and 14 s */
static const Uint64 BOT_ON_AT    = 840;

/* Where the pillars stand (x, z). */
static const float PILLAR_AT[PILLARS][2] = { { -3.5f, -1.0f }, { 0.0f, -1.0f }, { 3.5f, -1.0f },
                                             { -3.5f, 3.0f },  { 0.0f, 3.0f },  { 3.5f, 3.0f } };

/* ---- The rules ------------------------------------------------------------- */

static void lab_lamp_shadows_start(LabLampShadows *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    (void)s;      /* zeroed: moving, shadows on, the view straight ahead */
}

static void lab_lamp_shadows_update(LabLampShadows *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_clock = s->clock;
    s->prev_yaw = s->yaw;
    s->ticks++;
    if (input_pressed(in, ACTION_FIRE)) {
        s->still = !s->still;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->still ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->off = !s->off;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->off ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (!s->still) s->clock += t->dt;
    s->yaw = SDL_clamp(s->yaw + in->move_x * TURN_RATE * t->dt, -YAW_MAX, YAW_MAX);
}

/* ---- The lamps --------------------------------------------------------------- */

/* The five lamps at 'clock' seconds, each asking to cast unless 'off'. Pure:
 * the draw and the self-check both use it. */
static void lamps_at(float clock, bool off, Depth3Lamp out[LAMPS])
{
    const float a = clock * 0.45f;
    /* The swinging spot: round the hall's middle, 3.8 m up, aimed at the floor under the pillars. */
    const Vec3 spot_at = vec3(3.0f * SDL_cosf(a), 3.8f, 1.0f + 3.0f * SDL_sinf(a));
    const Vec3 spot_aim = vec3_sub(vec3(-1.0f * SDL_cosf(a), 0.0f, 1.0f - 1.0f * SDL_sinf(a)), spot_at);
    out[0] = depth3_spot(spot_at, spot_aim, 11.0f, (Color){ 3.2f, 2.6f, 1.8f, 1.0f }, 0.45f, 0.75f);
    /* The drifting point lamp: along the far wall, 1.6 m up. */
    out[1] = (Depth3Lamp){ .light = { vec3(4.5f * SDL_sinf(clock * 0.3f), 1.6f, 5.6f), 7.5f, { 0.9f, 1.4f, 2.6f, 1.0f } } };
    /* Three that stand: a spot on the near wall, two point lamps in the corners. */
    out[2] = depth3_spot(vec3(-6.4f, 3.0f, -4.0f), vec3(1.0f, -0.6f, 1.0f), 10.0f, (Color){ 1.6f, 1.5f, 1.3f, 1.0f }, 0.3f, 0.5f);
    out[3] = (Depth3Lamp){ .light = { vec3(-6.0f, 0.8f, 6.0f), 6.0f, { 1.8f, 0.9f, 0.5f, 1.0f } } };
    out[4] = (Depth3Lamp){ .light = { vec3(6.0f, 2.2f, -5.5f), 6.5f, { 1.2f, 1.6f, 1.2f, 1.0f } } };
    for (int i = 0; i < LAMPS; i++) out[i].shadow = !off;
}

/* The eye's place and turn at 'clock' (moving) and 'yaw' (the player's). */
static Basis3 view_at(float clock, float yaw, Vec3 *eye)
{
    *eye = vec3(0.0f, EYE_HEIGHT, EYE_BACK);
    return basis3_from_yaw_pitch_roll(yaw + YAW_SWAY * SDL_sinf(clock * 0.21f), -PITCH, 0.0f);
}

/* ---- The draw side ---------------------------------------------------------- */

static Depth3Mesh   g_pillar;     /* one pillar, round its foot: six copies a frame */
static bool         g_made;
static Depth3Vertex g_verts[PILLAR_VERTICES];
static Depth3       g_collect;    /* the collecting pass the pillar is drawn into */

/* An upright box of half-size 'h' round 'c': six faces. */
static void box(Depth3 *d, Vec3 c, Vec3 h, Color albedo, float glow, int pattern)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        for (int k = 0; k < 4; k++) {
            const Vec3 o = vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k])));
            q[k] = vec3_add(c, vec3(o.x * h.x, o.y * h.y, o.z * h.z));
        }
        depth3_polygon(d, q, 4, n, albedo, glow, pattern);
    }
}

static void release_pillar(void)
{
    depth3_mesh_release(&g_pillar);
    g_made = false;
}

/* The pillar's mesh on pass 'd' (BORROWED for the call), made once. */
static void make_pillar(Depth3 *d)
{
    g_made = true;
    depth3_begin_collect(&g_collect, g_verts, PILLAR_VERTICES);
    (void)depth3_begin(&g_collect, NULL);
    box(&g_collect, vec3(0.0f, PILLAR_HIGH * 0.5f, 0.0f), vec3(PILLAR_HALF, PILLAR_HIGH * 0.5f, PILLAR_HALF), PILLAR, 0.0f,
        DEPTH3_PATTERN_PANELS);
    depth3_end(&g_collect, NULL, NULL);
    if (g_collect.count == PILLAR_VERTICES) (void)depth3_mesh_init(&g_pillar, d, g_verts, PILLAR_VERTICES);
    (void)lab_gpu_on_release(release_pillar);
}

/* The hall: a floor, four walls and a ceiling, every face turned inwards (they receive and cast). */
static void draw_hall(Depth3 *d)
{
    const float h = HALL_HALF, y = HALL_HEIGHT;
    const int wall = DEPTH3_PATTERN_PANELS;
    const Vec3 floor[4] = { { -h, 0, -h }, { h, 0, -h }, { h, 0, h }, { -h, 0, h } };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    const Vec3 roof[4] = { { -h, y, -h }, { h, y, -h }, { h, y, h }, { -h, y, h } };
    depth3_polygon(d, roof, 4, vec3(0, -1, 0), WALL, 0.0f, wall);
    const Vec3 north[4] = { { -h, 0, h }, { h, 0, h }, { h, y, h }, { -h, y, h } };
    depth3_polygon(d, north, 4, vec3(0, 0, -1), WALL, 0.0f, wall);
    const Vec3 south[4] = { { -h, 0, -h }, { h, 0, -h }, { h, y, -h }, { -h, y, -h } };
    depth3_polygon(d, south, 4, vec3(0, 0, 1), WALL, 0.0f, wall);
    const Vec3 west[4] = { { -h, 0, -h }, { -h, 0, h }, { -h, y, h }, { -h, y, -h } };
    depth3_polygon(d, west, 4, vec3(1, 0, 0), WALL, 0.0f, wall);
    const Vec3 east[4] = { { h, 0, -h }, { h, 0, h }, { h, y, h }, { h, y, -h } };
    depth3_polygon(d, east, 4, vec3(-1, 0, 0), WALL, 0.0f, wall);
}

/* The figure at 'clock': a body, a head and two legs that swing, walking its loop. */
static void draw_figure(Depth3 *d, float clock)
{
    const float a = clock * FIGURE_SPEED;
    const Vec3 at = vec3(FIGURE_LOOP * SDL_cosf(a), 0.0f, 1.0f + FIGURE_LOOP * SDL_sinf(a));
    const float swing = 0.18f * SDL_sinf(clock * 5.0f);
    const Vec3 ahead = vec3(-SDL_sinf(a), 0.0f, SDL_cosf(a));   /* along the loop */
    box(d, vec3_add(at, vec3(0.0f, 1.15f, 0.0f)), vec3(0.22f, 0.35f, 0.22f), FIGURE, 0.0f, DEPTH3_PATTERN_PLAIN);
    box(d, vec3_add(at, vec3(0.0f, 1.68f, 0.0f)), vec3(0.13f, 0.14f, 0.13f), FIGURE, 0.0f, DEPTH3_PATTERN_PLAIN);
    for (int side = -1; side <= 1; side += 2) {
        const Vec3 leg = vec3_add(at, vec3_scale(ahead, swing * (float)side));
        box(d, vec3_add(leg, vec3(0.1f * (float)side * ahead.z, 0.4f, -0.1f * (float)side * ahead.x)),
            vec3(0.08f, 0.4f, 0.08f), FIGURE, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

static void draw_world(const LabLampShadows *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_pillar(d);
    if (!depth3_begin(d, r)) return;
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    draw_hall(d);
    for (int i = 0; i < PILLARS; i++) {
        const Depth3Instance at = depth3_instance(vec3(PILLAR_AT[i][0], 0.0f, PILLAR_AT[i][1]), 0.3f * (float)i, 1.0f);
        depth3_mesh_draw(d, &g_pillar, &at);
    }
    draw_figure(d, clock);
    Depth3Lamp lamps[LAMPS];
    lamps_at(clock, s->off, lamps);
    depth3_end_casters(d);   /* the bulbs glow: they cast nothing anyway */
    for (int i = 0; i < LAMPS; i++) {
        depth3_add_light(d, &lamps[i]);
        box(d, lamps[i].light.pos, vec3(0.06f, 0.06f, 0.06f), BULB, 30.0f, DEPTH3_PATTERN_PLAIN);
    }
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = view_at(clock, yaw, &scene.eye);
    scene.time = time;
    scene.sun = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };   /* indoors by night: the lamps alone */
    scene.shadow_strength = 0.0f;
    scene.ambient = (Color){ 0.02f, 0.022f, 0.026f, 1.0f };
    scene.sky_up = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    scene.fog_density = 0.0f;
    scene.lamp_shadows.max_lamps = BUDGET;
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabLampShadows *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, 950.0f), (float)GAME_WIDTH, 150.0f, HUD_PANEL);
    char line[160];
    if (d == NULL) {
        SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    } else if (s->off) {
        SDL_snprintf(line, sizeof line, "LAMPS' SHADOWS OFF: FIVE LAMPS LIGHT THROUGH THE PILLARS");
    } else {
        const Depth3LampShadowStats st = depth3_lamp_shadow_stats(d);
        SDL_snprintf(line, sizeof line, "CAST %u  REFUSED %u  TILES DRAWN %u  KEPT %u  ATLAS %u (%u MIB)", (unsigned)st.lamps,
                     (unsigned)st.refused, (unsigned)st.faces_drawn, (unsigned)st.faces_cached, (unsigned)st.atlas,
                     (unsigned)(st.atlas_bytes >> 20));
    }
    lab_text(r, line, vec2(40.0f, 900.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, s->still ? "STILL: NOTHING MOVES, EVERY TILE IS KEPT" : "A BUDGET OF THREE LAMPS: THE MOST IMPORTANT CAST",
                   vec2(40.0f, 936.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "FIRE: STILL / MOVING   ALT: SHADOWS OFF / ON   MOVE: TURN", vec2(40.0f, 970.0f), 20.0f,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_lamp_shadows_draw(const LabLampShadows *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d);
}

static void lab_lamp_shadows_bot(const LabLampShadows *s, Input *in, Uint64 tick)
{
    in->axis[AXIS_MOVE_X] = s->still ? 0.0f : SDL_sinf((float)tick * 0.006f) * 0.25f;   /* still: the eye too */
    const Uint64 at = tick >= BOT_STILL_AT ? (tick - BOT_STILL_AT) % BOT_EVERY : BOT_EVERY;
    in->down[ACTION_FIRE] = at < 3 || (at >= BOT_FREE && at < BOT_FREE + 3);   /* still at 0.5 s, moving at 6.5 s ... */
    in->down[ACTION_ALT] = (tick >= BOT_OFF_AT && tick < BOT_OFF_AT + 3) || (tick >= BOT_ON_AT && tick < BOT_ON_AT + 3);
}

/* ---- The self-check ------------------------------------------------------------- */

/* LAMP SHADOWS: the bot stills everything and frees it, turns the shadows off
 * and on; the lab's own five lamps, seen from its eye and run through the
 * budget as the pass runs them (depth3_lamp_importance, the class each asks
 * for), give three casters and two refused at several times; still, the
 * clock stands. Headless: the tiles themselves are the pictures'. */
static void lab_lamp_shadows_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("lamp_shadows"), 1, 1500);
    const LabLampShadows *s = LAB_AS(LabLampShadows, &run.state);
    CHECK(s->ticks == 1500 && s->presses == 6);   /* FIRE at 0.5, 6.5, 16.5 and 22.5 s; ALT at 12 and 14 s */
    CHECK(!s->off && !s->still);                   /* off at 12 s, on again at 14 s; moving since 22.5 s */
    CHECK(SDL_fabsf(s->clock - 13.0f) < 0.05f);    /* moving 0-0.5, 6.5-16.5 and 22.5-25 s: the clock stood the rest */
    for (int k = 0; k < 4; k++) {
        const float clock = 3.0f * (float)k;
        Depth3Lamp lamps[LAMPS];
        lamps_at(clock, false, lamps);
        Vec3 eye;
        (void)view_at(clock, 0.0f, &eye);
        Depth3LampShadowAsk asks[LAMPS];
        for (int i = 0; i < LAMPS; i++) {
            asks[i] = (Depth3LampShadowAsk){ depth3_lamp_importance(&lamps[i], eye, 0.0f), 300.0f,
                                             depth3_lamp_shadow_faces(lamps[i].cone_outer) };
        }
        for (int i = 1; i < LAMPS; i++) {   /* most important first, as the pass orders them */
            for (int j = i; j > 0 && asks[j].importance > asks[j - 1].importance; j--) {
                const Depth3LampShadowAsk t = asks[j];
                asks[j] = asks[j - 1];
                asks[j - 1] = t;
            }
        }
        Depth3LampShadowGrant g[LAMPS];
        CHECK(depth3_lamp_shadow_assign(asks, LAMPS, BUDGET, DEPTH3_LAMP_SHADOW_ATLAS, g) == BUDGET);
        CHECK(g[BUDGET].tile_class < 0 && g[LAMPS - 1].tile_class < 0 && g[0].strength > 0.0f);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(lamp_shadows, LabLampShadows, "LAMP SHADOWS", "SPOTS AND POINT LAMPS CAST WITHIN A BUDGET. FIRE: STILL  ALT: OFF",
           "lit", lab_lamp_shadows_check);
