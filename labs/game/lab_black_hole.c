/* =============================================================================
 * game/lab_black_hole.c: the BLACK HOLE lab, a black hole in the lit pass's sky
 *
 * What it shows: Depth3Scene.hole (render3d/depth3d.h; the physics in
 * render3d/blackhole3d.h). The engine's default hole, depth3_black_hole_default:
 * a 0.05 rad shadow low in the south-east (a hole of 1e9 suns about
 * 1,000 AU away), its accretion disc tilted 15 degrees from edge on. Seen
 * are the shadow, the thin photon ring round it, the disc in front and its
 * far side bent over the top and under the bottom of the shadow, the side
 * of the disc coming towards the eye brighter and bluer than the other, and,
 * in space, the stars and the galaxy bent round the hole. The disc's streaks
 * and hot spots go round at their orbits' speeds (inner faster) by a
 * time-lapsed clock.
 *   ALT: the next sky: space, a planet's sky by day, the same at night.
 *   FIRE: the disc's clock: 45,000 times (an inner orbit in about ten
 *         seconds), 400,000 times, stopped.
 *   MOVE: look round.
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 *
 * Two parts:
 *   the RULES (start, update): the disc's clock, run at the chosen
 *     time-lapse and added up tick by tick (so a change of speed never
 *     jumps the disc), which sky, and the view's turn. Pure.
 *   the DRAW SIDE: the engine's sky box (Depth3Scene.sky_box) with the
 *     default black hole in it, a dark ground under a planet's sky, and
 *     the HUD. Nothing of the lab's own on the GPU.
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
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabBlackHole {
    double disc_clock, prev_disc_clock;   /* seconds of the disc's own time (prev_: last tick's) */
    int    speed;                         /* which time-lapse (FIRE): 0, 1 or 2 */
    int    sky;                           /* 0 space, 1 day, 2 night (ALT) */
    float  yaw, prev_yaw;                 /* the view's turn from looking at the hole, radians */
    float  pitch, prev_pitch;             /* and its nod (down > 0) */
    int    presses;                       /* how many times FIRE or ALT was pressed (the tests read it) */
} LabBlackHole;

/* Starts the lab: space, the clock at 45,000 times, looking at the hole. */
static void lab_black_hole_start(LabBlackHole *s, Uint64 seed);

/* One tick: the disc's clock runs on, FIRE changes its speed, ALT the sky, MOVE turns the view. */
static void lab_black_hole_update(LabBlackHole *s, const LabTick *t);

/* The sky with its black hole (and the ground under a planet's sky) through the labs' lit pass, then the HUD. */
static void lab_black_hole_draw(const LabBlackHole *s, Renderer *r, float alpha, float time);

/* Taps ALT at 5 and 10 seconds (space, then day, then night), then every 5 s. */
static void lab_black_hole_bot(const LabBlackHole *s, Input *in, Uint64 tick);

/* The disc's clock against the lab's: an inner orbit of a hole of 1e9 suns
 * takes 5.3 days; 45,000 times shows it in about ten seconds. */
static const double SPEEDS[] = { 45000.0, 400000.0, 0.0 };
static const char *const SPEED_WORDS[] = {
    "DISC CLOCK 45,000 TIMES: AN INNER ORBIT IN 10 S",
    "DISC CLOCK 400,000 TIMES: AN INNER ORBIT IN 1.1 S",
    "DISC CLOCK STOPPED",
};
static const char *const SKY_WORDS[] = { "SKY: SPACE", "SKY: A PLANET'S, BY DAY", "SKY: A PLANET'S, AT NIGHT" };
enum { SPEED_COUNT = 3, SKY_COUNT = 3 };

static const float TURN_RATE   = 0.6f;     /* radians a second the view turns with MOVE held */
static const float PITCH_LIMIT = 1.2f;     /* the farthest it nods either way */
static const float FOV_DEG     = 64.0f;    /* the view across: the shadow about 90 pixels round on 1920 */
static const float LOOK_ABOVE  = 0.10f;    /* the view's middle this far (radians) below the hole */
static const float EYE_Y       = 2.0f;     /* metres above the ground */
static const float GROUND_HALF = 4000.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 880.0f;   /* the first HUD line's top */
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;    /* between HUD lines */
static const Uint64 BOT_EVERY  = 300;      /* ticks between the bot's ALT taps (5 s) */

/* Colours and light: art direction, so they stay in code. */
static const Color GROUND      = { 0.16f, 0.17f, 0.16f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color NIGHT_FOG   = { 0.015f, 0.02f, 0.035f, 1.0f };
static const Color NIGHT_SKY   = { 0.004f, 0.008f, 0.02f, 1.0f };
static const Color NIGHT_SUN   = { 0.0f, 0.0f, 0.0f, 1.0f };
static const Color NIGHT_AMB   = { 0.02f, 0.02f, 0.03f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_black_hole_start(LabBlackHole *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->disc_clock = s->prev_disc_clock = 0.0;
    s->speed = 0;
    s->sky = 0;
    s->yaw = s->prev_yaw = 0.0f;
    s->pitch = s->prev_pitch = 0.0f;
}

static void lab_black_hole_update(LabBlackHole *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_disc_clock = s->disc_clock;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->disc_clock += (double)t->dt * SPEEDS[s->speed];
    if (input_pressed(in, ACTION_FIRE)) {
        s->speed = (s->speed + 1) % SPEED_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->speed, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->sky = (s->sky + 1) % SKY_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->sky, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw += in->move_x * TURN_RATE * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->move_y * TURN_RATE * t->dt, -PITCH_LIMIT, PITCH_LIMIT);
}

/* ---- The draw side ---------------------------------------------------------- */

/* The scene: the default sky and sun, or space, or night; and the hole. */
static void fill_scene(const LabBlackHole *s, Depth3Scene *scene, const Depth3BlackHole *hole, float alpha, float time)
{
    depth3_scene_default(scene);
    /* Looking at the hole, a little below it, turned by MOVE. */
    const Vec3 d = hole->dir;
    const float yaw = SDL_atan2f(d.x, d.z) + s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float pitch = -SDL_asinf(d.y) + LOOK_ABOVE + s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene->eye = vec3(0.0f, EYE_Y, 0.0f);
    scene->fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene->time = time;
    scene->hole = *hole;
    scene->hole.clock = s->prev_disc_clock + (s->disc_clock - s->prev_disc_clock) * (double)alpha;
    scene->fog_density = 0.0008f;
    scene->cloud_cover = 0.25f;
    if (s->sky == 0) {
        scene->sky = DEPTH3_SKY_SPACE;
        scene->planet_radius = 0.0f;
    } else if (s->sky == 2) {
        scene->sun_dir = vec3(0.3f, -0.5f, 0.6f);   /* below the horizon */
        scene->sun = NIGHT_SUN;
        scene->fog = NIGHT_FOG;
        scene->sky_zenith = NIGHT_SKY;
        scene->ambient = NIGHT_AMB;
        scene->sky_up = NIGHT_AMB;
        scene->cloud_cover = 0.0f;
        scene->planet_radius = 0.0f;
    }
}

static void draw_sky(const LabBlackHole *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3BlackHole hole;
    depth3_black_hole_default(&hole);   /* the engine's own: what this lab shows */
    Depth3Scene scene;
    fill_scene(s, &scene, &hole, alpha, time);
    if (s->sky != 0) {   /* the ground under a planet's sky; space has none */
        const Vec3 ground[4] = {
            { -GROUND_HALF, 0.0f, -GROUND_HALF }, { GROUND_HALF, 0.0f, -GROUND_HALF },
            { GROUND_HALF, 0.0f, GROUND_HALF }, { -GROUND_HALF, 0.0f, GROUND_HALF },
        };
        depth3_polygon(d, ground, 4, vec3(0.0f, 1.0f, 0.0f), GROUND, 0.0f, DEPTH3_PATTERN_SAND);
    }
    depth3_end(d, r, &scene);   /* the sky box (scene.sky_box) is the engine's: drawn after the ground */
}

static void draw_hud(const LabBlackHole *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 3.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "1E9 SUNS 1,000 AU AWAY: SHADOW - PHOTON RING - DISC BENT OVER AND UNDER - ONE SIDE BOOSTED"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, SKY_WORDS[s->sky], vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, SPEED_WORDS[s->speed], vec2(HUD_X + 560.0f, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "ALT: THE NEXT SKY   FIRE: THE DISC'S CLOCK   MOVE: LOOK ROUND", vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_black_hole_draw(const LabBlackHole *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_sky(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_black_hole_bot(const LabBlackHole *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 at = tick % BOT_EVERY;
    in->down[ACTION_ALT] = tick >= BOT_EVERY && at < 3;   /* a tap at 5 s, 10 s, ... */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(black_hole, LabBlackHole, "BLACK HOLE", "A BLACK HOLE IN THE SKY: BENT LIGHT - A DISC BOOSTED AND TURNING. ALT: SKY  FIRE: CLOCK", "lit", NULL);
