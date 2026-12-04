/* =============================================================================
 * game/lab_surface.h: the SURFACE lab, a room of textured brush faces
 *
 * The lab of render3d/depth3d_surface.h. A small room seen from inside: a
 * brick wall round it, a tiled floor, a concrete ceiling over its back
 * half (the sun comes in at the front and the ceiling's edge shadows the
 * floor), a metal crate with a glowing strip, and a ramp (a slanted face:
 * the readings along two axes blend). Every face is a plain depth3_polygon
 * with NO texture coordinates: the four surfaces are laid over them by
 * their place in the world, so the bricks run on round the corners of the
 * crate and from one wall piece to the next. A lamp circles under the
 * ceiling: the mortar lines and the tiles' edges catch its light (the
 * relief), the tiles and the metal throw its highlight back (the shine).
 *
 * The four surfaces' pictures are baked here from a few lines of
 * arithmetic (the engine ships no art): a height, a colour, a shine and a
 * glow per texel, the height's slope turned into the lean of the relief.
 *
 * FIRE: the surfaces off and on (off: the same faces with their colour and
 * pattern, as before surfaces). ALT: the relief off and on. W or S: the
 * SPECULAR ANTI-ALIASING off and on (Depth3Scene.specular_aa: off, the
 * tiles' bevels and the metal's rivets glitter where they are small on the
 * screen; on, their highlights are widened by how much the normal changes
 * within a pixel). A, D or the arrows: turn the camera.
 *
 * The state is plain numbers; the pictures are drawing state, loaded into
 * the labs' shared pass the first time it is there. The bake is a pure
 * function, so a test can check it with no GPU.
 *
 * Three parts:
 *   the RULES (start, update): the camera's turn and two switches. Pure.
 *   the BAKE: each surface's pictures from arithmetic. For every texel a
 *     HEIGHT (0 low .. 1 high: mortar and brick, grout and tile), a colour,
 *     a shine and a glow; then the height's slope across and down becomes
 *     the relief's lean (a surface that falls away to the right leans its
 *     normal to the right). Everything wraps at the picture's edge, the
 *     noise too, so the pictures repeat with no seam.
 *   the DRAW: the room's faces as plain polygons, each after a
 *     depth3_set_surface; no texture coordinate anywhere.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"
#include "game/lab_surface.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_is: a named camera for pictures */
#include "render/font.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_surface.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

/* The lab's four functions (see game/lab.h): static, called through the table LAB_DEFINE registers. */
/* Starts the lab: surfaces and relief on, the camera looking north. */
static void lab_surface_start(LabSurface *s, Uint64 seed);

/* One tick: the camera turns, FIRE switches the surfaces, ALT the relief, W or S the specular anti-aliasing. */
static void lab_surface_update(LabSurface *s, const LabTick *t);

/* The room through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_surface_draw(const LabSurface *s, Renderer *r, float alpha, float time);

/* Turns the camera slowly, taps FIRE and ALT now and then. */
static void lab_surface_bot(const LabSurface *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds and radians. */
static const float HALF_X      = 4.0f;     /* the room: from -HALF_X to HALF_X east ... */
static const float HALF_Z      = 3.5f;     /* ... -HALF_Z to HALF_Z north ... */
static const float HEIGHT      = 3.2f;     /* ... and this high */
static const float ROOF_END    = 0.5f;     /* the ceiling covers the room south of this z; north of it, open sky */
static const float WALL_SPLIT  = 1.3f;     /* the north wall is two pieces meeting here: the bricks run on */
static const float CRATE_X     = -1.6f;    /* the crate's middle ... */
static const float CRATE_Z     = -2.6f;
static const float CRATE_HALF  = 0.5f;     /* ... and half its side (it is a cube) */
static const float RAMP_FOOT   = -2.27f;   /* the ramp: from the floor at this x ... */
static const float RAMP_RISE   = 1.0f;     /* ... up to this height at the west wall (30 degrees) */
static const float RAMP_SOUTH  = 0.9f;     /* ... between these two z */
static const float RAMP_NORTH  = 2.9f;
static const float EYE_HEIGHT  = 1.6f;
static const float EYE_Z       = -1.2f;    /* the camera stands a little south of the middle */
static const float EYE_PITCH   = 0.12f;    /* looking a little down */
static const float TURN_RATE   = 1.2f;     /* the camera's turn at a full push, radians a second */
static const float LAMP_RADIUS = 2.0f;     /* the lamp's circle ... */
static const float LAMP_HEIGHT = 1.7f;     /* ... its height ... */
static const float LAMP_RATE   = 0.7f;     /* ... its radians a second ... */
static const float LAMP_REACH  = 7.0f;     /* ... and how far it lights */
static const float SKY_HALF    = 800.0f;
static const int   SKY_CUBE    = 128;      /* the sky's cube map, texels a side: what the tiles and the metal mirror */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 930.0f;
static const float HUD_SIZE    = 20.0f;
static const float HUD_STEP    = 34.0f;

/* The surfaces' numbers (render3d/depth3d_surface.h), in the order of the bake. */
enum { BRICK = 1, TILES = 2, CONCRETE = 3, METAL = 4, PLATING = 5 };
static const Depth3SurfaceLook LOOKS[LAB_SURFACE_COUNT] = {
    { .tile = 1.2f, .relief = 1.0f, .shine = 0.10f, .gloss = 0.25f, .glow = 1.0f },   /* brick: four to a repeat, matt */
    { .tile = 1.2f, .relief = 1.0f, .shine = 0.22f, .gloss = 0.80f, .glow = 1.0f },   /* tiles: 0.6 m each, glazed */
    { .tile = 2.4f, .relief = 1.0f, .shine = 0.05f, .gloss = 0.20f, .glow = 1.0f },   /* concrete: one cast panel a repeat */
    { .tile = 1.0f, .relief = 1.0f, .shine = 0.35f, .gloss = 0.65f, .glow = 1.6f },   /* metal: its strip blooms */
    { .tile = 1.0f, .relief = 1.0f, .shine = 0.40f, .gloss = 0.60f, .glow = 1.0f },   /* plating: paint, bare where it is worn */
};

/* The bake's numbers: shares of a picture, a brick or a tile. */
enum { BRICKS_ACROSS = 4, BRICK_ROWS = 12, TILES_ACROSS = 2, PLATES_ACROSS = 2 };
static const float MORTAR_U     = 0.035f;   /* half the mortar's width, as a share of a brick's length ... */
static const float MORTAR_V     = 0.10f;    /* ... and of its height */
static const float BRICK_EDGE_U = 0.05f;    /* a brick's rounded edge, the same shares */
static const float BRICK_EDGE_V = 0.14f;
static const float GROUT        = 0.012f;   /* half the grout's width, as a share of a tile */
static const float TILE_EDGE    = 0.025f;   /* a tile's bevel */
static const float SEAM         = 0.006f;   /* the concrete panels' joint, as a share of the picture */
static const float RIVET_AT     = 0.12f;    /* a rivet's distance from its plate's corner, as a share of the plate */
static const float RIVET_SIZE   = 0.045f;   /* its radius, the same */
static const float STRIP_LOW    = 0.46f;    /* the metal's glowing strip: v from here ... */
static const float STRIP_HIGH   = 0.54f;    /* ... to here */
static const float LEAN_MAX     = 0.9f;     /* the steepest lean the relief stores */
/* How strongly each surface's height becomes relief: its lean is the height's step to the next texel times this. */
static const float RELIEF_GAIN[LAB_SURFACE_COUNT] = { 3.5f, 3.0f, 10.0f, 3.0f, 3.5f };

/* Colours: art direction, so they stay in code. */
static const Color BRICK_A    = { 0.62f, 0.27f, 0.19f, 1.0f };
static const Color BRICK_B    = { 0.47f, 0.22f, 0.17f, 1.0f };
static const Color MORTAR     = { 0.56f, 0.54f, 0.50f, 1.0f };
static const Color TILE_A     = { 0.72f, 0.70f, 0.64f, 1.0f };
static const Color TILE_B     = { 0.30f, 0.34f, 0.38f, 1.0f };
static const Color GROUT_DARK = { 0.14f, 0.14f, 0.15f, 1.0f };
static const Color CONCRETE_A = { 0.52f, 0.52f, 0.50f, 1.0f };
static const Color CONCRETE_B = { 0.36f, 0.37f, 0.38f, 1.0f };
static const Color STEEL      = { 0.36f, 0.38f, 0.42f, 1.0f };
static const Color STRIP      = { 0.25f, 0.85f, 1.00f, 1.0f };
static const Color WHITE      = { 1.0f, 1.0f, 1.0f, 1.0f };    /* a surfaced face's colour: the picture as painted */
static const Color PLAIN_WALL = { 0.50f, 0.36f, 0.30f, 1.0f }; /* the faces' own colours, seen with the surfaces off */
static const Color PLAIN_FLOOR = { 0.42f, 0.42f, 0.44f, 1.0f };
static const Color PLAIN_ROOF = { 0.44f, 0.44f, 0.43f, 1.0f };
static const Color PLAIN_CRATE = { 0.45f, 0.48f, 0.52f, 1.0f };
static const Color LAMP_COLOR = { 1.8f, 1.5f, 1.1f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_surface_start(LabSurface *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->yaw = s->prev_yaw = 0.0f;
}

static void lab_surface_update(LabSurface *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->yaw += (in->axis[AXIS_LOOK_X] + in->move_x) * TURN_RATE * t->dt;
    const float turn = 2.0f * SDL_PI_F;   /* kept within one turn either way, prev_ moved with it */
    if (s->yaw > turn)  { s->yaw -= turn; s->prev_yaw -= turn; }
    if (s->yaw < -turn) { s->yaw += turn; s->prev_yaw += turn; }
    if (input_pressed(in, ACTION_FIRE)) {
        s->plain = !s->plain;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->plain ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->flat = !s->flat;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->flat ? 3 : 2, (float)GAME_WIDTH * 0.5f);
    }
    /* W or S is an axis, not a button: the switch acts on the tick the push begins. */
    const bool push = in->move_y != 0.0f || in->axis[AXIS_MOVE_Y] != 0.0f;   /* the bot sets the axis itself */
    if (push && !s->pushed) {
        s->sharp = !s->sharp;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->sharp ? 5 : 4, (float)GAME_WIDTH * 0.5f);
    }
    s->pushed = push;
}

/* ---- The bake ---------------------------------------------------------------- */

/* A repeatable "random" number 0..1 for a cell of a grid (an integer hash:
 * multiply, shift and xor until every bit depends on every input bit). */
static float cell_random(int x, int y, int seed)
{
    Uint32 h = (Uint32)x * 374761393u + (Uint32)y * 668265263u + (Uint32)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFFu) / 16777215.0f;
}

/* Smooth noise 0..1 at (u, v), 'across' cells across the picture and
 * 'down' cells down it; the cells wrap round at the picture's edges, so
 * the noise repeats with it. */
static float wrap_noise(float u, float v, int across, int down, int seed)
{
    const float fx = u * (float)across, fy = v * (float)down;
    const int ix = (int)SDL_floorf(fx), iy = (int)SDL_floorf(fy);
    const float tx = fx - (float)ix, ty = fy - (float)iy;
    const float sx = tx * tx * (3.0f - 2.0f * tx), sy = ty * ty * (3.0f - 2.0f * ty);
    const int x0 = ((ix % across) + across) % across, y0 = ((iy % down) + down) % down;
    const int x1 = (x0 + 1) % across, y1 = (y0 + 1) % down;
    const float top = cell_random(x0, y0, seed) + (cell_random(x1, y0, seed) - cell_random(x0, y0, seed)) * sx;
    const float low = cell_random(x0, y1, seed) + (cell_random(x1, y1, seed) - cell_random(x0, y1, seed)) * sx;
    return top + (low - top) * sy;
}

/* Four octaves of wrap_noise, each twice as fine and half as strong: about 0..1. */
static float wrap_fbm(float u, float v, int period, int seed)
{
    float sum = 0.0f, amp = 0.5f;
    for (int i = 0; i < 4; i++) {
        sum += amp * wrap_noise(u, v, period << i, period << i, seed + i);
        amp *= 0.5f;
    }
    return sum / 0.9375f;
}

static float ramp01(float x)
{
    return SDL_clamp(x, 0.0f, 1.0f);
}

static Color mix(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

static Color shade(Color c, float k)
{
    return (Color){ c.r * k, c.g * k, c.b * k, 1.0f };
}

/* One texel of a surface before its relief is worked out. */
typedef struct Texel {
    Color colour;
    float height;   /* 0 low .. 1 high */
    float shine;    /* 0..1 */
    float glow;     /* 0..1 */
} Texel;

/* BRICK: rows of bricks, every other row shifted half a brick, mortar
 * between them sunk and matt; each brick its own shade, all of them rough. */
static Texel brick_texel(float u, float v)
{
    const float rv = v * (float)BRICK_ROWS;
    const int row = (int)rv;
    const float bu = u * (float)BRICKS_ACROSS + (row % 2 == 0 ? 0.0f : 0.5f);
    const int col = (int)bu % BRICKS_ACROSS;
    const float fu = bu - SDL_floorf(bu), fv = rv - (float)row;
    const float edge_u = (SDL_min(fu, 1.0f - fu) - MORTAR_U) / BRICK_EDGE_U;
    const float edge_v = (SDL_min(fv, 1.0f - fv) - MORTAR_V) / BRICK_EDGE_V;
    const float body = ramp01(SDL_min(edge_u, edge_v));   /* 0 in the mortar, 1 on the brick's face */
    const float rough = wrap_fbm(u, v, 32, 11);
    const Color brick = shade(mix(BRICK_A, BRICK_B, cell_random(col, row, 3)), 0.8f + 0.4f * rough);
    const Color mortar = shade(MORTAR, 0.85f + 0.3f * wrap_fbm(u, v, 64, 5));
    return (Texel){ .colour = mix(mortar, brick, body), .height = body * (0.8f + 0.2f * rough) + 0.1f * rough,
                    .shine = body * 0.5f };
}

/* TILES: two by two glazed tiles in two stones, veined, a narrow bevel down to dark grout. */
static Texel tiles_texel(float u, float v)
{
    const float tu = u * (float)TILES_ACROSS, tv = v * (float)TILES_ACROSS;
    const int cu = (int)tu, cv = (int)tv;
    const float fu = tu - (float)cu, fv = tv - (float)cv;
    const float edge = SDL_min(SDL_min(fu, 1.0f - fu), SDL_min(fv, 1.0f - fv));
    const float body = ramp01((edge - GROUT) / TILE_EDGE);
    const float veins = SDL_fabsf(wrap_fbm(u, v, 8, 21 + 7 * ((cu + cv) % 2)) - 0.5f) * 2.0f;   /* 0 on a vein */
    const Color stone = (cu + cv) % 2 == 0 ? TILE_A : TILE_B;
    const Color tile = shade(stone, 0.75f + 0.3f * ramp01(veins * 4.0f));
    return (Texel){ .colour = mix(GROUT_DARK, tile, body), .height = body, .shine = body };
}

/* CONCRETE: blotched grey, a fine grain, small pocks, and the joint of one cast panel a repeat. */
static Texel concrete_texel(float u, float v)
{
    const float blotch = wrap_fbm(u, v, 4, 31), grain = wrap_fbm(u, v, 48, 37);
    const float pock = ramp01((wrap_noise(u, v, 40, 40, 41) - 0.82f) * 12.0f);   /* 1 inside a pock */
    const float joint_at = SDL_min(SDL_min(u, 1.0f - u), SDL_min(v, 1.0f - v));
    const float joint = 1.0f - ramp01(joint_at / SEAM);                       /* 1 in the joint */
    const float sunk = SDL_max(pock, joint);
    const Color c = shade(mix(CONCRETE_B, CONCRETE_A, blotch), (0.85f + 0.3f * grain) * (1.0f - 0.45f * sunk));
    return (Texel){ .colour = c, .height = 0.6f + 0.15f * grain - 0.5f * sunk, .shine = 0.3f * (1.0f - sunk) };
}

/* METAL: two by two brushed steel plates with a rivet near each corner, and a glowing strip across the middle. */
static Texel metal_texel(float u, float v)
{
    if (v > STRIP_LOW && v < STRIP_HIGH) return (Texel){ .colour = STRIP, .height = 0.5f, .glow = 1.0f };
    const float pu = u * (float)PLATES_ACROSS, pv = v * (float)PLATES_ACROSS;
    const float fu = pu - SDL_floorf(pu), fv = pv - SDL_floorf(pv);
    const float edge = SDL_min(SDL_min(fu, 1.0f - fu), SDL_min(fv, 1.0f - fv));
    const float plate = ramp01(edge / 0.02f);   /* 0 in the seam between plates */
    /* The nearest corner's rivet: a round bump. */
    const float ru = SDL_min(fu, 1.0f - fu) - RIVET_AT, rv = SDL_min(fv, 1.0f - fv) - RIVET_AT;
    const float from_rivet = SDL_sqrtf(ru * ru + rv * rv) / RIVET_SIZE;
    const float rivet = from_rivet < 1.0f ? SDL_sqrtf(1.0f - from_rivet * from_rivet) : 0.0f;
    /* Brushed: noise stretched along u (few cells across, many down). */
    const float brushed = wrap_noise(u, v, 4, 128, 51) * 0.6f + wrap_fbm(u, v, 8, 57) * 0.4f;
    const Color c = shade(STEEL, (0.75f + 0.4f * brushed) * (0.45f + 0.55f * plate));
    return (Texel){ .colour = c, .height = 0.5f * plate + 0.5f * rivet + 0.03f * brushed, .shine = plate * (0.7f + 0.3f * brushed) };
}

/* PLATING: pale painted plates (a thing's own colour tints them), two
 * across and two down, a fine sunk seam between them, a bolt in each
 * corner, and the paint worn through to bare steel in patches and along
 * the seams: the bare steel darker and far shinier. */
static Texel plating_texel(float u, float v)
{
    enum { ACROSS = 2, DOWN = 2 };
    const float rv = v * (float)DOWN;
    const int row = (int)rv;
    const float pu = u * (float)ACROSS;
    const float fu = pu - SDL_floorf(pu), fv = rv - (float)row;
    const float edge_u = SDL_min(fu, 1.0f - fu) / (float)ACROSS, edge_v = SDL_min(fv, 1.0f - fv) / (float)DOWN;
    const float edge = SDL_min(edge_u, edge_v);                 /* the distance to the seam, as a share of the picture */
    const float plate = ramp01((edge - 0.002f) / 0.006f);       /* 0 in the seam */
    const float bu = edge_u - 0.04f, bv = edge_v - 0.04f;
    const float from_bolt = SDL_sqrtf(bu * bu + bv * bv) / 0.011f;
    const float bolt = from_bolt < 1.0f ? SDL_sqrtf(1.0f - from_bolt * from_bolt) : 0.0f;
    /* Wear: patches of noise, more of it close to a seam. */
    const float worn = ramp01((wrap_fbm(u, v, 12, 71) + 0.3f * (1.0f - ramp01(edge / 0.025f)) - 0.68f) * 9.0f);
    const float grain = wrap_fbm(u, v, 64, 77);
    const int cell = ((int)SDL_floorf(pu) % ACROSS + ACROSS) % ACROSS;
    const Color paint = shade((Color){ 0.86f, 0.86f, 0.84f, 1.0f }, 0.9f + 0.1f * cell_random(cell, row, 9) + 0.06f * grain);
    const Color bare = shade(STEEL, 0.7f + 0.5f * grain);
    const Color c = shade(mix(paint, bare, SDL_max(worn, bolt)), 0.5f + 0.5f * plate);
    return (Texel){ .colour = c, .height = plate * (0.6f - 0.08f * worn) + 0.4f * bolt + 0.02f * grain,
                    .shine = plate * (0.3f + 0.65f * SDL_max(worn, bolt)) };
}

static Uint8 to_byte(float v)
{
    return (Uint8)(SDL_clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

void lab_surface_bake(int which, Uint8 *colour, Uint8 *surface, float *height)
{
    const int size = LAB_SURFACE_PICTURE;
    which = SDL_clamp(which, 0, LAB_SURFACE_COUNT - 1);
    /* First pass: colour, shine and glow into the pictures, the height into the scratch. */
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const float u = ((float)x + 0.5f) / (float)size, v = ((float)y + 0.5f) / (float)size;
            const Texel t = which == 0 ? brick_texel(u, v) : which == 1 ? tiles_texel(u, v)
                          : which == 2 ? concrete_texel(u, v) : which == 3 ? metal_texel(u, v) : plating_texel(u, v);
            const size_t at = (size_t)y * (size_t)size + (size_t)x;
            height[at] = t.height;
            colour[at * 4u] = to_byte(t.colour.r); colour[at * 4u + 1u] = to_byte(t.colour.g);
            colour[at * 4u + 2u] = to_byte(t.colour.b); colour[at * 4u + 3u] = 255;
            surface[at * 4u + 2u] = to_byte(t.shine);
            surface[at * 4u + 3u] = to_byte(t.glow);
        }
    }
    /* Second pass: the lean from the height's slope, wrapping at the edges.
     * Where the height falls towards larger u the surface faces that way: a positive lean along u. */
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const int l = (x + size - 1) % size, r = (x + 1) % size, up = (y + size - 1) % size, dn = (y + 1) % size;
            const float across = (height[y * size + r] - height[y * size + l]) * 0.5f;
            const float down = (height[dn * size + x] - height[up * size + x]) * 0.5f;
            const size_t at = ((size_t)y * (size_t)size + (size_t)x) * 4u;
            surface[at] = depth3_model_lean_byte(SDL_clamp(-across * RELIEF_GAIN[which], -LEAN_MAX, LEAN_MAX));
            surface[at + 1u] = depth3_model_lean_byte(SDL_clamp(-down * RELIEF_GAIN[which], -LEAN_MAX, LEAN_MAX));
        }
    }
}

/* ---- The draw side ----------------------------------------------------------- */

static bool g_made;   /* the surfaces were given to the labs' pass (it owns them: nothing to release here) */

/* The pass is going (labs_gpu_shutdown): a new one must be given the surfaces again. */
static void forget(void)
{
    g_made = false;
}

/* Bakes the surfaces and begins loading them into pass 'd' (BORROWED): the
 * engine copies the pictures and makes their mipmaps on worker threads
 * (depth3_load_surfaces_begin), so the room shows its faces' own colours and
 * patterns for the first frame or two, then the surfaces. The pictures'
 * bytes are needed only for the call: allocated here (8 MB, too much for
 * the stack), freed before returning. A failure is logged by the engine and
 * the room stays in its faces' colours and patterns. */
static void make_all(Depth3 *d)
{
    g_made = true;
    const size_t picture = (size_t)LAB_SURFACE_PICTURE * LAB_SURFACE_PICTURE * 4u;   /* one picture's bytes */
    Uint8 *bytes = SDL_malloc(picture * 2u * LAB_SURFACE_COUNT);                      /* OWNED here */
    float *height = SDL_malloc((size_t)LAB_SURFACE_PICTURE * LAB_SURFACE_PICTURE * sizeof *height);
    if (bytes != NULL && height != NULL) {
        Depth3MaterialPixels pixels[LAB_SURFACE_COUNT];
        Depth3SurfaceSource sources[LAB_SURFACE_COUNT];
        depth3_surface_sources_default(sources, LAB_SURFACE_COUNT);
        for (int i = 0; i < LAB_SURFACE_COUNT; i++) {
            Uint8 *colour = bytes + picture * 2u * (size_t)i, *surface = colour + picture;
            lab_surface_bake(i, colour, surface, height);
            pixels[i] = (Depth3MaterialPixels){ .size = LAB_SURFACE_PICTURE, .colour = colour, .surface = surface };
            sources[i].pixels = &pixels[i];
            sources[i].look = LOOKS[i];
        }
        (void)depth3_load_surfaces_begin(d, sources, LAB_SURFACE_COUNT, LAB_SURFACE_PICTURE);
    }
    SDL_free(bytes);   /* SDL_free(NULL) is safe */
    SDL_free(height);
    (void)lab_gpu_on_release(forget);
}

/* One four-cornered face with 'surface' over it; with the surfaces off
 * ('plain') the same face in its own colour and pattern. */
static void face(Depth3 *d, bool plain, int surface, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 normal, Color own,
                 Depth3Pattern pattern)
{
    const Vec3 corners[4] = { a, b, c, e };
    depth3_set_surface(d, plain ? 0 : surface);
    depth3_polygon(d, corners, 4, normal, plain ? own : WHITE, 0.0f, pattern);
}

/* The room's shell: floor, four walls (the north one in two pieces), half a ceiling. */
static void draw_shell(Depth3 *d, bool plain)
{
    const float x = HALF_X, z = HALF_Z, h = HEIGHT;
    face(d, plain, TILES, vec3(-x, 0, -z), vec3(x, 0, -z), vec3(x, 0, z), vec3(-x, 0, z), vec3(0, 1, 0), PLAIN_FLOOR,
         DEPTH3_PATTERN_GRATING);
    face(d, plain, BRICK, vec3(-x, 0, z), vec3(WALL_SPLIT, 0, z), vec3(WALL_SPLIT, h, z), vec3(-x, h, z), vec3(0, 0, -1),
         PLAIN_WALL, DEPTH3_PATTERN_PANELS);
    face(d, plain, BRICK, vec3(WALL_SPLIT, 0, z), vec3(x, 0, z), vec3(x, h, z), vec3(WALL_SPLIT, h, z), vec3(0, 0, -1),
         PLAIN_WALL, DEPTH3_PATTERN_PANELS);
    face(d, plain, BRICK, vec3(-x, 0, -z), vec3(x, 0, -z), vec3(x, h, -z), vec3(-x, h, -z), vec3(0, 0, 1), PLAIN_WALL,
         DEPTH3_PATTERN_PANELS);
    face(d, plain, BRICK, vec3(x, 0, -z), vec3(x, 0, z), vec3(x, h, z), vec3(x, h, -z), vec3(-1, 0, 0), PLAIN_WALL,
         DEPTH3_PATTERN_PANELS);
    face(d, plain, BRICK, vec3(-x, 0, -z), vec3(-x, 0, z), vec3(-x, h, z), vec3(-x, h, -z), vec3(1, 0, 0), PLAIN_WALL,
         DEPTH3_PATTERN_PANELS);
    face(d, plain, CONCRETE, vec3(-x, h, -z), vec3(x, h, -z), vec3(x, h, ROOF_END), vec3(-x, h, ROOF_END), vec3(0, -1, 0),
         PLAIN_ROOF, DEPTH3_PATTERN_PLAIN);
}

/* The metal crate (four sides and a top) and the concrete ramp against the west wall. */
static void draw_things(Depth3 *d, bool plain)
{
    const float x0 = CRATE_X - CRATE_HALF, x1 = CRATE_X + CRATE_HALF, z0 = CRATE_Z - CRATE_HALF, z1 = CRATE_Z + CRATE_HALF;
    const float top = CRATE_HALF * 2.0f;
    const Depth3Pattern hull = DEPTH3_PATTERN_HULL;
    face(d, plain, METAL, vec3(x0, 0, z0), vec3(x1, 0, z0), vec3(x1, top, z0), vec3(x0, top, z0), vec3(0, 0, -1), PLAIN_CRATE, hull);
    face(d, plain, METAL, vec3(x0, 0, z1), vec3(x1, 0, z1), vec3(x1, top, z1), vec3(x0, top, z1), vec3(0, 0, 1), PLAIN_CRATE, hull);
    face(d, plain, METAL, vec3(x0, 0, z0), vec3(x0, 0, z1), vec3(x0, top, z1), vec3(x0, top, z0), vec3(-1, 0, 0), PLAIN_CRATE, hull);
    face(d, plain, METAL, vec3(x1, 0, z0), vec3(x1, 0, z1), vec3(x1, top, z1), vec3(x1, top, z0), vec3(1, 0, 0), PLAIN_CRATE, hull);
    face(d, plain, METAL, vec3(x0, top, z0), vec3(x1, top, z0), vec3(x1, top, z1), vec3(x0, top, z1), vec3(0, 1, 0), PLAIN_CRATE, hull);
    /* The ramp's slanted face: its normal leans east by the slope's angle. */
    const float run = -HALF_X - RAMP_FOOT;   /* negative: it rises towards the west */
    const Vec3 slope_normal = vec3_normalise(vec3(RAMP_RISE, -run, 0.0f), vec3(0, 1, 0));
    face(d, plain, CONCRETE, vec3(RAMP_FOOT, 0, RAMP_SOUTH), vec3(RAMP_FOOT, 0, RAMP_NORTH), vec3(-HALF_X, RAMP_RISE, RAMP_NORTH),
         vec3(-HALF_X, RAMP_RISE, RAMP_SOUTH), slope_normal, PLAIN_ROOF, DEPTH3_PATTERN_PLAIN);
    /* Its two sides: triangles, in brick. */
    const Vec3 south[3] = { vec3(RAMP_FOOT, 0, RAMP_SOUTH), vec3(-HALF_X, 0, RAMP_SOUTH), vec3(-HALF_X, RAMP_RISE, RAMP_SOUTH) };
    const Vec3 north[3] = { vec3(RAMP_FOOT, 0, RAMP_NORTH), vec3(-HALF_X, 0, RAMP_NORTH), vec3(-HALF_X, RAMP_RISE, RAMP_NORTH) };
    depth3_set_surface(d, plain ? 0 : BRICK);
    depth3_polygon(d, south, 3, vec3(0, 0, -1), plain ? PLAIN_WALL : WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_polygon(d, north, 3, vec3(0, 0, 1), plain ? PLAIN_WALL : WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
    depth3_set_surface(d, 0);
}

void lab_surface_load(Depth3 *d, bool flat)
{
    if (!g_made) make_all(d);
    for (int i = 0; i < LAB_SURFACE_COUNT; i++) {   /* the looks are the game's to set, any time outside depth3_end */
        Depth3SurfaceLook look = LOOKS[i];
        if (flat) look.relief = 0.0f;
        depth3_surface_set_look(d, i + 1, &look);
    }
}

/* The 3D half: the room, the lamp, the scene. */
static void draw_room(const LabSurface *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    lab_surface_load(d, s->flat);
    if (!depth3_begin(d, r)) return;
    draw_shell(d, s->plain);
    draw_things(d, s->plain);
    /* A named camera for pictures (PERDIA_VIEW=graze, Debug builds: core/snap.h):
     * low over the tiles, looking along them at the lamp held still, where
     * the highlights are at their thinnest; "graze-sharp" is the same view
     * with the specular anti-aliasing off, to compare. */
    const bool graze_sharp = snap_view_is("graze-sharp"), graze = graze_sharp || snap_view_is("graze");
    const float a = time * LAMP_RATE;
    const Vec3 lamp_at = graze ? vec3(0.4f, 0.9f, 2.6f)
                               : vec3(SDL_cosf(a) * LAMP_RADIUS, LAMP_HEIGHT, SDL_sinf(a) * LAMP_RADIUS - 0.5f);
    depth3_add_light(d, &(Depth3Lamp){ .light = { lamp_at, LAMP_REACH, LAMP_COLOR } });

    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3(0.0f, EYE_HEIGHT, EYE_Z);
    scene.view = basis3_from_yaw_pitch_roll(s->prev_yaw + (s->yaw - s->prev_yaw) * alpha, EYE_PITCH, 0.0f);
    scene.time = time;
    scene.sky_box = SKY_HALF;
    scene.sky_cube = SKY_CUBE;
    scene.fog_density = 0.004f;
    scene.specular_aa = (s->sharp || graze_sharp) ? 0.0f : 1.0f;
    if (graze) depth3_look_at(&scene, vec3(-0.3f, 0.32f, -3.2f), vec3(0.3f, 0.1f, 1.5f), vec3(0, 1, 0));
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabSurface *s, Renderer *r, const Depth3 *d)
{
    const bool drawn = d != NULL;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.9f), (float)GAME_WIDTH, HUD_STEP * 2.8f, (Color){ 0, 0, 0, 0.55f });
    const char *first = !drawn ? "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN"
                      : depth3_surfaces_loading(d) ? "LOADING THE SURFACES ON WORKER THREADS: THE FACES' OWN COLOUR AND PATTERN UNTIL THEN"
                      : s->plain ? "SURFACES OFF: THE SAME FACES WITH THEIR OWN COLOUR AND PATTERN"
                      : s->flat ? "FOUR SURFACES, THEIR RELIEF OFF (COLOUR, SHINE AND GLOW STILL FROM THE PICTURES)"
                      : s->sharp ? "SPECULAR ANTI-ALIASING OFF: SMALL BEVELS AND RIVETS GLITTER AS THE CAMERA TURNS"
                                : "FOUR SURFACES LAID BY WORLD POSITION: BRICK, TILES, CONCRETE, METAL. NO TEXTURE COORDINATES";
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "FIRE: SURFACES   ALT: RELIEF   W: SPECULAR ANTI-ALIASING (EACH OFF / ON)   ARROWS: TURN",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_surface_draw(const LabSurface *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_room(s, d, r, alpha, time);
    draw_hud(s, r, d);   /* after depth3_end: the 3D picture is under it */
}

static void lab_surface_bot(const LabSurface *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 540) % 2 == 0) ? -0.35f : 0.35f;   /* round one way, then the other */
    const Uint64 t = tick % 1200;                                        /* every 20 s: */
    in->down[ACTION_FIRE] = (t >= 480 && t < 483) || (t >= 570 && t < 573);   /* the surfaces off from 8 s to 9.5 s */
    in->down[ACTION_ALT] = (t >= 660 && t < 663) || (t >= 750 && t < 753);    /* the relief off from 11 s to 12.5 s */
    in->axis[AXIS_MOVE_Y] = ((t >= 840 && t < 843) || (t >= 930 && t < 933)) ? -1.0f : 0.0f;   /* the anti-aliasing off from 14 s to 15.5 s */
}

/* LATHE 3D: FIRE steps the segments, and the shapes the draw side keeps
 * as meshes grow with them and always fit its vertex array. They are drawn
 * here into a COLLECTING pass, as the draw side does before a refill. */
/* SURFACE: the four baked surfaces are pictures a pass can take (every lean
 * a byte 1..255, the brick's mortar matt, the metal's strip the only glow),
 * and they repeat: the concrete's left and right columns are neighbours. */
static void lab_surface_check(void)
{
    enum { N = LAB_SURFACE_PICTURE };
    static Uint8 colour[N * N * 4], surface[N * N * 4];   /* static: a megabyte each, not on the stack */
    static float height[N * N];
    for (int which = 0; which < LAB_SURFACE_COUNT; which++) {
        lab_surface_bake(which, colour, surface, height);
        int bad = 0, glowing = 0, seam = 0;
        for (int i = 0; i < N * N; i++) {
            if (surface[i * 4] == 0 || surface[i * 4 + 1] == 0 || colour[i * 4 + 3] != 255) bad++;
            if (surface[i * 4 + 3] > 0) glowing++;
        }
        for (int y = 0; y < N; y++) seam += SDL_abs((int)colour[(y * N) * 4] - (int)colour[(y * N + N - 1) * 4]);
        CHECK(bad == 0);
        CHECK(which == 3 ? glowing > 0 && surface[(N / 2 * N) * 4 + 3] == 255 : glowing == 0);
        if (which == 2) CHECK(seam / N < 12);   /* no jump at the edge: the noise wraps */
        if (which == 0) CHECK(surface[2] == 0 && surface[(20 * N + 60) * 4 + 2] > 0);   /* mortar, then a brick */
    }
    LabSurface s;
    SDL_memset(&s, 0, sizeof s);
    lab_surface_start(&s, 1);
    CHECK(!s.plain && !s.flat && !s.sharp && s.switches == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(surface, LabSurface, "SURFACE", "TEXTURED WALLS, FLOOR AND CEILING LAID BY WORLD POSITION. FIRE: OFF / ON. ALT: RELIEF", "lit", lab_surface_check);
