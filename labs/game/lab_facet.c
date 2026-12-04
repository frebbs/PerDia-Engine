/* =============================================================================
 * game/lab_facet.c: the FACETED SHAPES lab, the faceted shape kit in the lit
 * pass
 *
 * What it shows: render3d/facet3d.h. Three things built with the kit into
 * one retained mesh, on a dark floor under space's sky (the engine's
 * default wormhole in it, to see mirrored), lit by the sun and a warm lamp:
 *   - a WALL SECTION behind: a cross-section of three facets (a chamfer
 *     at the foot, the wall, a chamfer at the top) cut into raised panels
 *     with chamfered borders (facet3_panel), closed at its ends by fans;
 *   - a LATHED COLUMN in the middle: an eight-sided prism with chamfered
 *     corners, a plinth, a glowing band and a capital (facet3_lathe);
 *   - a BENT ARC round the column: a low parapet built straight along x
 *     and bent round a circle as it is written (the builder's bend), its
 *     two faces panelled, an ochre rail along its top.
 * Every colour's finish comes from the builder's FINISH TABLE; ALT steps
 * through three tables, and the mesh is built again with each:
 *   0: satin silver, polished edges, a glossy ochre rail;
 *   1: no table: every colour plain;
 *   2: mirror silver, satin edges, a matte rail.
 *   MOVE: turn the view round them (and nod it).
 *
 * Seen through the labs' shared lit pass (game/labs_gpu.h); with no GPU only
 * the HUD is drawn.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The mesh is the
 * draw side's (lab_facet.c), never the state's: the state says only which
 * table, and the draw builds the mesh again when that changes.
 *
 * Three parts:
 *   the RULES (start, update): which finish table, the view's turn. Pure.
 *   the BUILD (lab_facet_build): the wall, the column and the arc written
 *     with the kit (render3d/facet3d.h) into the caller's array, the finish
 *     table chosen first. Pure: the same table gives the same vertices.
 *   the DRAW SIDE: one retained mesh (a file-scope static: drawing state,
 *     never the lab's state) made the first time the labs' pass is given,
 *     released by the labs' GPU shutdown hook through lab_gpu_on_release,
 *     and refilled (depth3_mesh_refill: no allocation) when the table
 *     changes. Every frame only places it, with a floor and two lamps.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/facet3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_FACET_PRESETS = 3,            /* the finish tables ALT steps through */
    LAB_FACET_MAX_VERTICES = 12288    /* room for the three things at once (three a triangle) */
};

typedef struct LabFacet {
    int   preset;                  /* which finish table (0 .. LAB_FACET_PRESETS - 1) */
    float yaw, prev_yaw;           /* the view's turn round them, radians (prev_: last tick's) */
    float pitch, prev_pitch;       /* and how far it looks down (down > 0) */
    int   presses;                 /* how many times ALT was pressed (the tests read it) */
} LabFacet;

/* Starts the lab: the first finish table, the view a little to the right. */
static void lab_facet_start(LabFacet *s, Uint64 seed);

/* One tick: ALT the next finish table, MOVE turns the view. */
static void lab_facet_update(LabFacet *s, const LabTick *t);

/* Builds the mesh again if the table changed, draws it on a floor through
 * the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_facet_draw(const LabFacet *s, Renderer *r, float alpha, float time);

/* Turns the view slowly; taps ALT every 4 s. */
static void lab_facet_bot(const LabFacet *s, Input *in, Uint64 tick);

/* The three things with finish table 'preset', written into 'out'
 * (BORROWED, room for 'max' vertices) in the world's space. Pure. Returns
 * the vertices written (whole triangles). */
static int lab_facet_build(Depth3Vertex *out, int max, int preset);

/* The colours. A colour's finish comes from the table, so each is one job. */
static const Color SILVER   = { 0.60f, 0.62f, 0.64f, 1.0f };   /* the structure */
static const Color EDGE     = { 0.80f, 0.82f, 0.84f, 1.0f };   /* panels' borders, chamfers */
static const Color OCHRE    = { 0.78f, 0.50f, 0.11f, 1.0f };   /* the arc's rail */
static const Color GRAPHITE = { 0.09f, 0.095f, 0.10f, 1.0f };  /* plinth, capital, ends, floor */
static const Color LAMP     = { 1.0f, 0.85f, 0.60f, 1.0f };    /* the column's glowing band */
static const float LAMP_GLOW = 2.0f;

/* The finish tables ALT steps through: shine and gloss of each colour, as
 * depth3_material_shine takes them; 'table' false: no table at all. */
typedef struct Preset {
    bool        table;
    float       silver[2], edge[2], rail[2], dark[2];
    const char *words;
} Preset;
static const Preset PRESETS[LAB_FACET_PRESETS] = {
    { true, { 0.55f, 0.35f }, { 0.9f, 0.9f }, { 0.6f, 0.7f }, { 0.25f, 0.55f },
      "TABLE 1: SATIN SILVER - POLISHED EDGES - GLOSSY OCHRE RAIL" },
    { false, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, "TABLE 2: NONE - EVERY COLOUR PLAIN" },
    { true, { 0.95f, 0.85f }, { 0.4f, 0.1f }, { 0.0f, 0.0f }, { 0.6f, 0.9f },
      "TABLE 3: MIRROR SILVER - SATIN EDGES - MATTE RAIL - GLOSSY GRAPHITE" },
};

/* The wall: three facets at z about 5, from x -7 to 7, facing -z. */
static const float WALL_X0 = -7.0f, WALL_X1 = 7.0f;
static const int   WALL_PANELS = 10;          /* along x, each facet */
static const float WALL_PIECE = 2.0f;         /* no bend: no need to cut the strips */
/* The arc: a parapet bent round the column, radius ARC_R, from -ARC_HALF to ARC_HALF radians. */
static const float ARC_R = 3.2f;
static const float ARC_HALF = 1.25f;
static const int   ARC_PANELS = 8;
static const float ARC_PIECE = 0.25f;         /* metres: the arc's chords */
static const float BEVEL = 0.04f;             /* the panels' borders, metres */

static const int   CUBE_SIZE   = 256;         /* the sky's cube map, for the shiny faces */
static const float FLOOR_HALF  = 12.0f;
static const float VIEW_DIST   = 10.5f;       /* from the eye to the point it looks at */
static const Vec3  VIEW_AIM    = { 0.0f, 1.4f, 1.8f };
static const float START_YAW   = 0.35f;
static const float START_PITCH = 0.22f;
static const float PITCH_MIN   = 0.02f;
static const float PITCH_MAX   = 1.1f;
static const float TURN_RATE   = 0.6f;        /* radians a second, MOVE held */
static const float FOV_DEG     = 70.0f;
static const float LAMP_REACH  = 7.0f;
static const Vec3  LAMP_A_AT   = { -2.2f, 2.6f, -1.0f };
static const Color LAMP_A      = { 1.6f, 1.2f, 0.8f, 1.0f };
static const Vec3  LAMP_B_AT   = { 2.6f, 2.0f, 0.6f };
static const Color LAMP_B      = { 0.7f, 0.9f, 1.6f, 1.0f };
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 860.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;
static const Color HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM     = { 0.55f, 0.7f, 0.85f, 1.0f };
static const float BOT_TURN    = 0.12f;
static const Uint64 BOT_EVERY  = 240;         /* ticks between the bot's ALT taps (4 s) */

/* ---- The rules ------------------------------------------------------------- */

static void lab_facet_start(LabFacet *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->preset = 0;
    s->yaw = s->prev_yaw = START_YAW;
    s->pitch = s->prev_pitch = START_PITCH;
}

static void lab_facet_update(LabFacet *s, const LabTick *t)
{
    const Input *in = t->in;   /* read only */
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    if (input_pressed(in, ACTION_ALT)) {
        s->preset = (s->preset + 1) % LAB_FACET_PRESETS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->preset, (float)GAME_WIDTH * 0.5f);
    }
    s->yaw += in->move_x * TURN_RATE * t->dt;
    if (s->yaw > 2.0f * SDL_PI_F) { s->yaw -= 2.0f * SDL_PI_F; s->prev_yaw -= 2.0f * SDL_PI_F; }
    if (s->yaw < -2.0f * SDL_PI_F) { s->yaw += 2.0f * SDL_PI_F; s->prev_yaw += 2.0f * SDL_PI_F; }
    s->pitch = SDL_clamp(s->pitch + in->move_y * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
}

/* ---- The build -------------------------------------------------------------- */

/* The arc's BEND: x along the build becomes the angle x / R round the
 * vertical axis through the origin, z the distance out from radius R. A
 * rigid turn at each point, so the normal is turned the same way. 'user'
 * points at the radius (BORROWED). */
static void arc_bend(const void *user, Vec3 p, Vec3 n, Vec3 *out_p, Vec3 *out_n)
{
    const float radius = *(const float *)user;
    const float th = p.x / radius, rho = radius + p.z, c = SDL_cosf(th), sn = SDL_sinf(th);
    *out_p = vec3(rho * sn, p.y, rho * c);
    *out_n = vec3(n.x * c + n.z * sn, n.y, -n.x * sn + n.z * c);
}

/* The finish table of preset 'p' on builder 'b'. */
static void set_finishes(Facet3Build *b, const Preset *p)
{
    if (!p->table) return;   /* no table: every colour plain */
    (void)facet3_finish_add(b, SILVER, p->silver[0], p->silver[1], true);   /* its lathe chamfers polished */
    (void)facet3_finish_add(b, EDGE, p->edge[0], p->edge[1], false);
    (void)facet3_finish_add(b, OCHRE, p->rail[0], p->rail[1], false);
    (void)facet3_finish_add(b, GRAPHITE, p->dark[0], p->dark[1], false);
}

/* The wall: a chamfer at the top, the wall, a chamfer at the foot, walked
 * down so every facet faces -z (facet3d.h, "WHICH SIDE IS LIT"); each cut
 * into raised panels; fans close its two ends. */
static void build_wall(Facet3Build *b)
{
    const Facet3Pt o[4] = { { 4.6f, 3.0f }, { 5.0f, 2.6f }, { 5.0f, 0.4f }, { 4.6f, 0.0f } };
    const float step = (WALL_X1 - WALL_X0) / (float)WALL_PANELS;
    b->piece = WALL_PIECE;
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < WALL_PANELS; k++) facet3_panel(b, WALL_X0 + step * (float)k, WALL_X0 + step * (float)(k + 1), o[i], o[i + 1]);
    }
    facet3_fan(b, WALL_X0, -1.0f, o, 4, GRAPHITE);
    facet3_fan(b, WALL_X1, 1.0f, o, 4, GRAPHITE);
}

/* The column: an eight-sided prism up the y axis, its profile walked with
 * s growing (each band the colour of its first point). */
static void build_column(Facet3Build *b)
{
    const Facet3LatheAxis ax = { vec3(0, 0, 0), vec3(0, 1, 0), vec3(1, 0, 0), vec3(0, 0, 1), 8, SDL_PI_F / 8.0f };
    const Facet3LathePt prof[] = {
        { 0.0f, 0.0f, GRAPHITE, 0.0f }, { 0.0f, 0.75f, GRAPHITE, 0.0f },   /* the plinth's foot, its side */
        { 0.35f, 0.75f, GRAPHITE, 0.0f }, { 0.35f, 0.45f, SILVER, 0.0f },  /* its top, the shaft */
        { 2.6f, 0.45f, LAMP, LAMP_GLOW }, { 3.0f, 0.45f, SILVER, 0.0f },   /* a glowing band, the shaft again */
        { 3.4f, 0.45f, SILVER, 0.0f }, { 3.6f, 0.7f, GRAPHITE, 0.0f },     /* the flare, the capital's side */
        { 3.9f, 0.7f, GRAPHITE, 0.0f }, { 3.9f, 0.0f, GRAPHITE, 0.0f },    /* its top */
    };
    facet3_lathe(b, &ax, prof, (int)(sizeof prof / sizeof prof[0]));   /* sizeof an array: its bytes, so its length */
}

/* The arc: a parapet's section (z out from the radius, y up) walked up the
 * outer face, across the top and down the inner face, built along x and
 * bent round the column by arc_bend. */
static void build_arc(Facet3Build *b)
{
    const Facet3Pt o[6] = { { 0.25f, 0.0f }, { 0.25f, 0.85f }, { 0.15f, 0.95f }, { -0.15f, 0.95f }, { -0.25f, 0.85f }, { -0.25f, 0.0f } };
    const float x0 = -ARC_HALF * ARC_R, x1 = ARC_HALF * ARC_R, step = (x1 - x0) / (float)ARC_PANELS;
    b->piece = ARC_PIECE;
    b->bend = arc_bend;
    b->bend_user = &ARC_R;   /* a static const: lives as long as the program */
    for (int k = 0; k < ARC_PANELS; k++) {
        const float a = x0 + step * (float)k, z = a + step;
        facet3_panel(b, a, z, o[0], o[1]);   /* the outer face */
        facet3_panel(b, a, z, o[4], o[5]);   /* the inner face */
    }
    facet3_strip(b, x0, x1, o[1], o[2], EDGE, 0.0f);
    facet3_strip(b, x0, x1, o[2], o[3], OCHRE, 0.0f);   /* the rail */
    facet3_strip(b, x0, x1, o[3], o[4], EDGE, 0.0f);
    facet3_fan(b, x0, -1.0f, o, 6, GRAPHITE);
    facet3_fan(b, x1, 1.0f, o, 6, GRAPHITE);
    b->bend = NULL;
}

static int lab_facet_build(Depth3Vertex *out, int max, int preset)
{
    Facet3Build b;
    facet3_build_init(&b, out, max);
    b.panel_face = SILVER;
    b.edge = EDGE;
    b.bevel = BEVEL;
    set_finishes(&b, &PRESETS[SDL_clamp(preset, 0, LAB_FACET_PRESETS - 1)]);
    build_wall(&b);
    build_column(&b);
    build_arc(&b);
    return b.count;
}

/* ---- The draw side: the mesh on the GPU ------------------------------------ */

/* Made by make_mesh on the labs' pass, released by release_mesh. Static:
 * they live for the run (the vertex array is too big for the stack). */
static Depth3Mesh   g_mesh;
static int          g_held = -1;   /* the preset the mesh holds (-1: none yet) */
static int          g_count;       /* its vertices */
static bool         g_made;
static Depth3Vertex g_verts[LAB_FACET_MAX_VERTICES];

/* The GPU release (lab_gpu_on_release): the mesh, then everything
 * forgotten so a new pass makes it again. */
static void release_mesh(void)
{
    depth3_mesh_release(&g_mesh);
    g_held = -1;
    g_made = false;
}

/* Makes the mesh on pass 'd' (BORROWED for the call) with room for the
 * build, and refills it when the state's table is not the one it holds. */
static void keep_mesh(const LabFacet *s, Depth3 *d)
{
    if (!g_made) {
        g_made = true;
        (void)depth3_mesh_init_room(&g_mesh, d, LAB_FACET_MAX_VERTICES);   /* a failure is logged; capacity stays 0 */
        (void)lab_gpu_on_release(release_mesh);
    }
    if (s->preset == g_held || g_mesh.capacity == 0) return;
    g_count = lab_facet_build(g_verts, LAB_FACET_MAX_VERTICES, s->preset);
    if (g_count > 0 && depth3_mesh_refill(&g_mesh, d, g_verts, (Uint32)g_count)) g_held = s->preset;
}

/* The scene: space's sky with the engine's wormhole (to see mirrored), the
 * sun, no fog, the view round the aim point. 'scene' is filled (out). */
static void fill_scene(const LabFacet *s, Depth3Scene *scene, float alpha, float time)
{
    depth3_scene_default(scene);
    depth3_wormhole_default(&scene->wormhole);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float pitch = s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene->eye = vec3_sub(VIEW_AIM, vec3_scale(scene->view.forward, VIEW_DIST));
    scene->fov_x = FOV_DEG * SDL_PI_F / 180.0f;
    scene->time = time;
    scene->sky = DEPTH3_SKY_SPACE;
    scene->planet_radius = 0.0f;
    scene->fog_density = 0.0f;
    scene->sky_cube = CUBE_SIZE;
    scene->reflect_strength = 1.0f;
}

static void draw_world(const LabFacet *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    keep_mesh(s, d);
    if (!depth3_begin(d, r)) return;
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    depth3_mesh_draw(d, &g_mesh, &at);   /* a mesh never filled is refused, counted */
    depth3_end_casters(d);               /* the floor only receives shadows */
    const Vec3 floor[4] = {
        { -FLOOR_HALF, 0.0f, -FLOOR_HALF }, { FLOOR_HALF, 0.0f, -FLOOR_HALF },
        { FLOOR_HALF, 0.0f, FLOOR_HALF }, { -FLOOR_HALF, 0.0f, FLOOR_HALF },
    };
    depth3_polygon(d, floor, 4, vec3(0.0f, 1.0f, 0.0f), GRAPHITE, 0.0f, DEPTH3_PATTERN_GRATING);
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_A_AT, LAMP_REACH, LAMP_A } });
    depth3_add_light(d, &(Depth3Lamp){ .light = { LAMP_B_AT, LAMP_REACH, LAMP_B } });
    Depth3Scene scene;
    fill_scene(s, &scene, alpha, time);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabFacet *s, Renderer *r, bool drawn)
{
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.3f), (float)GAME_WIDTH, HUD_STEP * 4.6f,
                  (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, PRESETS[SDL_clamp(s->preset, 0, LAB_FACET_PRESETS - 1)].words, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "RAISED PANELS - A LATHED PRISM - A STRAIGHT BUILD BENT ROUND AN ARC",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    if (drawn && g_held == s->preset) {
        snprintf(line, sizeof line, "ONE MESH: %d VERTICES, %d TRIANGLES", g_count, g_count / 3);
    } else {
        snprintf(line, sizeof line, "%s", drawn ? "BUILDING THE MESH" : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN");
    }
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP * 2.0f), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "ALT: THE NEXT FINISH TABLE   MOVE: TURN ROUND THEM", vec2(HUD_X, HUD_Y + HUD_STEP * 3.0f),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_facet_draw(const LabFacet *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_facet_bot(const LabFacet *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_X] = BOT_TURN;                                    /* round them, slowly */
    in->down[ACTION_ALT] = tick >= BOT_EVERY && tick % BOT_EVERY < 3;   /* a tap at 4 s, 8 s, ... */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(facet, LabFacet, "FACETED SHAPES", "PANELS - A LATHED COLUMN - A BENT ARC, A FINISH BY COLOUR. ALT: FINISHES", "lit", NULL);
