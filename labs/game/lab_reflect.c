/* =============================================================================
 * game/lab_reflect.c: the REFLECTIONS lab, shiny faces in the lit pass
 *
 * What it shows: Depth3Scene.sky_cube, reflect_strength, reflect_studio and highlight_max,
 * depth3_material_shine and depth3_set_shine (render3d/depth3d.h; the work
 * in render3d/depth3d_reflect.c). Five faceted spheres in a row on a dark
 * floor, under space's sky with the engine's default wormhole in it (the
 * bright thing to see mirrored), lit by the scene's sun and two lamps.
 * From left to right their shine and gloss (how much of a face is a mirror,
 * and satin to polished):
 *   (0, 0) plain, (0.6, 0.15) satin, (0.75, 0.5) brushed,
 *   (0.9, 0.85) polished, (1, 1) a mirror.
 * Every facet is flat, at its own angle, and the spheres turn slowly, so
 * the mirrored sky and the highlights jump from facet to facet.
 *   ALT:  the albedo of all five: silver, gold, copper-red.
 *   FIRE: what the shiny faces mirror: the sky (sky_cube 256), then the
 *         STUDIO (reflect_studio 1 and no cube map: a soft lamp overhead and
 *         a strip of light, for a world whose sky is black), then nothing
 *         (a shiny face keeps only its highlights, cut off at the scene's
 *         highlight_max: small even discs, not flashes).
 *   MOVE: turn the view round the row.
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 *
 * Two parts:
 *   the RULES (start, update): which albedo, reflections on or off, the
 *     view's turn and the spheres' turn. Pure: no drawing, no clock but the
 *     LabTick's step.
 *   the DRAW SIDE: five faceted spheres streamed each frame with
 *     depth3_polygon (one flat polygon a facet, its own normal), each after
 *     depth3_set_shine with its shine and gloss; a dark floor with no shine;
 *     two lamps (depth3_add_light); and the scene: space's sky with the
 *     engine's default wormhole, the engine's sky box (which the sky's cube
 *     map is drawn from) and sky_cube 256 or 0. Nothing of the lab's own on
 *     the GPU: the cube map is the pass's, made again only when the sky
 *     changes.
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
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

typedef struct LabReflect {
    int    albedo;                        /* which albedo (ALT): 0 silver, 1 gold, 2 copper-red */
    int    reflect;                       /* what is mirrored (FIRE): MIRROR_SKY at the start */
    float  yaw, prev_yaw;                 /* the view's turn round the row, radians */
    float  pitch, prev_pitch;             /* and how far it looks down on it (down > 0) */
    float  spin, prev_spin;               /* the spheres' turn about their axis, radians (kept below 2 pi) */
    int    presses;                       /* how many times FIRE or ALT was pressed (the tests read it) */
} LabReflect;

/* Starts the lab: silver, reflections on, the view a little to the right of the row's front. */
static void lab_reflect_start(LabReflect *s, Uint64 seed);

/* One tick: ALT the next albedo, FIRE the reflections on / off, MOVE turns the view, the spheres turn. */
static void lab_reflect_update(LabReflect *s, const LabTick *t);

/* The five spheres, the floor and the sky through the labs' lit pass, then the HUD. */
static void lab_reflect_draw(const LabReflect *s, Renderer *r, float alpha, float time);

/* Turns the view slowly; taps ALT every 5 s, and FIRE at 12.5 s and every 15 s after. */
static void lab_reflect_bot(const LabReflect *s, Input *in, Uint64 tick);

/* The five spheres' finish, left to right, and the albedos ALT steps
 * through with the words the HUD prints. Arrays of the same length are
 * read with the same index. */
static const float SHINES[] = { 0.0f, 0.6f, 0.75f, 0.9f, 1.0f };   /* how much of a face is a mirror */
static const float GLOSSES[] = { 0.0f, 0.15f, 0.5f, 0.85f, 1.0f }; /* satin (0) to polished (1) */
static const Color ALBEDOS[] = {
    { 0.62f, 0.64f, 0.66f, 1.0f },   /* silver */
    { 0.95f, 0.72f, 0.35f, 1.0f },   /* gold */
    { 0.85f, 0.35f, 0.25f, 1.0f },   /* copper-red */
};
static const char *const ALBEDO_WORDS[] = {
    "ALBEDO: SILVER (0.62, 0.64, 0.66)",
    "ALBEDO: GOLD (0.95, 0.72, 0.35)",
    "ALBEDO: COPPER-RED (0.85, 0.35, 0.25)",
};
enum { SHAPE_COUNT = 5, ALBEDO_COUNT = 3 };
enum { MIRROR_SKY, MIRROR_STUDIO, MIRROR_NONE, MIRROR_COUNT };   /* LabReflect.reflect */

/* A sphere of LON x LAT flat facets: LON round its waist, LAT from pole to
 * pole (the rows at the poles are triangles, the rest flat quads). */
enum { LON = 12, LAT = 8 };

static const int   CUBE_SIZE    = 256;     /* texels a side of the sky's cube map, reflections on */
static const float RADIUS       = 0.5f;    /* metres: each sphere */
static const float SPACING      = 1.3f;    /* metres between the spheres' middles */
static const float LIFT         = 0.05f;   /* their lowest point this far above the floor */
static const float TILT         = 0.35f;   /* radians their axis leans, so the poles' facets show too */
static const float SPIN_RATE    = 0.25f;   /* radians a second they turn */
static const float FLOOR_HALF   = 8.0f;    /* metres: half the floor's side */
static const float ORBIT_DIST   = 5.2f;    /* metres from the eye to the row's middle */
static const float START_YAW    = 0.3f;    /* the view starts turned this far right: the wormhole in the picture */
static const float START_PITCH  = 0.22f;   /* and looking this far down on the row */
static const float PITCH_MIN    = 0.02f;   /* the view's nod is kept between these (above the floor) */
static const float PITCH_MAX    = 1.1f;
static const float TURN_RATE    = 0.6f;    /* radians a second the view turns with MOVE held */
static const float FOV_DEG      = 70.0f;   /* the view across */
static const float LAMP_REACH   = 5.0f;    /* metres each lamp lights */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 860.0f;  /* the first HUD line's top */
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 34.0f;   /* between HUD lines */
static const float BOT_TURN     = 0.15f;   /* how hard the bot holds MOVE right */
static const Uint64 BOT_EVERY   = 300;     /* ticks between the bot's ALT taps (5 s) */
static const Uint64 BOT_FIRE    = 900;     /* ticks between its FIRE taps (15 s) */
static const Uint64 BOT_OFFSET  = 150;     /* FIRE 2.5 s before every third ALT tap, so the two never land together */

/* Colours and places of light: art direction, so they stay in code. */
static const Color FLOOR_COLOR  = { 0.05f, 0.05f, 0.06f, 1.0f };
static const Vec3  LAMP_A_AT    = { -1.4f, 1.5f, -1.3f };   /* in front of the row, left: warm */
static const Color LAMP_A       = { 1.6f, 1.2f, 0.8f, 1.0f };
static const Vec3  LAMP_B_AT    = { 1.6f, 1.2f, -1.1f };    /* in front, right: cool */
static const Color LAMP_B       = { 0.7f, 0.9f, 1.6f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_reflect_start(LabReflect *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->albedo = 0;
    s->reflect = MIRROR_SKY;
    s->yaw = s->prev_yaw = START_YAW;
    s->pitch = s->prev_pitch = START_PITCH;
    s->spin = s->prev_spin = 0.0f;
}

static void lab_reflect_update(LabReflect *s, const LabTick *t)
{
    const Input *in = t->in;   /* read only: the lab never changes its input */
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_spin = s->spin;
    if (input_pressed(in, ACTION_ALT)) {
        s->albedo = (s->albedo + 1) % ALBEDO_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->albedo, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_FIRE)) {
        s->reflect = (s->reflect + 1) % MIRROR_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->reflect, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw += in->move_x * TURN_RATE * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->move_y * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
    s->spin += SPIN_RATE * t->dt;
    if (s->spin > 2.0f * SDL_PI_F) {   /* both back by a whole turn: the step between them, which alpha reads, stays */
        s->spin -= 2.0f * SDL_PI_F;
        s->prev_spin -= 2.0f * SDL_PI_F;
    }
}

/* ---- The draw side ---------------------------------------------------------- */

/* A corner of the faceted sphere: row 'i' (0 the top pole .. LAT the bottom
 * one), column 'j' (round the waist), turned by 'turn' and moved to 'middle'. */
static Vec3 sphere_point(int i, int j, const Basis3 *turn, Vec3 middle)
{
    const float th = SDL_PI_F * (float)i / (float)LAT;
    const float ph = 2.0f * SDL_PI_F * (float)j / (float)LON;
    const Vec3 local = vec3(SDL_sinf(th) * SDL_cosf(ph) * RADIUS, SDL_cosf(th) * RADIUS,
                            SDL_sinf(th) * SDL_sinf(ph) * RADIUS);
    return vec3_add(middle, basis3_to_world(turn, local));
}

/* One sphere, facet by facet, in the albedo and with the shine set before.
 * Each facet's normal is its own plane's (flat shading: the point of the
 * lab), from its diagonals, turned to face out of the sphere. */
static void draw_sphere(Depth3 *d, const Basis3 *turn, Vec3 middle, Color albedo)
{
    for (int i = 0; i < LAT; i++) {
        for (int j = 0; j < LON; j++) {
            Vec3 q[4];   /* the facet's corners in order round its edge (a pole's row: three) */
            int n = 0;
            q[n++] = sphere_point(i, j, turn, middle);
            if (i > 0) q[n++] = sphere_point(i, j + 1, turn, middle);           /* not the top pole twice */
            q[n++] = sphere_point(i + 1, j + 1, turn, middle);
            if (i + 1 < LAT) q[n++] = sphere_point(i + 1, j, turn, middle);     /* not the bottom pole twice */
            const Vec3 across = vec3_cross(vec3_sub(q[2], q[0]), vec3_sub(q[n - 1], q[1]));
            Vec3 normal = vec3_normalise(across, vec3(0.0f, 1.0f, 0.0f));
            if (vec3_dot(normal, vec3_sub(q[0], middle)) < 0.0f) normal = vec3_scale(normal, -1.0f);
            depth3_polygon(d, q, n, normal, albedo, 0.0f, DEPTH3_PATTERN_PLAIN);
        }
    }
}

/* The scene: space's sky with the engine's wormhole, the sun, no fog, the
 * view orbiting the row's middle, the cube map on or off. 'scene' is filled (out). */
static void fill_scene(const LabReflect *s, Depth3Scene *scene, float alpha, float time)
{
    depth3_scene_default(scene);   /* its sky_box (1e7 m) stays: the cube map is drawn from it */
    depth3_wormhole_default(&scene->wormhole);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float pitch = s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    const Vec3 middle = vec3(0.0f, RADIUS + LIFT, 0.0f);
    scene->eye = vec3_sub(middle, vec3_scale(scene->view.forward, ORBIT_DIST));
    scene->fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->planet_radius = 0.0f;
    scene->fog_density = 0.0f;
    scene->sky_cube = s->reflect == MIRROR_SKY ? CUBE_SIZE : 0;
    scene->reflect_strength = 1.0f;
    scene->reflect_studio = s->reflect == MIRROR_STUDIO ? 1.0f : 0.0f;
}

static void draw_world(const LabReflect *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float spin = s->prev_spin + (s->spin - s->prev_spin) * alpha;
    const Basis3 turn = basis3_from_yaw_pitch_roll(spin, TILT, 0.0f);
    for (int k = 0; k < SHAPE_COUNT; k++) {
        const Vec3 middle = vec3(((float)k - (float)(SHAPE_COUNT - 1) * 0.5f) * SPACING, RADIUS + LIFT, 0.0f);
        depth3_set_shine(d, SHINES[k], GLOSSES[k]);
        draw_sphere(d, &turn, middle, ALBEDOS[s->albedo]);
    }
    depth3_set_shine(d, 0.0f, 0.0f);   /* the floor: no shine */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_A_AT, LAMP_REACH, LAMP_A } });
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_B_AT, LAMP_REACH, LAMP_B } });
    Depth3Scene scene;
    fill_scene(s, &scene, alpha, time);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabReflect *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "LEFT TO RIGHT: PLAIN - SATIN - BRUSHED - POLISHED - MIRROR"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, ALBEDO_WORDS[s->albedo], vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    static const char *const MIRROR_WORDS[MIRROR_COUNT] = {
        "MIRRORED: THE SKY'S CUBE MAP, 256 A SIDE, AND HIGHLIGHTS",
        "MIRRORED: THE STUDIO (A FORMULA, NO CUBE MAP), AND HIGHLIGHTS",
        "MIRRORED: NOTHING. HIGHLIGHTS ONLY",
    };
    font_draw_text(r, MIRROR_WORDS[s->reflect],
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "ALT: THE NEXT ALBEDO   FIRE: SKY / STUDIO / NOTHING   MOVE: TURN ROUND THEM",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_reflect_draw(const LabReflect *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_reflect_bot(const LabReflect *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = BOT_TURN;                                    /* round the row, slowly */
    in->down[ACTION_ALT] = tick >= BOT_EVERY && tick % BOT_EVERY < 3;   /* a tap at 5 s, 10 s, ... */
    in->down[ACTION_FIRE] = tick + BOT_OFFSET >= BOT_FIRE && (tick + BOT_OFFSET) % BOT_FIRE < 3;   /* at 12.5 s, 27.5 s, ... */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(reflect, LabReflect, "REFLECTIONS", "FIVE SHINES, PLAIN TO MIRROR. ALT: METAL  FIRE: SKY/STUDIO/NONE", "lit", NULL);
