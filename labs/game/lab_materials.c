/* =============================================================================
 * game/lab_materials.c: the MATERIALS lab: ready-made surfaces, baked in code
 *
 * What it shows: render3d/material3d.h. Ten boards stand in a row, each in
 * one of the ten materials the engine makes from code alone (spruce,
 * rosewood, a painted board, oak, brushed aluminium, steel, enamel, rubber,
 * a knurled grip, glass seen edge on): a colour picture, a relief the light
 * catches the grain by, and how much each texel shines. The camera pans
 * slowly along the row. FIRE picks the next material: its name is shown and
 * a ring of light stands over its board. The bot presses FIRE every two
 * seconds.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update: the clock and the chosen
 * material.
 *
 * THE DRAW SIDE, AND THE SHARED SURFACES. A lit pass holds ONE set of
 * surfaces (numbers 1 to 10), and the labs share one pass. The materials ARE
 * that set (materials3_load loads all ten into the pass), so loading them
 * would replace the set another lab loaded (SURFACE, PROPS SKIN, MACHINES
 * keep their own and believe it is still there). So this lab loads them only
 * when the pass holds none, and takes them out again when it is left
 * (lab_on_leave: depth3_unload_surfaces), leaving the pass as it found it.
 * When another lab's surfaces are there already, the boards are drawn in
 * plain colours (material3_begin's own answer when the pictures are not
 * there) and the chosen material is shown as a picture instead: baked here
 * by material3_bake at 64 texels and drawn as a grid of squares. With no GPU
 * (the tests) only that picture and the text are drawn.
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
#include "core/math.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_surface.h"
#include "render3d/glow3d.h"
#include "render3d/material3d.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabMaterials {
    float time, prev_time;   /* the lab's clock, seconds: the camera pans by it */
    int   chosen;            /* the material FIRE has picked: 0 .. MATERIAL3_COUNT - 1 */
    int   presses;           /* how many times FIRE picked */
} LabMaterials;

/* Starts the lab: the first material chosen, the camera at the row's middle. */
static void lab_materials_start(LabMaterials *s, Uint64 seed);

/* One tick: the clock runs; FIRE picks the next material. */
static void lab_materials_update(LabMaterials *s, const LabTick *t);

/* The boards through the panning camera (or, with no GPU or other surfaces in the pass, the chosen
 * material's picture), then the text. */
static void lab_materials_draw(const LabMaterials *s, Renderer *r, float alpha, float time);

/* Presses FIRE every two seconds. */
static void lab_materials_bot(const LabMaterials *s, Input *in, Uint64 tick);

/* The lab's numbers: world units and seconds. */
static const float SPACING     = 0.62f;     /* between the boards' middles */
static const float BOARD_HALF_X = 0.26f;
static const float BOARD_HALF_Y = 0.36f;
static const float BOARD_HALF_Z = 0.03f;
static const float PAN_REACH   = 0.6f;      /* the camera pans this far each way ... */
static const float PAN_RATE    = 0.35f;     /* ... at this rate, radians a second */
static const float EYE_BACK    = 5.0f;
static const float VIEW_FOV    = 1.2f;
static const float PICTURE     = 64.0f;     /* the picture shown, texels a side (material3_bake) */
static const int   BLOCK       = 4;         /* texels to a drawn square, each way: 16 x 16 squares */
static const float SQUARE      = 10.0f;     /* a drawn square's side, screen units */
static const Vec2  PICTURE_AT  = { 960.0f, 500.0f };   /* the picture's middle, screen units */
static const float TEXT_Y      = 880.0f;
static const float TEXT_SIZE   = 28.0f;
static const float HELP_SIZE   = 22.0f;

static const char *const NAME[MATERIAL3_COUNT] = {
    "SPRUCE", "ROSEWOOD", "PAINTED BOARD", "OAK", "BRUSHED ALUMINIUM", "STEEL", "ENAMEL", "RUBBER", "KNURLED GRIP", "GLASS EDGE",
};

/* What each board is when the pictures are not there (and the tint of the enamel). */
static const Color PLAIN[MATERIAL3_COUNT] = {
    { 0.8f, 0.64f, 0.42f, 1 }, { 0.3f, 0.16f, 0.1f, 1 }, { 0.12f, 0.12f, 0.14f, 1 }, { 0.62f, 0.45f, 0.28f, 1 },
    { 0.72f, 0.74f, 0.78f, 1 }, { 0.5f, 0.52f, 0.55f, 1 }, { 0.85f, 0.35f, 0.15f, 1 }, { 0.05f, 0.05f, 0.05f, 1 },
    { 0.55f, 0.57f, 0.6f, 1 }, { 0.35f, 0.6f, 0.45f, 1 },
};
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color RING     = { 3.0f, 2.4f, 1.2f, 1.0f };

/* ---- The rules ---------------------------------------------------------------------- */

static void lab_materials_start(LabMaterials *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    (void)s;      /* a zeroed state is the start */
}

static void lab_materials_update(LabMaterials *s, const LabTick *t)
{
    s->prev_time = s->time;
    s->time += t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->chosen = (s->chosen + 1) % MATERIAL3_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->chosen, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The draw side ------------------------------------------------------------------ */

static Depth3 *g_pass;      /* BORROWED: the pass the surfaces were loaded into (to take them out of) */
static bool    g_tried;     /* the loading was settled for this visit (made, or left to another lab's) */
static bool    g_ours;      /* the pass holds THIS lab's materials */
static bool    g_meshes;    /* the shared glow3d meshes were made on the pass and the release is registered */

/* lab_on_leave: the materials taken out again, so the pass is as another lab left it. */
static void leave(void)
{
    if (g_ours && g_pass != NULL) depth3_unload_surfaces(g_pass);
    g_ours = false;
    g_tried = false;
}

/* lab_gpu_on_release: the pass is going (its surfaces with it): forget it. */
static void release(void)
{
    glow3_release();
    g_pass = NULL;
    g_ours = false;
    g_tried = false;
    g_meshes = false;
}

/* Loads the ten materials into the pass, once a visit, unless it holds surfaces already. */
static void settle_surfaces(Depth3 *d)
{
    if (g_tried) return;
    g_tried = true;
    g_pass = d;
    lab_on_leave(leave);
    if (!g_meshes) {
        g_meshes = true;
        (void)lab_gpu_on_release(release);
    }
    if (depth3_surfaces_loading(d) || depth3_surface_loaded(d, 1)) return;   /* another lab's: leave them be */
    materials3_load(d);                                                       /* waited for: about a second */
    g_ours = depth3_surface_loaded(d, MATERIAL3_COUNT);
}

/* Board 'i' at the row's place. */
static Vec3 board_at(int i)
{
    return vec3(((float)i - (float)(MATERIAL3_COUNT - 1) * 0.5f) * SPACING, 0.0f, 0.0f);
}

static void draw_boards(const LabMaterials *s, Depth3 *d, Renderer *r, float alpha)
{
    if (!glow3_ready(d)) return;
    settle_surfaces(d);
    if (!depth3_begin(d, r)) return;
    const Frame3 frame = frame3_yaw(vec3(0.0f, 0.0f, 0.0f), 0.0f);   /* looking along z: the grain runs along x */
    for (int i = 0; i < MATERIAL3_COUNT; i++) {
        const int which = i + 1;
        const Paint paint = g_ours ? material3_begin(d, which, PLAIN[i]) : (Paint){ PLAIN[i], 0.0f };
        shape_box_in(d, &frame, board_at(i), vec3(BOARD_HALF_X, BOARD_HALF_Y, BOARD_HALF_Z), paint);
        if (g_ours) material3_end(d);
    }
    const Vec3 above = vec3_add(board_at(s->chosen), vec3(0.0f, BOARD_HALF_Y + 0.12f, 0.0f));
    glow3_point(d, above, 0.04f, RING);
    const float pan = SDL_sinf(lerpf(s->prev_time, s->time, alpha) * PAN_RATE) * PAN_REACH;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    depth3_look_at(&scene, vec3(pan, 0.15f, -EYE_BACK), vec3(pan, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f));
    scene.fov_x = VIEW_FOV;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.sky_box = 400.0f;
    scene.fog_density = 0.0f;
    scene.ambient = (Color){ 0.25f, 0.26f, 0.3f, 1.0f };
    scene.reflect_studio = 1.0f;   /* shiny faces mirror a photographer's studio: the sky here is black */
    depth3_end(d, r, &scene);
}

/* The chosen material's colour picture, baked at 64 texels, drawn as 16 x 16 squares (each the middle texel of
 * its block). The baking is cached: it is pure, so the draw may keep the result in a static. */
static void draw_picture(Renderer *r, int chosen)
{
    static Uint8 colour[64 * 64 * 4], surface[64 * 64 * 4];
    static int made = -1;
    if (made != chosen) {
        made = material3_bake(chosen + 1, (Uint32)PICTURE, colour, surface) ? chosen : -1;
    }
    if (made < 0) return;
    const int texels = (int)PICTURE, squares = texels / BLOCK;
    for (int y = 0; y < squares; y++) {
        for (int x = 0; x < squares; x++) {
            const Uint8 *px = colour + ((size_t)(y * BLOCK + BLOCK / 2) * (size_t)texels + (size_t)(x * BLOCK + BLOCK / 2)) * 4u;
            const Vec2 at = vec2(PICTURE_AT.x + ((float)x - (float)squares * 0.5f + 0.5f) * SQUARE,
                                 PICTURE_AT.y + ((float)y - (float)squares * 0.5f + 0.5f) * SQUARE);
            renderer_rect(r, at, SQUARE, SQUARE, (Color){ (float)px[0] / 255.0f, (float)px[1] / 255.0f, (float)px[2] / 255.0f, 1.0f });
        }
    }
}

static void lab_materials_draw(const LabMaterials *s, Renderer *r, float alpha, float time)
{
    (void)time;   /* the lab's own clock is in its state */
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_boards(s, d, r, alpha);
    if (d == NULL || !g_ours) draw_picture(r, s->chosen);   /* the pictures are not on the boards: show one here */
    char line[96];   /* snprintf never writes past 'sizeof line' bytes */
    snprintf(line, sizeof line, "%d  %s", s->chosen + 1, NAME[s->chosen]);
    const float mid = (float)GAME_WIDTH * 0.5f;
    lab_text(r, line, vec2(mid, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, HUD_TEXT);
    const char *note = d == NULL ? "NO LIT PASS HERE (NO GPU): THE PICTURE IS THE BAKED COLOUR"
                       : g_ours  ? "THE TEN MATERIALS ARE THE LIT PASS'S SURFACES, LOADED FOR THIS LAB"
                                 : "ANOTHER LAB'S SURFACES ARE IN THE PASS: PLAIN BOARDS, THE BAKED COLOUR ABOVE";
    lab_text(r, note, vec2(mid, TEXT_Y + 40.0f), HELP_SIZE, FONT_ALIGN_CENTER, HUD_DIM);
    lab_text(r, "FIRE: THE NEXT MATERIAL", vec2(mid, TEXT_Y + 76.0f), HELP_SIZE, FONT_ALIGN_CENTER, HUD_DIM);
}

static void lab_materials_bot(const LabMaterials *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 120) < 3;   /* every two seconds */
}

/* MATERIALS: the bot's presses went round the list; and every material bakes at 64 texels, its
 * pictures filled (not one flat value) and its shine picture made; a number that names none fails. */
static void lab_materials_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("materials"), 1, LAB_TEST_TICKS);
    const LabMaterials *s = LAB_AS(LabMaterials, &run.state);
    CHECK(s->presses == (LAB_TEST_TICKS + 119) / 120 && s->chosen == s->presses % MATERIAL3_COUNT);

    static Uint8 colour[64 * 64 * 4], surface[64 * 64 * 4];
    for (int m = MATERIAL3_SPRUCE; m <= MATERIAL3_COUNT; m++) {
        CHECK(material3_bake(m, 64u, colour, surface));
        bool varies = false;
        for (int i = 1; i < 64 * 64 && !varies; i++) varies = colour[i * 4] != colour[0] || colour[i * 4 + 1] != colour[1];
        CHECK(varies && colour[3] == 255);   /* a picture with a grain, opaque */
    }
    CHECK(!material3_bake(0, 64u, colour, surface) && !material3_bake(MATERIAL3_COUNT + 1, 64u, colour, surface));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(materials, LabMaterials, "MATERIALS", "TEN READY-MADE MATERIALS BAKED IN CODE: WOODS, METALS, PAINT. FIRE: THE NEXT", "lit", lab_materials_check);
