/* =============================================================================
 * game/lab_particles.c: the PARTICLES lab, smoke, sparks and bursts simulated on the GPU
 *
 * The lab of render3d/depth3d_particles.h: particles made, moved and
 * collided by a compute shader and drawn in the lit pass's blended
 * sub-pass, the CPU sending emitters only. A walled yard open to the sky,
 * seen from its south side:
 *   - SMOKE rising from a pipe at the left, a stream of puffs that swell,
 *     pale and drift east, lit by the sun and by a lamp beside the pipe;
 *   - a GRINDER at the right throwing a stream of SPARKS at the east wall:
 *     they hit it, bounce off, fall and bounce along the floor (collision
 *     with what the picture shows, on the GPU);
 *   - a gun on a post firing every second and a half: a MUZZLE FLASH;
 *   - FIRE: a BURST where the floor is struck (dust kicked up, sparks, a
 *     spray of dark drops that are gone where they land), made once at the
 *     tick it was fired, whatever the frame rate.
 * ALT: what the grinder's sparks do when they hit (bounce, die, fly
 * through, in turn). MOVE or LOOK: turn the camera. The readout counts the pool: what may
 * be in flight, born this frame, made in all, ticks stepped, kinds, cut and
 * refused; and what the GPU check found (the GPU's particles read back and
 * held to the C sums, once, on the first frame with a GPU).
 *
 * Two parts:
 *   the RULES (start, update): the camera's turn, the tick count, the last
 *     burst's tick, the sparks' hit. Pure.
 *   the DRAW: the yard's solid faces, then the emitters (emit_all: also
 *     called by the self-check on a collecting pass), then the readout.
 *     Nothing about a particle is kept here: the pass holds them on the GPU.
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
#include "core/snap.h"                 /* snap_view_is: named cameras for pictures */
#include "render/font.h"
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_lights.h"
#include "render3d/orient3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabParticles {
    float  yaw, prev_yaw;   /* the camera's turn, radians (prev_: last tick's, for a smooth draw) */
    Uint64 ticks;           /* ticks run: the particles' clock */
    Uint64 burst_tick;      /* the tick FIRE was last pressed in ... */
    bool   burst;           /* ... if it ever was */
    int    bursts;          /* how many times FIRE was pressed (the tests read it) */
    int    hit;             /* what the grinder's sparks do when they hit: a Depth3ParticleHit */
} LabParticles;

/* Starts the lab: the camera looking north, sparks that bounce. */
static void lab_particles_start(LabParticles *s, Uint64 seed);

/* One tick: the camera turns, FIRE makes a burst, ALT changes what sparks do when they hit. */
static void lab_particles_update(LabParticles *s, const LabTick *t);

/* The yard through the labs' lit pass (nothing 3D without a GPU), then the readout. */
static void lab_particles_draw(const LabParticles *s, Renderer *r, float alpha, float time);

/* Swings the camera from side to side, fires now and then, changes the hit once. */
static void lab_particles_bot(const LabParticles *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float HALF        = 5.0f;     /* the yard: from -HALF to HALF east and north */
static const float WALL        = 3.4f;     /* its walls' height */
static const float EYE_HEIGHT  = 1.7f;
static const float EYE_Z       = -4.4f;
static const float EYE_PITCH   = -0.05f;
static const float TURN_RATE   = 0.6f;     /* radians a second at a full push */
static const float TURN_MAX    = 1.0f;
static const float FOG         = 0.02f;
static const float SKY_HALF    = 800.0f;
static const Vec3  CHIMNEY     = { -2.8f, 1.15f, 2.4f };   /* the pipe's mouth */
static const float SMOKE_RATE  = 14.0f;    /* puffs a second */
static const Vec3  LAMP_AT     = { -2.0f, 2.2f, 1.6f };
static const float LAMP_REACH  = 6.0f;
static const Vec3  SPARK_AT    = { 3.2f, 1.0f, 1.0f };     /* the grinder's wheel, 1.8 m from the east wall */
static const float SPARK_RATE  = 160.0f;   /* sparks a second */
static const Vec3  STRIKE_AT   = { 0.0f, 0.02f, 0.6f };    /* where FIRE strikes the floor */
enum { SPARK_COUNT = 60, DUST_COUNT = 24, DROP_COUNT = 40, BURST_RECENT = 30 };   /* BURST_RECENT: ticks a burst is still given */
static const Vec3  MUZZLE      = { -0.9f, 1.3f, -1.4f };
static const int   SHOT_TICKS  = 90;       /* a shot every second and a half */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 900.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* Colours: art direction, so they stay in code. Above 1 blooms. */
static const Color FLOOR_COLOR = { 0.34f, 0.33f, 0.32f, 1.0f };
static const Color WALL_COLOR  = { 0.46f, 0.40f, 0.34f, 1.0f };
static const Color METAL       = { 0.22f, 0.23f, 0.26f, 1.0f };
static const Color SMOKE_COLOR = { 0.06f, 0.06f, 0.06f, 0.65f };
static const Color LAMP_LIGHT  = { 2.4f, 1.6f, 0.8f, 1.0f };
static const Color SPARK_COLOR = { 7.0f, 3.4f, 1.0f, 1.0f };
static const Color DUST_COLOR  = { 0.50f, 0.45f, 0.38f, 0.6f };
static const Color DROP_COLOR  = { 0.30f, 0.02f, 0.02f, 0.95f };
static const Color FLASH_COLOR = { 8.0f, 5.5f, 2.0f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_particles_start(LabParticles *s, Uint64 seed)
{
    (void)seed;   /* no randomness here: the particles' own comes from a hash on the GPU */
    s->hit = DEPTH3_PARTICLE_BOUNCE;
}

static void lab_particles_update(LabParticles *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->yaw = SDL_clamp(s->yaw + (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt, -TURN_MAX, TURN_MAX);
    s->ticks++;
    if (input_pressed(in, ACTION_FIRE)) {
        s->burst = true;
        s->burst_tick = s->ticks;   /* this tick: the clock the draw gives includes it */
        s->bursts++;
        lab_emit(t, EVT_LAB_BOOM, s->bursts, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->hit = (s->hit + 1) % 3;   /* BOUNCE, DIE, PASS ... in turn (the enum's three) */
        lab_emit(t, EVT_LAB_PING, s->hit, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side --------------------------------------------------------------- */

static void quad(Depth3 *d, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 normal, Color color, Depth3Pattern pattern)
{
    const Vec3 corners[4] = { a, b, c, e };
    depth3_polygon(d, corners, 4, normal, color, 0.0f, pattern);
}

/* The floor, three walls, the pipe, the grinder on its stand, the gun on its post. */
static void draw_solids(Depth3 *d)
{
    const float h = HALF, w = WALL;
    quad(d, vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h), vec3(0, 1, 0), FLOOR_COLOR, DEPTH3_PATTERN_GRATING);
    quad(d, vec3(-h, 0, h), vec3(h, 0, h), vec3(h, w, h), vec3(-h, w, h), vec3(0, 0, -1), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    quad(d, vec3(h, 0, -h), vec3(h, 0, h), vec3(h, w, h), vec3(h, w, -h), vec3(-1, 0, 0), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    quad(d, vec3(-h, 0, -h), vec3(-h, 0, h), vec3(-h, w, h), vec3(-h, w, -h), vec3(1, 0, 0), WALL_COLOR, DEPTH3_PATTERN_PANELS);
    const Frame3 world = frame3_yaw(vec3(0, 0, 0), 0.0f);
    shape_box_in(d, &world, vec3(CHIMNEY.x, CHIMNEY.y * 0.5f, CHIMNEY.z), vec3(0.14f, CHIMNEY.y * 0.5f, 0.14f), (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(SPARK_AT.x - 0.25f, SPARK_AT.y * 0.5f - 0.1f, SPARK_AT.z), vec3(0.2f, SPARK_AT.y * 0.5f - 0.1f, 0.2f),
                 (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(SPARK_AT.x - 0.12f, SPARK_AT.y, SPARK_AT.z), vec3(0.1f, 0.16f, 0.03f), (Paint){ METAL, 0.3f });
    shape_box_in(d, &world, vec3(MUZZLE.x, MUZZLE.y * 0.5f - 0.1f, MUZZLE.z + 0.5f), vec3(0.06f, MUZZLE.y * 0.5f - 0.1f, 0.06f),
                 (Paint){ METAL, 0.0f });
    shape_box_in(d, &world, vec3(MUZZLE.x, MUZZLE.y, MUZZLE.z + 0.45f), vec3(0.09f, 0.1f, 0.4f), (Paint){ METAL, 0.0f });
}

/* Every emitter of the frame, at the lab's tick: the stream of smoke, the
 * grinder's stream of sparks, the gun's flash, the last burst while recent.
 * The draw calls it on the labs' pass; the self-check on a collecting one. */
static void emit_all(Depth3 *d, const LabParticles *s, float alpha)
{
    depth3_particles_clock(d, s->ticks, alpha);                  /* once a frame: the fixed tick */
    depth3_particles_smoke(d, CHIMNEY, SMOKE_RATE, SMOKE_COLOR, 1u);   /* a stream, while given */
    Depth3ParticleKind sparks = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    sparks.color_start = SPARK_COLOR;
    sparks.life_min = 1.4f;   /* long enough to come back off the wall and skip along the floor */
    sparks.life_max = 2.4f;
    sparks.hit = s->hit;
    const Depth3ParticleEmit wheel = { .at = SPARK_AT, .radius = 0.02f, .direction = { 1.0f, 0.3f, -0.45f }, .spread = 0.3f,
                                       .speed_min = 4.0f, .speed_max = 7.5f, .seed = 9u };
    (void)depth3_particles_stream(d, &sparks, &wheel, SPARK_RATE);
    const Uint64 shot = s->ticks - s->ticks % (Uint64)SHOT_TICKS;   /* the last shot's tick */
    depth3_particles_muzzle(d, MUZZLE, vec3(0.0f, 0.0f, 1.0f), FLASH_COLOR, shot);
    if (s->burst && s->ticks - s->burst_tick < BURST_RECENT) {   /* given while recent: the pass makes it once */
        depth3_particles_dust(d, STRIKE_AT, DUST_COUNT, DUST_COLOR, s->burst_tick);
        depth3_particles_sparks(d, STRIKE_AT, vec3(-1.0f, 0.6f, 0.0f), SPARK_COUNT, SPARK_COLOR, s->burst_tick);
        depth3_particles_blood(d, vec3(STRIKE_AT.x, 0.4f, STRIKE_AT.z), vec3(0.3f, 1.0f, -0.4f), DROP_COUNT, DROP_COLOR, s->burst_tick);
    }
}

/* What the GPU check found: run once, on the first frame with a GPU. */
static Depth3ParticlesCheck g_check;
static bool                 g_checked, g_check_ran;

/* The 3D half: the yard, the lamp, the emitters, the scene. */
static void draw_yard(const LabParticles *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_check_ran) {
        g_check_ran = true;
        g_checked = depth3_particles_check(d, &g_check);
        SDL_Log("particles lab: GPU check %s: %u compared, place error %.2e m, quad error %.2e, %u alive on one side only",
                g_checked ? "ran" : "could not run", (unsigned)g_check.compared, (double)g_check.place_error,
                (double)g_check.quad_error, (unsigned)g_check.wrong_alive);
    }
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, EYE_HEIGHT, EYE_Z);
    scene.view = basis3_from_yaw_pitch_roll(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, EYE_PITCH, 0.0f);
    /* Named cameras for pictures (PERDIA_VIEW, Debug builds: core/snap.h). */
    if (snap_view_is("sparks")) depth3_look_at(&scene, vec3(0.6f, 1.5f, -2.4f), vec3(4.0f, 0.5f, 0.8f), vec3(0, 1, 0));
    if (snap_view_is("smoke")) depth3_look_at(&scene, vec3(-0.6f, 1.6f, -2.2f), vec3(-2.6f, 2.4f, 2.6f), vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.fog_density = FOG;
    scene.fog_falloff = 0.0f;
    draw_solids(d);
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_AT, LAMP_REACH, LAMP_LIGHT } });
    emit_all(d, s, alpha);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabParticles *s, Renderer *r, const Depth3 *d)
{
    static const char *const HITS[3] = { "FLY THROUGH", "BOUNCE", "DIE" };   /* Depth3ParticleHit's order */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.4f), (float)GAME_WIDTH, HUD_STEP * 3.8f, (Color){ 0, 0, 0, 0.55f });
    char line[200];   /* a small buffer on the stack; SDL_snprintf never writes past its size */
    if (d == NULL) {
        SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NO PARTICLE IS MADE");
    } else {
        const Depth3ParticleStats st = depth3_particles_stats(d);
        SDL_snprintf(line, sizeof line, "IN FLIGHT AT MOST %u  BORN %u  MADE %llu  TICKS %u  KINDS %u  CUT %llu  REFUSED %u",
                     (unsigned)st.in_flight, (unsigned)st.born, (unsigned long long)st.emitted, (unsigned)st.steps,
                     (unsigned)st.kinds, (unsigned long long)st.cut, (unsigned)st.dropped);
    }
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    if (g_checked) {
        SDL_snprintf(line, sizeof line, "GPU AGAINST C: %u COMPARED, PLACES %.1e M, QUADS %.1e, LIVES DIFFER %u",
                     (unsigned)g_check.compared, (double)g_check.place_error, (double)g_check.quad_error, (unsigned)g_check.wrong_alive);
    } else {
        SDL_snprintf(line, sizeof line, "GPU AGAINST C: NOT CHECKED");
    }
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "FIRE: A BURST ON THE FLOOR   ALT: SPARKS THAT HIT %s   ARROWS: TURN THE CAMERA",
                 HITS[SDL_clamp(s->hit, 0, 2)]);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_particles_draw(const LabParticles *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_yard(s, d, r, alpha, time);
    draw_hud(s, r, d);           /* after depth3_end: the 3D picture is under it */
}

static void lab_particles_bot(const LabParticles *s, Input *in, Uint64 tick)
{
    (void)s;
    /* Four seconds a leg: left, back, right, back. */
    static const float LEG[4] = { -0.3f, 0.3f, 0.3f, -0.3f };
    in->axis[AXIS_LOOK_X] = LEG[(tick / 240) % 4];
    const Uint64 t = tick % 1200;                                          /* every 20 s: */
    in->down[ACTION_FIRE] = (t >= 60 && t < 63) || (t >= 300 && t < 303) || (t >= 540 && t < 543);   /* bursts at 1, 5 and 9 s */
    in->down[ACTION_ALT] = (t >= 720 && t < 723) || (t >= 960 && t < 963) || (t >= 1080 && t < 1083);   /* the hit round all three */
}

/* ---- The self-check ------------------------------------------------------------ */

/* The lab's emitters on a collecting pass at 'ticks' (a frame drawn then): the frame's plan made. */
static void collect_frame(Depth3 *d, LabParticles *s, Uint64 ticks)
{
    s->ticks = ticks;
    CHECK(depth3_begin(d, NULL));
    emit_all(d, s, 0.5f);
    depth3_end(d, NULL, NULL);   /* a collecting pass makes the frame's plan too */
}

/* PARTICLES: the bot's three bursts and three changes of the hit in twenty
 * seconds; and, on a collecting pass, the lab's emitters: a burst made once
 * however the frames fall (twice drawn in one tick, then a frame of four
 * ticks), the smoke and the sparks at their rates, nothing refused. */
static void lab_particles_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("particles"), 1, 1200);
    const LabParticles *s = LAB_AS(LabParticles, &run.state);
    CHECK(s->bursts == 3 && s->hit == DEPTH3_PARTICLE_BOUNCE && s->ticks == 1200 && s->burst_tick > 540 && s->burst_tick < 545);
    static Depth3Vertex verts[64];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 64);
    LabParticles at = *s;
    at.burst_tick = 102;
    collect_frame(&d, &at, 100);   /* the first frame: its own tick */
    collect_frame(&d, &at, 101);
    collect_frame(&d, &at, 101);   /* the same tick drawn again */
    collect_frame(&d, &at, 105);   /* ticks 102 to 105: the burst's */
    Uint64 made = depth3_particles_stats(&d).emitted;
    for (Uint64 t = 106; t < 166; t++) collect_frame(&d, &at, t);   /* a second more, the burst still recent at first */
    const Depth3ParticleStats st = depth3_particles_stats(&d);
    const Uint64 per_second = (Uint64)(SMOKE_RATE + SPARK_RATE);
    CHECK(made >= DUST_COUNT + SPARK_COUNT + DROP_COUNT && made < DUST_COUNT + SPARK_COUNT + DROP_COUNT + 20);
    CHECK(st.emitted - made >= per_second - 2 && st.emitted - made <= per_second + 2);   /* no shot: the last was at tick 90 */
    CHECK(st.dropped == 0 && st.cut == 0);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(particles, LabParticles, "PARTICLES", "SMOKE, SPARKS AND BURSTS SIMULATED ON THE GPU. FIRE: BURST  ALT: HIT", "lit", lab_particles_check);
