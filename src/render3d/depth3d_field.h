/* =============================================================================
 * render3d/depth3d_field.h: a HEIGHT FIELD in the lit pass, drawn straight
 * from a GPU buffer: a tank of water (refraction, caustics, reflection) or a
 * coloured map of a value over a plane
 *
 * OPTIONAL, beside the rest of the lit pass (render3d/depth3d.h): a game that
 * never calls depth3_field pays nothing (no pipeline, no memory).
 *
 * WHAT. A grid of VALUES, one a vertex, row after row in a storage buffer
 * on the GPU (one float each): the height of a simulated water surface, a
 * membrane, a temperature over a plate. The pass is told "draw the part
 * cols x rows from vertex (i0, k0) of this grid" and the vertex shader reads
 * each vertex's value from the buffer by its number, lifts it into a height
 * and works its normal out from its neighbours. The CPU lists nothing per
 * vertex per frame: the buffer is filled by depth3_field_upload (an array
 * the CPU keeps) or written by a COMPUTE SHADER (render/gpu_compute.h) that
 * steps the simulation where it lies.
 *
 * THE LIFT. A value v becomes the height
 *     y = level + height x L(v),   L(v) = v (limit 0), or
 *     L(v) = limit x s / sqrt(1 + s^2),  s = v / limit,
 * linear for small values and levelling off at 'limit' (a dipper's own
 * splash, far higher than the waves it sends, then does not spike the
 * picture). depth3_field_lift is the same sum on the CPU.
 *
 * TWO LOOKS.
 *   DEPTH3_FIELD_WATER: a tank of clear water over a flat FLOOR 'depth'
 *     below the still surface, every pixel worked out as light does it:
 *       - FRESNEL: how much the surface mirrors, by Schlick's formula
 *         F = F0 + (1 - F0)(1 - cos)^5 with F0 = ((n - 1) / (n + 1))^2
 *         (2 % seen from straight above, all of it edge-on);
 *       - what it mirrors: the lit pass's own sky cube and the studio
 *         (Depth3Scene.reflect_studio), the sun's and the lamps' glints;
 *       - REFRACTION: the eye's ray bent into the water by Snell's law
 *         (refract with 1 / n) and followed to the floor (or a side of the
 *         tank, when it meets one first), so the floor's squared lines
 *         wobble under the waves as through a real tank;
 *       - CAUSTICS: the floor lit by a LAMP above (or the sun) through the
 *         same surface. Each wave crest is a weak lens: a ray through a
 *         slope s leans by about s (1 - 1 / n), so the light through the
 *         point x of the surface lands at x + D (1 - 1/n) grad h, D the
 *         depth. Light is neither made nor lost, so where that map squeezes
 *         an area the floor is brighter by the ratio of the areas,
 *             I = 1 / |det(1 + D (1 - 1/n) H)|,
 *         H the surface's matrix of second derivatives: bright lines under
 *         the crests (which focus), dim bands under the troughs, the
 *         classic picture a ripple tank throws on its screen. Paraxial (the
 *         light near the vertical, the slopes small) and capped at
 *         DEPTH3_FIELD_CAUSTIC_MAX where the map folds (a true focus). The
 *         lens is the REAL surface (Depth3FieldWater.lens_height): a picture
 *         that draws the waves taller than they are does not change the
 *         light they throw; depth3_field_caustic_at is the same sum on the CPU;
 *       - ABSORPTION: light through water loses a share of each colour
 *         a unit of path (Beer-Lambert: exp(-absorb x path)), on its way
 *         down from the lamp and up to the eye, and gains the water's own
 *         'body' colour scattered back: deeper looks bluer-green.
 *     The water is OPAQUE to the pass: it draws its floor itself, so
 *     whatever the game drew under it is hidden (draw the tank's floor
 *     anyway: a collecting pass, a shadow, an old driver).
 *   A GLASS FLOOR OVER A SCREEN (Depth3FieldWater.screen > 0): the tank of
 *     a school RIPPLE TANK, a tray with a clear glass bottom standing on
 *     legs, the lamp above, a white SCREEN (the floor's colour and lines)
 *     'screen' below the glass. The light goes on through the glass; out
 *     of the water into air every tilt grows n times (Snell's law, small
 *     angles), so a slope s of the surface moves the light on the screen by
 *         kd = (n - 1) (depth / n + screen)   times s,
 *     which is depth (1 - 1/n) with no screen: a screen well below makes
 *     the crests strong lenses, and their bright lines sharp. A lamp at a
 *     height H over the water spreads its light as it goes down: the
 *     picture is M = (H + depth / n + screen) / H times as large as the
 *     water (the water counting as depth / n of air: the paraxial
 *     "apparent depth"), so as dim by 1 / M^2, and the lens is kd / M
 *     strong at that scale. The screen's brightness is then
 *         I = 1 / (M^2 |det(1 + (kd / M) H)|)
 *     times the lamp's light on the water (light conserved, as above), and
 *     the eye looking into the water sees through the glass down to the
 *     screen (bent again, out of the water: refract with n). Round the
 *     water the frame's shadow ('frame' wide) and, past it, the lamp's
 *     own light falling straight on the screen (1 / M^2 with the water
 *     counted at its full depth). The screen is also DRAWN where the eye
 *     sees it past the tank ('screen_reach' round the window): one quad,
 *     in the same pipeline. depth3_field_screen_light is the same sum on
 *     the CPU.
 *   DEPTH3_FIELD_MAP: the value as a colour (four stops from 0 to 'full')
 *     on a matt surface lit as everything else, with an optional glow on the
 *     highest values: a map of a quantity, not a material.
 *
 * ORDER AND DEPTH: drawn in the main pass with the opaque things (depth
 * tested and written, after the meshes, before the sky), lit by the sun
 * (its shadow taken), the many lights and the fog of the pass. It casts no
 * shadow (it is not drawn in the shadow pass). Not culled: one draw a field.
 *
 * COST. Six vertices a cell (no vertex or index buffer: the vertex shader
 * makes them from their numbers), five reads of the buffer a vertex. The
 * water's pixels read it again for the caustics (nine bilinear samples:
 * about forty reads a pixel); a 192 x 192 field filling a 4K picture costs
 * well under a millisecond on a desktop GPU.
 *
 * OWNERSHIP: depth3_field copies the Depth3Field (the caller's may go); its
 * buffer is BORROWED until the frame is drawn, and is the CALLER'S
 * (depth3_field_buffer_create / _release, before the pass is shut down).
 * The pass's pipeline is OWNED by the Depth3, made by the first frame with
 * a field, released by depth3_shutdown. At most DEPTH3_MAX_FIELDS a frame.
 *
 * HEADLESS: a collecting pass (depth3_begin_collect) keeps the frame's
 * fields all the same (depth3_fields), a NULL buffer included, so a game's
 * drawing is checked with no GPU; the pure sums below need no pass at all.
 *
 * Example (from labs/game/lab_field.c):
 *     g_heights = depth3_field_buffer_create(d, GRID * GRID);           // once
 *     (void)depth3_field_upload(d, g_heights, GRID * GRID, s->u);       // each frame (or a compute shader writes it)
 *     Depth3Field f;
 *     depth3_field_default(&f, DEPTH3_FIELD_WATER);
 *     f.buffer = g_heights;
 *     f.grid_cols = f.grid_rows = f.cols = f.rows = GRID;
 *     f.x0 = f.z0 = -0.5f * (GRID - 1) * CELL;
 *     f.cell = CELL;
 *     f.water.lamp = vec3(0.0f, 6.0f, 0.0f);
 *     (void)depth3_field(d, &f);   // between depth3_begin and depth3_end
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"

enum {
    DEPTH3_MAX_FIELDS = 4,                  /* fields a frame; more are refused (Depth3.field_dropped) */
    DEPTH3_FIELD_MAX_SIDE = 4096,           /* vertices along a grid's side at most */
};
/* The brightest a caustic makes the floor (times the light on flat water):
 * where the lens map folds over (a focus) the paraxial sum has no limit. */
#define DEPTH3_FIELD_CAUSTIC_MAX 5.0f

/* How a field is drawn. */
typedef enum Depth3FieldLook {
    DEPTH3_FIELD_WATER,   /* a tank of water over a floor (above) */
    DEPTH3_FIELD_MAP,     /* the value as a colour, matt */
} Depth3FieldLook;

/* The water's look (DEPTH3_FIELD_WATER). Lengths in world units. */
typedef struct Depth3FieldWater {
    float depth;          /* the floor below the still surface (> 0) */
    Color floor;          /* the floor's colour (albedo) ... */
    Color lines;          /* ... and its squared lines' */
    float line_spacing;   /* between the lines (0: none) */
    Color wall;           /* the tank's sides, where a ray under the water meets one before the floor */
    Color absorb;         /* rgb: the share of each colour taken a unit of path, as a rate (0: clear) */
    Color body;           /* the water's own colour, scattered back from inside it */
    float ior;            /* the refractive index (water: 1.33) */
    float lens_height;    /* the caustics' lift: world units of the REAL surface a unit of value (0: the drawn lift).
                           * When the drawn waves are exaggerated for the eye, the light is still bent by the true ones */
    Vec3  lamp;           /* a lamp above the water: its place (the caustics' light) ... */
    Color lamp_light;     /* ... and its light on the water (HDR; black: no lamp, the sun lights the floor) */
    float gloss;          /* 0 .. 1: how sharp the mirror and the glints are */
    float screen;         /* > 0: the floor is clear GLASS and a SCREEN ('floor' and 'lines') lies this far below it
                           * (A GLASS FLOOR OVER A SCREEN above); 0: the floor itself, opaque */
    float screen_reach;   /* how far the screen is drawn past the window each way (0: only seen through the water) */
    float frame;          /* the width of the opaque frame round the water: its shadow on the screen */
} Depth3FieldWater;

/* The map's look (DEPTH3_FIELD_MAP). */
typedef struct Depth3FieldMap {
    Color stops[4];       /* the colour at 0, 1/3, 2/3 and all of 'full' (between: blended) */
    float full;           /* the value shown as the last stop (> 0); above it the same */
    float glow;           /* its own light at 'full', falling as (v / full)^3 (0: none) */
} Depth3FieldMap;

/* A field for one frame (a value: copy it). depth3_field_default fills a
 * usable one; then set the buffer and the grid. */
typedef struct Depth3Field {
    SDL_GPUBuffer *buffer;      /* BORROWED: grid_cols x grid_rows floats, vertex (i, k) at i + grid_cols k */
    int   grid_cols, grid_rows; /* the buffer's whole grid (2 .. DEPTH3_FIELD_MAX_SIDE each) */
    int   i0, k0;               /* the first vertex drawn ... */
    int   cols, rows;           /* ... and how many each way (2 or more, inside the grid) */
    float x0, z0;               /* world x, z of grid vertex (0, 0) ... */
    float cell;                 /* ... and the distance between neighbours (> 0) */
    float level;                /* y of a value of 0 */
    float height;               /* world units of lift a unit of value */
    float limit;                /* where the lift levels off (in values; 0: linear) */
    Depth3FieldLook  look;
    Depth3FieldWater water;     /* read when look is DEPTH3_FIELD_WATER */
    Depth3FieldMap   map;       /* read when look is DEPTH3_FIELD_MAP */
} Depth3Field;

/* Fills '*f' (every byte) with 'look' and: no buffer, no grid, level 0,
 * height 1, linear; clear water 0.5 deep over a pale floor with lines every
 * 0.5 (no screen), a slight blue-green tint, n 1.33, no lamp (the sun), gloss 0.85; a
 * heat map (dark blue, green, amber, white) full at 1 with a little glow. */
void depth3_field_default(Depth3Field *f, Depth3FieldLook look);

/* Adds a field to this frame (a copy; its buffer borrowed until the frame is
 * drawn). Between depth3_begin and depth3_end; also on a collecting pass,
 * which keeps the list for a test. False when not added: outside a frame,
 * the list full, or a grid that does not fit (counted in d->field_dropped). */
bool depth3_field(Depth3 *d, const Depth3Field *f);

/* This frame's fields as added (d->field_count of them), or NULL if none. */
const Depth3Field *depth3_fields(const Depth3 *d);

/* A buffer of 'count' floats on d's device, which the pass reads and a
 * compute shader may write. Undefined until filled. OWNED by the caller:
 * depth3_field_buffer_release before the pass is shut down. NULL (logged)
 * on failure, with no GPU, or on a collecting pass. */
SDL_GPUBuffer *depth3_field_buffer_create(Depth3 *d, Uint32 count);

/* Releases a buffer of depth3_field_buffer_create (safe on NULL). */
void depth3_field_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer);

/* Fills the buffer's first 'count' floats from 'values', copied at once on a
 * command buffer of its own (frames submitted after it see them), the buffer
 * CYCLED (a frame still on the GPU keeps the old values). Each frame is fine:
 * a 256 x 256 grid is 256 KB. False (logged) on failure or with no GPU. */
bool depth3_field_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const float *values);

/* ---- Pure (the shaders' sums on the CPU, for the rules and the tests) ---------- */

/* The lift of 'value' (world units above f->level): height x L(value). */
float depth3_field_lift(const Depth3Field *f, float value);

/* The surface's world y over the world point (x, z), from 'values' (the
 * buffer's contents on the CPU: grid_cols x grid_rows): the four vertices
 * round it lifted and blended (bilinear), the grid's edge value beyond it. */
float depth3_field_height_at(const Depth3Field *f, const float *values, float x, float z);

/* THE CAUSTIC at the floor point under world (x, z), lit from straight above:
 * how bright the floor is there against flat water (1), by the lens law
 * above, through the real surface (lens_height, or the drawn lift; the
 * surface point sending light there found by one step back along the
 * slope, its second derivatives by differences one cell wide);
 * at most DEPTH3_FIELD_CAUSTIC_MAX. The water look's shader does the same
 * sum (engine_field3d.glsl). */
float depth3_field_caustic_at(const Depth3Field *f, const float *values, float x, float z);

/* THE SCREEN under a glass floor (water.screen > 0; A GLASS FLOOR OVER A
 * SCREEN above): the light on the screen at world (x, z), as a share of the
 * lamp's light on the water, absorption aside: 1 / (M^2 |det(1 + (kd / M) H)|)
 * where the light came through the water (the surface point found from the
 * lamp, then one step back along the slope; at most DEPTH3_FIELD_CAUSTIC_MAX
 * / M^2), 0 in the frame's shadow, the lamp's own light past it. With no
 * lamp (lamp_light black) the light falls straight down (M = 1). 'through'
 * (may be NULL) says whether it came through the water. The water look's
 * shader does the same sum (engine_field3d.glsl, field_screen_share). With
 * no screen it is the floor's, lit the same way. */
float depth3_field_screen_light(const Depth3Field *f, const float *values, float x, float z, bool *through);
