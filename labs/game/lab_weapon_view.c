/* =============================================================================
 * game/lab_weapon_view.c: the WEAPON VIEW lab, a gun held in a first-person view
 *
 * The lab of render3d/viewmodel3d.h. A first-person view over a floor with
 * a few props on it, and a gun in the lower right of the view. The gun's
 * SHAPE is the lab's own (a few boxes and a tube, as a game's would be);
 * WHERE it is comes from viewmodel3_frame: it lags behind as the view
 * turns and catches up, bobs as the player walks, rolls into a sidestep,
 * jumps back and up at a shot, and sinks out of the view when put away.
 * The flash and the tracer start at the muzzle's point in the world
 * (viewmodel3_point), so they leave the barrel wherever the gun has swung.
 *
 * A, D or the LOOK axis: turn. W, S: walk on the spot (the bob). FIRE: a
 * shot. ALT: put the gun away, or draw it again.
 *
 * The state is plain numbers: the view's angles and how fast they change,
 * the walk's phase, the shot's age, how far the gun is raised.
 *
 * Three parts:
 *   the RULES (start, update): the view's angle and its rate of turn, the
 *     walk, the shot's age, the raise. Pure.
 *   the GUN: the lab's own shape, drawn in the frame viewmodel3_frame gives.
 *   the DRAW: a floor and a few props, then the gun, through the lit pass.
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
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_surface.h"
#include "render3d/orient3d.h"
#include "render3d/props3d_fittings.h"
#include "render3d/viewmodel3d.h"
#include "game/labs_gpu.h"
#include "game/lab_surface.h"   /* the baked surfaces every lab shares */

typedef struct LabWeaponView {
    float yaw, prev_yaw;       /* the view's turn, radians (prev_: last tick's, for a smooth draw) */
    float turn_rate;           /* radians a second it is turning now (the sway) */
    float walk, prev_walk;     /* the walk's phase, radians */
    float stride;              /* 0 standing .. 1 walking, eased */
    float strafe;              /* -1 .. 1, eased: the sidestep's roll */
    float shot_age;            /* seconds since the last shot (large: none yet) */
    float raised;              /* 0 put away .. 1 held up, eased towards 'up' */
    bool  up;                  /* the gun is drawn (ALT puts it away) */
    int   shots;               /* how many shots were fired (the tests read it) */
} LabWeaponView;

/* Starts the lab: looking north, standing, the gun up, no shot yet. */
static void lab_weapon_view_start(LabWeaponView *s, Uint64 seed);

/* One tick: the view turns, the walk goes on, FIRE shoots (if the gun is up), ALT puts it away or draws it. */
static void lab_weapon_view_update(LabWeaponView *s, const LabTick *t);

/* The view through the labs' lit pass with the gun in it (nothing 3D without a GPU), then the HUD. */
static void lab_weapon_view_draw(const LabWeaponView *s, Renderer *r, float alpha, float time);

/* Turns to and fro, walks now and then, fires twice a second, puts the gun away and draws it again. */
static void lab_weapon_view_bot(const LabWeaponView *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float TURN_RATE   = 1.8f;     /* the view's turn at a full push, radians a second */
static const float WALK_RATE   = 9.0f;     /* the walk's phase at a full stride, radians a second */
static const float EASE        = 8.0f;     /* how fast the stride, the sidestep and the raise follow, per second */
static const float KICK_TIME   = 0.2f;     /* seconds a shot's kick lasts */
static const float SHOT_GAP    = 0.25f;    /* seconds between two shots */
static const float NO_SHOT     = 100.0f;   /* a shot age that means "none yet" */
static const float EYE_HEIGHT  = 1.6f;
static const float FLOOR_HALF  = 14.0f;
static const float SKY_HALF    = 800.0f;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;
static const Vec3  MUZZLE      = { 0.0f, 0.035f, 0.5f };   /* the gun's muzzle, in its own coordinates */

enum { TILES = 2, METAL = 4, PLATING = 5 };   /* the shared surfaces' numbers (game/lab_surface.c) */

static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_weapon_view_start(LabWeaponView *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->up = true;
    s->raised = 1.0f;
    s->shot_age = NO_SHOT;
}

static void lab_weapon_view_update(LabWeaponView *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_walk = s->walk;
    s->turn_rate = (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE;
    s->yaw += s->turn_rate * t->dt;
    const float turn = 2.0f * SDL_PI_F;   /* kept within one turn either way, prev_ moved with it */
    if (s->yaw > turn)  { s->yaw -= turn; s->prev_yaw -= turn; }
    if (s->yaw < -turn) { s->yaw += turn; s->prev_yaw += turn; }
    const bool walking = in->move_y != 0.0f || in->axis[AXIS_MOVE_Y] != 0.0f;
    const float k = SDL_min(EASE * t->dt, 1.0f);
    s->stride += ((walking ? 1.0f : 0.0f) - s->stride) * k;
    s->strafe += (SDL_clamp(in->move_x + in->axis[AXIS_MOVE_X], -1.0f, 1.0f) - s->strafe) * k;
    s->walk += WALK_RATE * s->stride * t->dt;
    if (s->walk > turn) { s->walk -= turn; s->prev_walk -= turn; }
    if (input_pressed(in, ACTION_ALT)) s->up = !s->up;
    s->raised += ((s->up ? 1.0f : 0.0f) - s->raised) * k;
    s->shot_age = SDL_min(s->shot_age + t->dt, NO_SHOT);
    if (in->down[ACTION_FIRE] && s->up && s->raised > 0.9f && s->shot_age >= SHOT_GAP) {
        s->shot_age = 0.0f;
        s->shots++;
        lab_emit(t, EVT_LAB_PING, s->shots, (float)GAME_WIDTH * 0.7f);
    }
}

/* ---- The gun: the lab's own shape, in the frame the kit gives ------------------ */

static void draw_gun(Depth3 *d, const Frame3 *f, float kick, Vec3 eye)
{
    const Paint steel = { { 0.20f, 0.22f, 0.25f, 1 }, 0.02f }, grip = { { 0.10f, 0.09f, 0.08f, 1 }, 0.02f };
    const Paint plate = { { 0.55f, 0.56f, 0.52f, 1 }, 0.02f }, lamp = { { 0.3f, 0.9f, 1.0f, 1 }, 1.6f };
    depth3_set_shine(d, 0.3f, 0.5f);
    shape_chamfer_box_in(d, f, vec3(0, 0.03f, 0.12f), vec3(0.03f, 0.045f, 0.17f), 0.01f, plate);    /* the receiver */
    shape_chamfer_box_in(d, f, vec3(0, 0.085f, 0.06f), vec3(0.018f, 0.012f, 0.09f), 0.004f, steel);   /* a sight rail */
    shape_tube_in(d, f, vec3(0, 0.035f, 0.26f), vec3(0, 0.035f, MUZZLE.z), 0.02f, 0.02f, 8, steel);    /* the barrel */
    shape_tube_in(d, f, vec3(0, 0.035f, MUZZLE.z - 0.07f), MUZZLE, 0.028f, 0.028f, 8, steel);         /* its brake */
    shape_box_in(d, f, vec3(0.031f, 0.04f, 0.1f), vec3(0.002f, 0.012f, 0.07f), lamp);                 /* a charge strip */
    depth3_set_shine(d, 0.0f, 0.0f);
    const Frame3 handle = frame3_turn(frame3_move(*f, vec3(0, -0.02f, 0.0f)), -0.3f, 0.0f, 0.0f);
    shape_chamfer_box_in(d, &handle, vec3(0, -0.06f, 0), vec3(0.022f, 0.07f, 0.03f), 0.008f, grip);
    shape_box_in(d, f, vec3(0, -0.035f, 0.14f), vec3(0.02f, 0.035f, 0.035f), grip);                    /* the magazine */
    if (kick <= 0.3f) return;
    /* The flash and the tracer, from the muzzle's point in the world. */
    const Vec3 muzzle = viewmodel3_point(f, MUZZLE);
    shape_tube_in(d, f, MUZZLE, vec3(MUZZLE.x, MUZZLE.y, MUZZLE.z + 0.16f * kick), 0.035f, 0.0f, 6, (Paint){ { 1.0f, 0.8f, 0.4f, 1 }, 3.0f * kick });
    shape_streak(d, vec3_add(muzzle, vec3_scale(f->z, 1.0f)), vec3_add(muzzle, vec3_scale(f->z, 9.0f)), 0.006f, 0.012f, eye,
                 (Paint){ { 1.0f, 0.8f, 0.4f, 1 }, 2.0f * kick });
}

/* ---- The draw side ----------------------------------------------------------- */

/* Something to look at: a tiled floor, crates, a console, a locker, a tank, a railing. */
static void draw_place(Depth3 *d, float time)
{
    const float x = FLOOR_HALF;
    const Vec3 ground[4] = { vec3(-x, 0, -x), vec3(x, 0, -x), vec3(x, 0, x), vec3(-x, 0, x) };
    depth3_set_surface(d, TILES);
    depth3_polygon(d, ground, 4, vec3(0, 1, 0), (Color){ 0.6f, 0.6f, 0.62f, 1.0f }, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_set_surface(d, 0);
    Props3Crate crate = props3_crate_default();
    crate.skin = props3_skin(METAL, PLATING, 0.5f);
    for (int i = 0; i < 6; i++) {
        const float a = 1.05f * (float)i;
        const Frame3 f = frame3_yaw(vec3(SDL_sinf(a) * 5.0f, 0.0f, SDL_cosf(a) * 5.0f), a * 1.7f);
        props3_crate(d, &f, &crate);
    }
    Props3Console console = props3_console_default();
    console.skin = props3_skin(PLATING, METAL, 0.5f);
    const Frame3 at_console = frame3_yaw(vec3(0.0f, 0.0f, 3.2f), SDL_PI_F);
    props3_console(d, &at_console, &console, time);
    Props3Tank tank = props3_tank_default(true);
    tank.skin = props3_skin(PLATING, METAL, 0.5f);
    tank.skin.tint = (Color){ 1.0f, 0.6f, 0.3f, 1.0f };
    const Frame3 at_tank = frame3_yaw(vec3(-3.4f, 0.0f, -2.0f), 0.6f);
    props3_tank(d, &at_tank, &tank);
    Props3Locker locker = props3_locker_default();
    locker.skin = props3_skin(PLATING, PLATING, 0.6f);
    const Frame3 at_locker = frame3_yaw(vec3(3.2f, 0.0f, -2.4f), -2.2f);
    props3_locker(d, &at_locker, &locker);
}

static void draw_view(const LabWeaponView *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    lab_surface_load(d, false);
    if (!depth3_begin(d, r)) return;
    draw_place(d, time);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, EYE_HEIGHT, 0.0f);
    scene.view = basis3_from_yaw_pitch_roll(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, 0.05f, 0.0f);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = 128;
    scene.fog_density = 0.004f;
    /* The gun: its tuning, what is happening now, the frame, then the lab's shape in it. */
    const ViewModel3 gun = viewmodel3_default();
    const ViewModel3State now = { .turn_yaw = s->turn_rate, .walk_phase = s->prev_walk + (s->walk - s->prev_walk) * alpha, .stride = s->stride,
                                  .kick = viewmodel3_kick(s->shot_age, KICK_TIME), .raised = s->raised, .strafe = s->strafe };
    const Frame3 f = viewmodel3_frame(&gun, &now, scene.eye, &scene.view);
    draw_gun(d, &f, now.kick, scene.eye);
    depth3_add_light(d, &(Depth3Lamp){ .light = { vec3(2.0f * SDL_cosf(time * 0.5f), 3.0f, 2.0f * SDL_sinf(time * 0.5f)), 12.0f, (Color){ 1.0f, 0.9f, 0.75f, 1.0f } } });
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabWeaponView *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : !s->up ? "PUT AWAY: THE GUN SINKS OUT OF THE VIEW, ITS MUZZLE DOWN"
                               : "THE GUN'S PLACE IS THE KIT'S (SWAY - BOB - ROLL - KICK - RAISE); ITS SHAPE IS THE GAME'S";
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "A / D: TURN (IT LAGS BEHIND)   W / S: WALK (IT BOBS)   FIRE: SHOOT (IT KICKS)   ALT: PUT AWAY / DRAW",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_weapon_view_draw(const LabWeaponView *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_view(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_weapon_view_bot(const LabWeaponView *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1200;   /* every 20 s */
    in->axis[AXIS_LOOK_X] = ((tick / 150) % 2 == 0) ? 0.5f : -0.5f;              /* to and fro */
    in->axis[AXIS_MOVE_Y] = (t >= 300 && t < 600) ? -1.0f : 0.0f;                  /* walking from 5 s to 10 s */
    in->down[ACTION_FIRE] = t % 30 < 3 && t < 780;                                 /* two shots a second */
    in->down[ACTION_ALT] = (t >= 840 && t < 843) || (t >= 1020 && t < 1023);       /* away from 14 s to 17 s */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(weapon_view, LabWeaponView, "WEAPON VIEW", "A GUN IN A FIRST-PERSON VIEW: SWAY - BOB - KICK - RAISE FROM A FEW NUMBERS. FIRE: SHOOT  ALT: PUT AWAY", "lit", NULL);
