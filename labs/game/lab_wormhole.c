/* =============================================================================
 * game/lab_wormhole.c: the WORMHOLE lab, a wormhole in the lit pass's space sky
 *
 * What it shows: Depth3Scene.wormhole (render3d/depth3d.h; the optics in
 * render3d/wormhole3d.h). The engine's default wormhole,
 * depth3_wormhole_default: a sphere low in the north-east that shows
 * ANOTHER galaxy's sky through it (a warm, wide band and violet nebulae,
 * crowded in towards the edge), a thin ring at its edge where the light of
 * both skies winds round the throat, this side's stars bent a little round
 * it, and a soft blue-white glow. Drawn in space's sky only, so the lab has
 * no other sky and no ground.
 *   ALT:  the LENS (how gently the throat flares out): 0.05 (a crisp
 *         sphere, a thin ring), 0.3, 1 (a wide halo of bent stars).
 *   FIRE: the sphere's angular radius: 0.12 rad (the default), 0.3, 0.06.
 *   MOVE: look round.
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update.
 *
 * Two parts:
 *   the RULES (start, update): which lens, which size, and the view's turn.
 *     Pure: no drawing, no clock but the LabTick's step.
 *   the DRAW SIDE: the engine's sky box (Depth3Scene.sky_box) in space's
 *     sky, with the default wormhole in it at the chosen lens and size, and
 *     the HUD. Nothing of the lab's own on the GPU: the wormhole's table of
 *     bending is the engine's (kept in Depth3, made again only when the lens
 *     or the size changes).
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

typedef struct LabWormhole {
    int    lens;                          /* which lens (ALT): 0, 1 or 2 */
    int    size;                          /* which angular radius (FIRE): 0, 1 or 2 */
    float  yaw, prev_yaw;                 /* the view's turn from looking at the wormhole, radians */
    float  pitch, prev_pitch;             /* and its nod (down > 0) */
    int    presses;                       /* how many times FIRE or ALT was pressed (the tests read it) */
} LabWormhole;

/* Starts the lab: the crisp lens, the default size, looking at the wormhole. */
static void lab_wormhole_start(LabWormhole *s, Uint64 seed);

/* One tick: ALT changes the lens, FIRE the size, MOVE turns the view. */
static void lab_wormhole_update(LabWormhole *s, const LabTick *t);

/* The space sky with its wormhole through the labs' lit pass, then the HUD. */
static void lab_wormhole_draw(const LabWormhole *s, Renderer *r, float alpha, float time);

/* Taps ALT every 5 s (each lens in turn), and FIRE at 12.5 s and every 15 s after (the next size). */
static void lab_wormhole_bot(const LabWormhole *s, Input *in, Uint64 tick);

/* The choices ALT and FIRE step through, with the words the HUD prints for
 * each. Arrays of the same length, read with the same index. */
static const float LENSES[] = { 0.05f, 0.3f, 1.0f };
static const char *const LENS_WORDS[] = {
    "LENS 0.05: A CRISP SPHERE, A THIN RING",
    "LENS 0.3: A SOFTER EDGE, THE STARS BENT FARTHER OUT",
    "LENS 1: A WIDE HALO OF BENT STARS",
};
static const float SIZES[] = { 0.12f, 0.3f, 0.06f };   /* the sphere's angular radius, radians */
static const char *const SIZE_WORDS[] = {
    "RADIUS 0.12 RAD (THE DEFAULT)",
    "RADIUS 0.3 RAD: CLOSE TO IT",
    "RADIUS 0.06 RAD: FAR FROM IT",
};
enum { LENS_COUNT = 3, SIZE_COUNT = 3 };

static const float TURN_RATE   = 0.6f;     /* radians a second the view turns with MOVE held */
static const float PITCH_LIMIT = 1.2f;     /* the farthest it nods either way */
static const float FOV_DEG     = 64.0f;    /* the view across: the 0.12 rad sphere about 400 pixels across on 1920 */
static const float LOOK_ABOVE  = 0.10f;    /* the view's middle this far (radians) below the wormhole */
static const float EYE_Y       = 2.0f;     /* metres up (nothing below: space has no ground) */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 860.0f;   /* the first HUD line's top */
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;    /* between HUD lines */
static const Uint64 BOT_EVERY  = 300;      /* ticks between the bot's ALT taps (5 s) */
static const Uint64 BOT_FIRE   = 900;      /* ticks between its FIRE taps (15 s: after every lens is seen) */
static const Uint64 BOT_OFFSET = 150;      /* FIRE 2.5 s before every third ALT tap, so the two never land together */

/* Colours: art direction, so they stay in code. */
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_wormhole_start(LabWormhole *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->lens = 0;
    s->size = 0;
    s->yaw = s->prev_yaw = 0.0f;
    s->pitch = s->prev_pitch = 0.0f;
}

static void lab_wormhole_update(LabWormhole *s, const LabTick *t)
{
    const Input *in = t->in;   /* read only: the lab never changes its input */
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    if (input_pressed(in, ACTION_ALT)) {
        s->lens = (s->lens + 1) % LENS_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->lens, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_FIRE)) {
        s->size = (s->size + 1) % SIZE_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->size, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw += in->move_x * TURN_RATE * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->move_y * TURN_RATE * t->dt, -PITCH_LIMIT, PITCH_LIMIT);
}

/* ---- The draw side ---------------------------------------------------------- */

/* The scene: space's sky, the engine's wormhole at this lab's lens and size,
 * the view on it, a little below it, turned by MOVE. 'scene' is filled (out). */
static void fill_scene(const LabWormhole *s, Depth3Scene *scene, float alpha, float time)
{
    depth3_scene_default(scene);
    Depth3Wormhole worm;
    depth3_wormhole_default(&worm);   /* the engine's own: what this lab shows */
    worm.lens = LENSES[s->lens];
    worm.radius = SIZES[s->size];
    worm.glow_width = 0.0f;           /* a tenth of the radius, whichever radius */
    const Vec3 d = worm.dir;
    const float yaw = SDL_atan2f(d.x, d.z) + s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float pitch = -SDL_asinf(d.y) + LOOK_ABOVE + s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene->eye = vec3(0.0f, EYE_Y, 0.0f);
    scene->fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->planet_radius = 0.0f;
    scene->wormhole = worm;           /* a copy: the struct holds no pointer */
}

static void draw_sky(const LabWormhole *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    fill_scene(s, &scene, alpha, time);
    depth3_end(d, r, &scene);   /* nothing opaque: the sky box (scene.sky_box) covers the whole view */
}

static void draw_hud(const LabWormhole *s, Renderer *r, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, drawn ? "ANOTHER GALAXY THROUGH THE SPHERE - BOTH SKIES WOUND ROUND ITS EDGE"
                            : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, LENS_WORDS[s->lens], vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, SIZE_WORDS[s->size], vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "ALT: THE NEXT LENS   FIRE: THE NEXT SIZE   MOVE: LOOK ROUND", vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_wormhole_draw(const LabWormhole *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_sky(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_wormhole_bot(const LabWormhole *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = tick >= BOT_EVERY && tick % BOT_EVERY < 3;   /* a tap at 5 s, 10 s, ... */
    in->down[ACTION_FIRE] = tick + BOT_OFFSET >= BOT_FIRE && (tick + BOT_OFFSET) % BOT_FIRE < 3;   /* at 12.5 s, 27.5 s, ... */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(wormhole, LabWormhole, "WORMHOLE", "A WORMHOLE: ANOTHER GALAXY SEEN THROUGH IT. ALT: LENS  FIRE: SIZE", "lit", NULL);
