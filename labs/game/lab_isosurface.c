/* =============================================================================
 * game/lab_isosurface.c: the ISOSURFACE lab, a field drawn as a lit solid
 *
 * What it shows: Depth3Volume.surface, surface_shine and surface_gloss
 * (render3d/depth3d_volume.h, "A SURFACE"). A 3D texture holds a function
 * of space, f = (3 y^2 - r^2) e^(-r / 3) squared (the shape of a d
 * orbital: two lobes along the axis and a ring round its waist). Drawn as
 * a haze it is a glowing cloud (the VOLUME lab); here the same kind of
 * texture is drawn as a SURFACE: the skin where the field equals a level,
 * lit by the sun with its own shadow on itself (a lobe shades the ring),
 * blue where the function is above 0 and orange below.
 *   FIRE: the level: HIGH (small lobes, no ring), MIDDLE, LOW (fat lobes and ring).
 *   ALT:  the finish: MATT, SATIN, POLISHED (it mirrors the scene's studio).
 *   MOVE: circle it.
 *
 * The texture is made and filled once, by the first frame with a GPU (a
 * file-scope static, released by the labs' GPU shutdown through
 * lab_gpu_on_release).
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
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d_volume.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabIsosurface {
    int   level;                /* which of LEVELS the surface stands at (FIRE) */
    int   finish;               /* which of FINISHES (ALT) */
    float angle, prev_angle;    /* the camera's place round it, radians (prev_: last tick's, for a smooth draw) */
    int   presses;              /* how many times FIRE or ALT was pressed (the tests read it) */
} LabIsosurface;

/* Starts the lab: the middle level, satin, the camera at the front. */
static void lab_isosurface_start(LabIsosurface *s, Uint64 seed);

/* One tick: FIRE the next level, ALT the next finish, the camera circles (MOVE: faster either way). */
static void lab_isosurface_update(LabIsosurface *s, const LabTick *t);

/* A floor, a post behind it and the surface through the labs' lit pass, then the HUD. */
static void lab_isosurface_draw(const LabIsosurface *s, Renderer *r, float alpha, float time);

/* Taps FIRE every 5 s and ALT every 7 s. */
static void lab_isosurface_bot(const LabIsosurface *s, Input *in, Uint64 tick);

enum { SIDE = 96, LEVEL_COUNT = 3, FINISH_COUNT = 3 };   /* SIDE: texels a side of the field's texture */
static const float LEVELS[LEVEL_COUNT] = { 0.45f, 0.18f, 0.05f };   /* of the field's peak, 1 */
static const char *const LEVEL_WORDS[LEVEL_COUNT] = { "HIGH (0.45 OF THE PEAK)", "MIDDLE (0.18)", "LOW (0.05)" };
static const float SHINES[FINISH_COUNT] = { 0.0f, 0.35f, 0.8f };
static const float GLOSSES[FINISH_COUNT] = { 0.0f, 0.4f, 0.9f };
static const char *const FINISH_WORDS[FINISH_COUNT] = { "MATT", "SATIN", "POLISHED" };

static const Vec3  FIELD_AT    = { 0.0f, 2.2f, 0.0f };
static const float FIELD_HALF  = 1.8f;      /* the box: 3.6 m a side */
static const float REACH       = 16.0f;     /* the function's units from the box's middle to a face */
static const float FALL        = 3.0f;      /* its fall-off: e^(-r / FALL) */
static const float FLOOR_HALF  = 12.0f;
static const float EYE_HEIGHT  = 3.0f;
static const float DIST        = 6.5f;      /* metres from the eye to the field's middle */
static const float ORBIT_RATE  = 0.2f;      /* radians a second by itself ... */
static const float TURN_RATE   = 0.9f;      /* ... and added at a full push */
static const int   STEPS       = 192;
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 900.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;
static const Uint64 BOT_FIRE   = 300;       /* ticks between the bot's FIRE taps (5 s) */
static const Uint64 BOT_ALT    = 420;       /* and its ALT taps (7 s) */
static const Color POSITIVE    = { 0.20f, 0.45f, 0.95f, 1.0f };   /* blue: the function above 0 (an albedo: at most 1) */
static const Color NEGATIVE    = { 0.95f, 0.50f, 0.15f, 1.0f };   /* orange: below 0 */
static const Color FLOOR_COLOR = { 0.30f, 0.31f, 0.34f, 1.0f };
static const Color POST_COLOR  = { 0.55f, 0.50f, 0.44f, 1.0f };
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_isosurface_start(LabIsosurface *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->level = 1;
    s->finish = 1;
}

static void lab_isosurface_update(LabIsosurface *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_angle = s->angle;
    if (input_pressed(in, ACTION_FIRE)) {
        s->level = (s->level + 1) % LEVEL_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->level, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->finish = (s->finish + 1) % FINISH_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->finish, (float)GAME_WIDTH * 0.5f);
    }
    s->angle += (ORBIT_RATE + in->move_x * TURN_RATE) * t->dt;
    if (s->angle > 2.0f * SDL_PI_F) {   /* both back by a whole turn: the step between them stays */
        s->angle -= 2.0f * SDL_PI_F;
        s->prev_angle -= 2.0f * SDL_PI_F;
    }
}

/* ---- The field's texels (pure: the self-check reads them too) ----------------- */

/* The function at texel (i, j, k)'s middle: j is the box's up, the lobes' axis. */
static float field_f(int i, int j, int k)
{
    const float x = ((float)i + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float y = ((float)j + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float z = ((float)k + 0.5f) / (float)SIDE * 2.0f * REACH - REACH;
    const float r2 = x * x + y * y + z * z;
    return (3.0f * y * y - r2) * SDL_expf(-SDL_sqrtf(r2) / FALL);
}

/* Texel (i, j, k) into out[4]: rgb the surface's colour there (blue above
 * 0, orange below: the function's sign), a the field, f^2 over its largest
 * value 'peak' (so 1 at the densest texel). */
static void field_texel(int i, int j, int k, float peak, float out[4])
{
    const float f = field_f(i, j, k);
    const Color c = f >= 0.0f ? POSITIVE : NEGATIVE;
    out[0] = c.r;
    out[1] = c.g;
    out[2] = c.b;
    out[3] = f * f / peak;
}

/* The largest f^2 the texels hold: on the axis (as the VOLUME lab's cloud_peak). */
static float field_peak(void)
{
    float peak = 1e-30f;
    for (int j = 0; j < SIDE; j++) {
        const float f = field_f(SIDE / 2, j, SIDE / 2);
        peak = SDL_max(peak, f * f);
    }
    return peak;
}

/* ---- The draw side: the texture ------------------------------------------------- */

static SDL_GPUTexture *g_field;   /* OWNED by this file: made by the first frame with a GPU */
static Depth3        *g_pass;     /* BORROWED: the pass it was made on (to release it on) */
static bool           g_made;     /* tried already (a failure is not tried again every frame) */

/* The GPU release (lab_gpu_on_release): the texture, then everything forgotten. */
static void release_field(void)
{
    depth3_volume_texture_release(g_pass, g_field);
    g_field = NULL;
    g_pass = NULL;
    g_made = false;
}

/* Makes and fills the texture once: SIDE^3 texels of four floats, worked
 * out into a block allocated for the copy and freed after it. */
static void make_field(Depth3 *d)
{
    g_made = true;
    g_pass = d;
    (void)lab_gpu_on_release(release_field);
    g_field = depth3_volume_texture_create(d, SIDE, SIDE, SIDE);
    const size_t floats = (size_t)SIDE * SIDE * SIDE * 4;
    float *rgba = SDL_malloc(floats * sizeof *rgba);   /* 14 MB: too big for the stack */
    if (g_field == NULL || rgba == NULL) {
        SDL_free(rgba);
        return;
    }
    const float peak = field_peak();
    for (int k = 0; k < SIDE; k++) {
        for (int j = 0; j < SIDE; j++) {
            for (int i = 0; i < SIDE; i++) field_texel(i, j, k, peak, &rgba[4 * ((size_t)i + SIDE * ((size_t)j + SIDE * (size_t)k))]);
        }
    }
    if (!depth3_volume_upload(d, g_field, SIDE, SIDE, SIDE, rgba)) SDL_Log("lab isosurface: the field could not be copied");
    SDL_free(rgba);
}

/* ---- The draw side: the world -------------------------------------------------- */

/* The volume this frame: the box, the texture (NULL on a pass with no GPU), the level and the finish. */
static Depth3Volume field_volume(const LabIsosurface *s)
{
    return (Depth3Volume){
        .centre = FIELD_AT, .axes = basis3_from_yaw_pitch_roll(0.0f, 0.0f, 0.0f),
        .half = vec3(FIELD_HALF, FIELD_HALF, FIELD_HALF), .texture = g_field,
        .brightness = 1.0f, .density = 1.0f, .steps = STEPS,
        .surface = LEVELS[s->level], .surface_shine = SHINES[s->finish], .surface_gloss = GLOSSES[s->finish],
    };
}

static void draw_world(const LabIsosurface *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const Vec3 eye = vec3(FIELD_AT.x + SDL_sinf(angle) * DIST, EYE_HEIGHT, FIELD_AT.z - SDL_cosf(angle) * DIST);
    depth3_look_at(&scene, eye, FIELD_AT, vec3(0, 1, 0));
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.planet_radius = 0.0f;
    scene.fog_density = 0.0f;
    scene.sun_dir = vec3(0.45f, 0.75f, -0.4f);
    scene.ambient = (Color){ 0.16f, 0.17f, 0.20f, 1.0f };
    scene.reflect_studio = 0.8f;   /* what the polished finish mirrors */
    const float h = FLOOR_HALF;
    const Vec3 floor[4] = { vec3(-h, 0, -h), vec3(h, 0, -h), vec3(h, 0, h), vec3(-h, 0, h) };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), FLOOR_COLOR, 0.0f, DEPTH3_PATTERN_GRATING);
    /* A post through the box: a solid in front of the surface hides it, and the surface hides the post behind it. */
    const Frame3 world = frame3_yaw(vec3(0, 0, 0), 0.0f);
    shape_box_in(d, &world, vec3(1.3f, 2.0f, 0.9f), vec3(0.12f, 2.0f, 0.12f), (Paint){ POST_COLOR, 0.0f });
    const Depth3Volume v = field_volume(s);
    (void)depth3_volume(d, &v);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabIsosurface *s, Renderer *r, bool drawn)
{
    char line[96];
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.8f), (float)GAME_WIDTH, HUD_STEP * 3.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "THE SKIN WHERE A FIELD EQUALS A LEVEL, LIT AS A SOLID (BLUE: ABOVE 0, ORANGE: BELOW)"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    snprintf(line, sizeof line, "LEVEL: %s   FINISH: %s", LEVEL_WORDS[s->level], FINISH_WORDS[s->finish]);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "FIRE: THE NEXT LEVEL   ALT: THE NEXT FINISH   MOVE: CIRCLE FASTER",
                   vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_isosurface_draw(const LabIsosurface *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) {
        if (!g_made) make_field(d);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_isosurface_bot(const LabIsosurface *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = tick >= BOT_FIRE && tick % BOT_FIRE < 3;                        /* a tap at 5 s, 10 s, ... */
    in->down[ACTION_ALT] = tick >= BOT_ALT && tick % BOT_ALT < 3 && tick % BOT_FIRE >= 3;   /* at 7 s, 14 s, ... (never with FIRE) */
}

/* ISOSURFACE: the field's texels (1 at the peak on the axis, blue there;
 * orange in the ring; next to nothing in the corners), and a frame drawn
 * on a collecting pass holding the one volume as a surface. */
static void lab_isosurface_check(void)
{
    const float peak = field_peak();
    float lobe[4], ring[4], corner[4];
    field_texel(SIDE / 2, SIDE / 2 + SIDE * 3 / 16, SIDE / 2, peak, lobe);   /* up the axis, r = 6 = 2 FALL: the peak */
    field_texel(SIDE / 2 + SIDE / 7, SIDE / 2, SIDE / 2, peak, ring);         /* out in the middle plane */
    field_texel(0, 0, 0, peak, corner);
    CHECK(lobe[3] > 0.9f && lobe[3] <= 1.001f && lobe[2] > lobe[0]);
    CHECK(ring[3] > LEVELS[LEVEL_COUNT - 1] && ring[0] > ring[2]);
    CHECK(corner[3] < 1e-3f);
    LabIsosurface s;
    SDL_memset(&s, 0, sizeof s);
    lab_isosurface_start(&s, 1);
    static Depth3Vertex verts[512];
    static Depth3 d;
    depth3_begin_collect(&d, verts, 512);
    draw_world(&s, &d, NULL, 1.0f, 0.0f);
    const Depth3Volume *list = depth3_volumes(&d);
    CHECK(d.volume_count == 1 && list != NULL && d.count > 0);
    CHECK(list != NULL && list[0].surface == LEVELS[1] && list[0].surface_shine == SHINES[1]);
    depth3_shutdown(&d);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(isosurface, LabIsosurface, "ISOSURFACE", "A FIELD DRAWN AS A LIT SOLID: THE SKIN AT ONE LEVEL. FIRE: LEVEL  ALT: FINISH", "lit", lab_isosurface_check);
