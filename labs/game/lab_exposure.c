/* =============================================================================
 * game/lab_exposure.c: the EXPOSURE lab, a scene's own lens: an exposure
 * that follows the picture as an eye does, and a glow of its own, on the 3D
 * picture alone
 *
 * What it shows: Depth3Lens (render3d/depth3d_lens.h) in Depth3Scene.lens.
 * A dark room, lit by one warm lamp, a glowing panel, a row of small bright
 * lights, a bright bulb over the doorway, a glowing sign (a decal) beside it
 * and a shower of sparks every two seconds, opens through the doorway onto
 * a yard in the noon sun. The eye walks out into the yard and back.
 *   ADAPTING (FIRE turns it off and on): the exposure is METERED from the
 *         picture on the GPU every frame and follows it over the game's
 *         ticks: in the room it rises until the walls are seen (the yard
 *         through the door is then white), in the yard it falls within a
 *         second (the door is then a black hole), rising again more slowly
 *         on the way back in, as an eye's does. Off: the picture as drawn
 *         (0 EV): the room dark, the yard as bright as the sun makes it.
 *   THE GLOW (UP steps through them): whose glow the 3D picture has, all
 *         four seeing the EXPOSED picture, so what is bright on the screen
 *         glows: the doorway from inside, the bulb, the sign, the lights and
 *         sparks once the eye has adapted to the dark.
 *           RENDERER (as it opens): the renderer's (PostLook), as in every
 *             lab: a thresholded glow of the whole scene layer;
 *           NONE: the 3D picture glows not at all;
 *           LENS STRONG: the lens's own, a quarter of the light spread wide;
 *           LENS: the lens's own at its defaults (depth3_lens_glow): no
 *             threshold, 8 % of every pixel's light spread round it.
 *   ALT:  walk out to the yard, or back into the room. MOVE: turn the view.
 * The readout is drawn in the SCENE layer after the 3D picture, as a game's
 * HUD may be, and the labs' header is too: only the 3D picture is exposed
 * and glows by the lens, so both keep their colours (and the renderer's
 * glow on their bright text) in the dark room and the sunlit yard alike.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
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
#include "render/layer.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_decals.h"
#include "render3d/depth3d_lens.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_particles.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

/* The glows UP steps through, in that order (lab_exposure_glow_lens has their numbers). */
enum { LAB_GLOW_RENDERER, LAB_GLOW_NONE, LAB_GLOW_STRONG, LAB_GLOW_LENS, LAB_GLOWS };

typedef struct LabExposure {
    bool   adapting;            /* FIRE: the lens meters and adapts (true) or is set at MANUAL_EV */
    int    glow;                /* UP: whose glow the picture has (LAB_GLOW_...) */
    int    glow_presses;        /* how many times UP was pressed (the check reads it) */
    bool   outside;             /* ALT: where the eye is walking to */
    float  walk, prev_walk;     /* 0 at the back of the room .. 1 out in the yard (prev_: last tick's) */
    float  yaw, prev_yaw;       /* the view's turn, radians */
    Uint64 ticks;               /* ticks played: the lens's and the sparks' clock */
    int    presses;             /* how many times FIRE or ALT was pressed (the check reads it) */
} LabExposure;

/* Starts the lab: adapting, in the room, looking at the doorway. */
static void lab_exposure_start(LabExposure *s, Uint64 seed);

/* One tick: FIRE turns adapting on or off, UP steps the glow, ALT walks out or back, MOVE turns. */
static void lab_exposure_update(LabExposure *s, const LabTick *t);

/* The room and the yard through the lit pass with the lens, then the readout. */
static void lab_exposure_draw(const LabExposure *s, Renderer *r, float alpha, float time);

/* Still in the room, steps the glow at 2, 4 and 6 s (renderer's, none,
 * strong, the lens's); then walks out at 9 s and back at 15 s (every 12 s),
 * turns adapting off at 21 s and on at 33 s. */
static void lab_exposure_bot(const LabExposure *s, Input *in, Uint64 tick);

static const float  ROOM_HALF    = 3.0f;     /* metres: the room is 6 x 6, 3 high */
static const float  ROOM_HEIGHT  = 3.0f;
static const float  DOOR_HALF    = 0.8f;     /* the doorway in the north wall (z = ROOM_HALF): 1.6 wide */
static const float  DOOR_HEIGHT  = 2.2f;
static const float  YARD_HALF    = 40.0f;
static const float  EYE_HEIGHT   = 1.6f;
static const float  EYE_IN_Z     = -2.4f;    /* the back of the room */
static const float  EYE_OUT_Z    = 9.0f;     /* out in the yard */
static const float  WALK_RATE    = 0.45f;    /* of the walk a second: about two seconds through */
static const float  TURN_RATE    = 0.6f;
static const float  YAW_MAX      = 0.5f;
static const float  PITCH        = 0.08f;
static const float  MANUAL_EV    = 0.0f;     /* not adapting: the picture as drawn */
static const Uint64 SPARK_TICKS  = 120;      /* a shower of sparks every two seconds */
static const Uint32 SPARK_COUNT  = 40;
static const Vec3   SPARKS_AT    = { 2.2f, 1.0f, 1.2f };
static const Vec3   LAMP_AT      = { -1.8f, 2.6f, -0.5f };
static const Color  LAMP_LIGHT   = { 0.45f, 0.28f, 0.15f, 1.0f };   /* a dim lamp: the room is many stops under the yard */
static const float  LAMP_REACH   = 5.5f;
static const Color  SUN          = { 3.2f, 3.0f, 2.7f, 1.0f };   /* a noon sun, 2.5 times the default's ... */
static const float  SKY_GAIN     = 2.5f;                          /* ... and the sky and the haze as much brighter */
static const Color  WALL         = { 0.55f, 0.53f, 0.5f, 1.0f };
static const Color  FLOOR        = { 0.35f, 0.33f, 0.3f, 1.0f };
static const Color  SAND         = { 0.78f, 0.68f, 0.5f, 1.0f };
static const Color  BLOCK        = { 0.85f, 0.85f, 0.88f, 1.0f };
static const Color  PANEL        = { 0.2f, 0.7f, 1.0f, 1.0f };
static const Color  SPARK        = { 1.0f, 0.6f, 0.25f, 1.0f };
static const Color  BULB         = { 1.0f, 0.85f, 0.6f, 1.0f };
static const float  BULB_GLOW    = 30.0f;    /* a bare bulb over the doorway, far brighter than all round it */
static const Vec3   SIGN_AT      = { -1.9f, 1.5f, 2.99f };   /* on the north wall, left of the doorway, facing in */
static const float  SIGN_SIZE    = 0.9f;
static const float  SIGN_GLOW    = 6.0f;
static const float  STRONG_SHARE = 0.25f;    /* LENS STRONG: a quarter of the light spread, most of it wide */
static const float  STRONG_SPREAD = 0.85f;
static const Color  HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_PANEL    = { 0.0f, 0.0f, 0.0f, 0.55f };
static const Color  HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Uint64 BOT_GLOW     = 120;      /* the bot steps the glow every 2 s ... */
static const Uint64 BOT_GLOWS    = 3;        /* ... three times, from the renderer's to the lens's */
static const Uint64 BOT_STILL    = 480;      /* and does not turn for the first 8 s */
static const Uint64 BOT_WALK     = 720;      /* the bot walks out or back every 12 s, from 9 s */
static const Uint64 BOT_WALK_AT  = 540;
static const Uint64 BOT_FIRE_AT  = 1260;     /* turns adapting off at 21 s, on at 33 s */
static const Uint64 BOT_FIRE     = 720;

/* ---- The rules ------------------------------------------------------------- */

static void lab_exposure_start(LabExposure *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->adapting = true;
}

static void lab_exposure_update(LabExposure *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_walk = s->walk;
    s->prev_yaw = s->yaw;
    s->ticks++;
    if (input_pressed(in, ACTION_FIRE)) {
        s->adapting = !s->adapting;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->adapting ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_MOVE_UP)) {
        s->glow = (s->glow + 1) % LAB_GLOWS;
        s->glow_presses++;
        lab_emit(t, EVT_LAB_PING, s->glow, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->outside = !s->outside;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->outside ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    const float step = WALK_RATE * t->dt;
    s->walk = SDL_clamp(s->walk + (s->outside ? step : -step), 0.0f, 1.0f);
    s->yaw = SDL_clamp(s->yaw + in->move_x * TURN_RATE * t->dt, -YAW_MAX, YAW_MAX);
}

/* ---- The draw side ---------------------------------------------------------- */

/* A quad from four corners and its normal (the side that is lit). */
static void quad(Depth3 *d, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 n, Color albedo, float glow, int pattern)
{
    const Vec3 q[4] = { a, b, c, e };
    depth3_polygon(d, q, 4, n, albedo, glow, pattern);
}

/* An upright box of half-size 'h' round 'c': six faces, one colour, glow and pattern. */
static void box(Depth3 *d, Vec3 c, Vec3 h, Color albedo, float glow, int pattern)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
        for (int k = 0; k < 4; k++) {
            const Vec3 o = vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k])));
            q[k] = vec3_add(c, vec3(o.x * h.x, o.y * h.y, o.z * h.z));
        }
        depth3_polygon(d, q, 4, n, albedo, glow, pattern);
    }
}

/* The room: a floor, a roof and four walls 20 cm thick (the north one round
 * the doorway), so the sun's shadow map has no seam to leak through; then the
 * panel and the small lights. */
static void draw_room(Depth3 *d)
{
    const float h = ROOM_HALF, y = ROOM_HEIGHT, t = 0.1f, dh = DOOR_HALF, dy = DOOR_HEIGHT;
    const int wall = DEPTH3_PATTERN_PANELS;
    quad(d, vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h), vec3(0, 1, 0), FLOOR, 0.0f, DEPTH3_PATTERN_GRATING);
    box(d, vec3(0.0f, y + t, 0.0f), vec3(h + 0.4f, t, h + 0.4f), WALL, 0.0f, wall);              /* the roof */
    box(d, vec3(-h - t, y * 0.5f, 0.0f), vec3(t, y * 0.5f, h + 2.0f * t), WALL, 0.0f, wall);    /* west */
    box(d, vec3(h + t, y * 0.5f, 0.0f), vec3(t, y * 0.5f, h + 2.0f * t), WALL, 0.0f, wall);     /* east */
    box(d, vec3(0.0f, y * 0.5f, -h - t), vec3(h, y * 0.5f, t), WALL, 0.0f, wall);               /* south */
    const float side = (h - dh) * 0.5f;                                                          /* north, each side of the door */
    box(d, vec3(-dh - side, y * 0.5f, h + t), vec3(side, y * 0.5f, t), WALL, 0.0f, wall);
    box(d, vec3(dh + side, y * 0.5f, h + t), vec3(side, y * 0.5f, t), WALL, 0.0f, wall);
    box(d, vec3(0.0f, (dy + y) * 0.5f, h + t), vec3(dh, (y - dy) * 0.5f, t), WALL, 0.0f, wall);  /* over the door */
    /* A glowing panel on the west wall, and a row of small lights much brighter on the east one. */
    quad(d, vec3(-h + 0.01f, 1.0f, 0.4f), vec3(-h + 0.01f, 1.0f, 1.6f), vec3(-h + 0.01f, 1.8f, 1.6f),
         vec3(-h + 0.01f, 1.8f, 0.4f), vec3(1, 0, 0), PANEL, 2.5f, DEPTH3_PATTERN_GLASS);
    for (int i = 0; i < 6; i++) {
        box(d, vec3(h - 0.05f, 2.2f, -2.0f + 0.5f * (float)i), vec3(0.03f, 0.03f, 0.03f), SPARK, 40.0f, DEPTH3_PATTERN_PLAIN);
    }
}

/* A bare bulb over the doorway, inside, and the glowing sign beside it (a
 * warning glyph laid on the wall, kept: given again only when the pool holds
 * none, as at the start or after the lab is opened again). */
static void draw_lights(Depth3 *d, Uint64 tick)
{
    box(d, vec3(0.0f, DOOR_HEIGHT + 0.25f, ROOM_HALF - 0.12f), vec3(0.06f, 0.06f, 0.06f), BULB, BULB_GLOW,
        DEPTH3_PATTERN_PLAIN);
    Depth3Decal sign = depth3_decal_preset(DEPTH3_DECALS_RUNE, SIGN_AT, vec3(0, 0, -1), SIGN_SIZE, 7u);
    sign.life = 0.0f;   /* kept: not faded after eight seconds */
    sign.fade = 0.0f;
    sign.glow = SIGN_GLOW;
    if (depth3_decals_stats(d).alive == 0) (void)depth3_decal(d, &sign, tick);
}

/* The yard: sand, a few pale blocks in the sun. */
static void draw_yard(Depth3 *d)
{
    const float h = YARD_HALF;
    quad(d, vec3(-h, -0.01f, -h), vec3(h, -0.01f, -h), vec3(h, -0.01f, h), vec3(-h, -0.01f, h), vec3(0, 1, 0), SAND, 0.0f,
         DEPTH3_PATTERN_SAND);
    for (int i = 0; i < 5; i++) {
        const float x = -8.0f + 4.0f * (float)i, z = 14.0f + 3.0f * (float)(i % 2);
        box(d, vec3(x, 1.0f + 0.4f * (float)i, z), vec3(1.0f, 1.0f + 0.4f * (float)i, 1.0f), BLOCK, 0.0f, DEPTH3_PATTERN_PLAIN);
    }
}

/* The lens for the lab's state: metered or set, and its glow. */
static Depth3Lens lens_of(const LabExposure *s)
{
    Depth3Lens lens = s->adapting ? depth3_lens_auto(s->ticks) : (Depth3Lens){ .ev = MANUAL_EV };
    if (s->glow == LAB_GLOW_NONE) lens.glow = DEPTH3_GLOW_NONE;
    if (s->glow == LAB_GLOW_LENS) lens = depth3_lens_glow(lens);
    if (s->glow == LAB_GLOW_STRONG) {
        lens.glow = DEPTH3_GLOW_LENS;
        lens.glow_share = STRONG_SHARE;
        lens.glow_spread = STRONG_SPREAD;
    }
    return lens;
}

static void draw_world(const LabExposure *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    draw_room(d);
    draw_yard(d);
    depth3_decals_clock(d, s->ticks, alpha);
    draw_lights(d, s->ticks);
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_AT, LAMP_REACH, LAMP_LIGHT } });
    depth3_particles_clock(d, s->ticks, alpha);
    const Uint64 shower = s->ticks - s->ticks % SPARK_TICKS;   /* the last shower's tick: given while recent, made once */
    depth3_particles_sparks(d, SPARKS_AT, vec3(-0.4f, 1.0f, -0.2f), SPARK_COUNT, SPARK, shower);

    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float walk = s->prev_walk + (s->walk - s->prev_walk) * alpha;
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(yaw, PITCH, 0.0f);
    scene.eye = vec3(0.0f, EYE_HEIGHT, EYE_IN_Z + (EYE_OUT_Z - EYE_IN_Z) * walk);
    scene.time = time;
    scene.sun_dir = vec3(-0.35f, 0.75f, -0.55f);   /* high, behind the walking eye: the yard lit as it is seen, the room shaded */
    scene.sun = SUN;
    scene.sky_zenith = (Color){ scene.sky_zenith.r * SKY_GAIN, scene.sky_zenith.g * SKY_GAIN, scene.sky_zenith.b * SKY_GAIN, 1.0f };
    scene.fog = (Color){ scene.fog.r * SKY_GAIN, scene.fog.g * SKY_GAIN, scene.fog.b * SKY_GAIN, 1.0f };
    scene.ambient = (Color){ 0.02f, 0.022f, 0.026f, 1.0f };   /* little light from everywhere: the room is dark */
    scene.sky_up = (Color){ 0.03f, 0.04f, 0.06f, 1.0f };
    scene.fog_density = 0.004f;
    scene.shadow_strength = 1.0f;   /* the roof takes all of the sun: what lights the room is the lamp alone */
    scene.lens = lens_of(s);
    depth3_end(d, r, &scene);
}

/* The readout's words for each glow (LAB_GLOW_...). */
static const char *const GLOW_WORDS[LAB_GLOWS] = {
    "GLOW: THE RENDERER'S, THRESHOLDED, OVER THE WHOLE SCENE LAYER",
    "GLOW: NONE ON THE 3D PICTURE (THE RENDERER'S LEAVES IT OUT)",
    "GLOW: THE LENS'S OWN, STRONG: 25 % OF THE LIGHT SPREAD WIDE",
    "GLOW: THE LENS'S OWN: NO THRESHOLD, %d %% OF EVERY PIXEL'S LIGHT SPREAD",   /* the share filled in */
};

static void draw_hud(const LabExposure *s, Renderer *r, bool drawn)
{
    /* The scene layer, as a game's HUD may be: after the 3D picture, never exposed by its lens. */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, 950.0f), (float)GAME_WIDTH, 170.0f, HUD_PANEL);
    lab_text(r, !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                    : s->adapting ? "ADAPTING: METERED ON THE GPU, FOLLOWING THE PICTURE BY THE TICK"
                                  : "SET: 0 EV, THE PICTURE AS DRAWN",
                   vec2(40.0f, 884.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    char glow[96];
    SDL_snprintf(glow, sizeof glow, GLOW_WORDS[SDL_clamp(s->glow, 0, LAB_GLOWS - 1)],
                 (int)SDL_lroundf(DEPTH3_LENS_GLOW_SHARE * 100.0f));   /* only the last one has a number to fill */
    lab_text(r, glow, vec2(40.0f, 918.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    lab_text(r, "ONLY THE 3D PICTURE IS EXPOSED AND GLOWS BY THE LENS: THIS TEXT AND THE HEADER KEEP THEIRS",
                   vec2(40.0f, 952.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "FIRE: ADAPTING ON / OFF   UP: GLOW   ALT: WALK OUT / BACK IN   MOVE: TURN", vec2(40.0f, 986.0f),
                   20.0f, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_exposure_draw(const LabExposure *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);
}

static void lab_exposure_bot(const LabExposure *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = tick < BOT_STILL ? 0.0f : SDL_sinf((float)(tick - BOT_STILL) * 0.008f) * 0.2f;
    in->down[ACTION_MOVE_UP] = tick >= BOT_GLOW && tick < BOT_GLOW * (BOT_GLOWS + 1) && tick % BOT_GLOW < 3;   /* 2, 4, 6 s */
    in->down[ACTION_ALT] = tick >= BOT_WALK_AT && (tick - BOT_WALK_AT) % (BOT_WALK / 2) < 3;   /* out at 9 s, back at 15 s ... */
    in->down[ACTION_FIRE] = tick >= BOT_FIRE_AT && (tick - BOT_FIRE_AT) % BOT_FIRE < 3;      /* off at 21 s, on at 33 s ... */
}

/* ---- The self-check ------------------------------------------------------------- */

/* How many of the collected vertices carry 'c' exactly. */
static int count_colour(const Vertex *v, Uint32 n, Color c)
{
    int k = 0;
    for (Uint32 i = 0; i < n; i++) k += v[i].r == c.r && v[i].g == c.g && v[i].b == c.b && v[i].a == c.a;
    return k;
}

/* EXPOSURE: the bot steps the glow to the lens's, walks out and back and
 * turns adapting off; drawn on a collecting pass, the readout drawn in the
 * scene layer after the lens's picture keeps its own colour, AUTO or set,
 * with each glow (headless: the lens touches no state of the renderer's;
 * the GPU side is the pictures'). */
static void lab_exposure_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("exposure"), 1, 1460);
    const LabExposure *s = LAB_AS(LabExposure, &run.state);
    CHECK(s->ticks == 1460 && !s->adapting && s->presses == 4);   /* ALT at 9, 15, 21 s; FIRE at 21 s */
    CHECK(s->outside && s->walk == 1.0f);                         /* out again since 21 s */
    CHECK(s->glow == LAB_GLOW_LENS && s->glow_presses == 3);       /* UP at 2, 4, 6 s */
    const Depth3Lens lens = lens_of(s), strong = lens_of(&(LabExposure){ .glow = LAB_GLOW_STRONG });
    CHECK(lens.glow == DEPTH3_GLOW_LENS && lens.glow_share == DEPTH3_LENS_GLOW_SHARE && lens.exposure == DEPTH3_EXPOSURE_MANUAL);
    CHECK(strong.glow == DEPTH3_GLOW_LENS && strong.glow_share > lens.glow_share);
    CHECK(lens_of(&(LabExposure){ .glow = LAB_GLOW_RENDERER }).glow == DEPTH3_GLOW_RENDERER);
    static Vertex buffer[8192];
    static Renderer r;
    static Depth3Vertex verts[1024];
    static Depth3 d;
    LabExposure at = *s;
    int marks[2 * LAB_GLOWS] = { 0 };
    for (int k = 0; k < 2 * LAB_GLOWS; k++) {
        const int adapting = k % 2;
        at.adapting = adapting == 1;
        at.glow = k / 2;
        renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
        (void)renderer_begin_frame(&r);
        depth3_begin_collect(&d, verts, SDL_arraysize(verts));
        draw_world(&at, &d, &r, 1.0f, 1.0f);
        draw_hud(&at, &r, true);
        marks[k] = count_colour(buffer, renderer_stats(&r).vertices, HUD_PANEL);
        CHECK(d.dropped == 0 && d.count > 0);
        depth3_shutdown(&d);
        renderer_end_frame(&r);
    }
    for (int k = 1; k < 2 * LAB_GLOWS; k++) CHECK(marks[0] > 0 && marks[k] == marks[0]);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(exposure, LabExposure, "EXPOSURE", "A SCENE'S OWN LENS: ADAPTING, AND A GLOW OF ITS OWN. FIRE: ADAPT  UP: GLOW  ALT: WALK",
           "lit", lab_exposure_check);
