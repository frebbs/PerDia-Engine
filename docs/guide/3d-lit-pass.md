# The lit 3D pass and posed shapes

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game. The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md); [3D recipes](07-3d-recipes.md) is the projected kind's chapter and holds the 3D pieces both kinds share.

`render3d/depth3d.h` is a depth-buffered, lit 3D pass beside the 2D batch; `render3d/shape3d.h` builds solid things for it
from posed frames. The halls example is the worked example: `halls/game/world_draw.c` owns the pass, and
`halls/game/scene_draw.c` draws the rooms, the walkers and the things in them through it.

## What it is
The renderer (`render/renderer.h`) draws 2D triangles in the order given: a 3D scene through `painter3d.h` is sorted far
to near, which fails for rooms seen from inside. The lit pass has a DEPTH BUFFER, so order does not matter. Each frame it
records its own GPU passes on the frame's command buffer: a copy of the frame's vertices, a depth-only pass from the sun
(shadows in two cascades), and a render pass into an HDR picture (4x multisampling where the GPU has it), lit per pixel:
a sun, ambient light, light from the sky, any number of point and spot lights (clustered), fog thicker low down, surface PATTERNS drawn in the shader
(panels, grating, lava, rock, stripes, sand, hull plating, glass, the sky), optional greyscale DETAIL pictures projected
from the world position (no UVs), and screen-door see-through. That picture goes into the 2D batch over the whole game
area, so bloom and tone mapping apply and the HUD is drawn on top.

Optional: a game that never calls `depth3_init` pays nothing.

## How a game uses it
1. Keep ONE `Depth3` for the run (it owns GPU objects). Make it the first time a real frame asks for it, and release it
   in the game's `GAME_GPU_SHUTDOWN` hook (`game/game_info.h`).
2. Optionally load detail pictures once after `depth3_init` (`depth3_load_details`: a missing file is drawn flat).
3. Optionally give the game's LOOK (`Depth3Look`: the patterns' sizes and colours, the starry sky, the planet's rings,
   the clouds' height and drift, the veils' soft edge and near fade): start from `depth3_look_default`, change what is
   the game's, `depth3_set_look`. Cheap enough to give every frame when the values are tuned.
   The space sky (`DEPTH3_SKY_SPACE`) draws, by direction only, so it never moves with the eye: round stars about a pixel
   across at any resolution (three layers, few bright and many faint, coloured from blue-white to orange-red, denser
   along the galaxy; no twinkle), a galaxy band with clumps and dust lanes, clouds of nebula blending between two colours,
   the sun's disc with its glare (from the scene's `sun_dir` and sun colour) and the planet. A game changes it from the
   defaults, which look like Earth's night sky:
   `Depth3Look look; depth3_look_default(&look); look.sun_radius = 0.0031f; /* the sun as seen from Mars */
   look.nebula_amount = 0.3f; depth3_set_look(&d, &look);`. The fields: `stars`, `star_share`, `star_brightness`,
   `star_colour`; `galaxy`, `galaxy_axis`, `galaxy_core`, `galaxy_width`, `galaxy_dust`; `nebula`, `nebula2`,
   `nebula_amount` (0: no clouds); `sun_radius` (0: no disc), `sun_disc`, `sun_glare`. Their meanings and defaults are
   in the header's comments.
4. Each frame in `world_draw`: `depth3_begin`, then add triangles (`depth3_polygon`, `depth3_triangle`,
   `depth3_vertices` for a cached part, the shapes), then `depth3_end` with a `Depth3Scene` (the eye, the view, field
   of view, fog, sun, sky, lights, shadow and detail settings). Whatever is drawn after it in the 2D batch lies on top.
   The scene's `view` is a `Basis3` (right, up, forward: `render3d/orient3d.h`), so the camera may take any orientation,
   rolled too. A camera that only turns and nods uses `basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f)`; a flying craft that
   keeps a quaternion uses `quat_to_basis(q)`. `depth3_scene_default` looks north and level; a scene made with `memset`
   must set `view`, as a zeroed one looks nowhere.

```c
#include "render3d/depth3d.h"
#include "render3d/shape3d.h"

static Depth3 g_pass;         /* the game's, for the whole run */
static bool   g_pass_tried;

static Depth3 *pass_for(Renderer *r)
{
    SDL_GPUDevice *gpu = renderer_gpu(r);   /* NULL for a collecting renderer (tests) */
    if (gpu == NULL) return NULL;
    if (!g_pass_tried) {
        g_pass_tried = true;
        depth3_init(&g_pass, gpu);          /* false (logged) on a GPU without what it needs */
    }
    return &g_pass;
}

void draw_scene(Renderer *r, Vec3 eye, float yaw, float pitch, float time)
{
    Depth3 *d = pass_for(r);
    if (d == NULL || !depth3_begin(d, r)) return;
    const Paint crate = { { 0.6f, 0.45f, 0.3f, 1.0f }, 0.0f };
    const Frame3 f = frame3_yaw(vec3(0.0f, 0.5f, 4.0f), time);
    shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.5f, 0.5f, 0.5f), crate);
    Depth3Scene s;
    SDL_memset(&s, 0, sizeof s);
    s.eye = eye; s.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   /* zeroed scene: view must be set */
    s.fov_x = 1.6f; s.near = 0.05f; s.time = time;
    s.fog = (Color){ 0.1f, 0.1f, 0.15f, 1 }; s.fog_density = 0.02f;
    s.sun_dir = vec3(-0.5f, 0.6f, 0.3f); s.sun = (Color){ 1.0f, 0.9f, 0.8f, 1 };
    s.ambient = (Color){ 0.15f, 0.15f, 0.2f, 1 };
    s.shadow_map_size = 2048; s.shadow_range = 30.0f; s.shadow_far_range = 100.0f; s.shadow_depth = 100.0f;
    s.shadow_normal_bias = 0.05f; s.shadow_slope_bias = 2.0f; s.shadow_strength = 1.0f;
    depth3_end(d, r, &s);
}

void my_gpu_shutdown(struct SDL_GPUDevice *gpu)   /* #define GAME_GPU_SHUTDOWN my_gpu_shutdown */
{
    (void)gpu;
    depth3_shutdown(&g_pass);
}
```

## Meshes kept on the GPU (instancing)
The pass's own vertices are rebuilt and sent again every frame: right for what moves or changes, wasteful for a field of
rocks, a lander or a planet that look the same every frame. `render3d/depth3d_mesh.h` keeps a MESH on the GPU: made once
from an array of `Depth3Vertex` (`depth3_mesh_init`), then drawn each frame as INSTANCES (`depth3_mesh_draw` with a
`Depth3Instance`: a place, three axes whose lengths scale it, a tint and a glow, 64 bytes). `depth3_end` draws all the
copies of one mesh in one draw, in the main pass and the shadow pass; copies added after `depth3_end_casters` cast no
shadow. Normals follow any stretch (the inverse transpose). Patterns and detail pictures come from the world position,
so every copy of a rock shows its own patch of stone (unless the mesh is anchored: below).

Make a mesh from any drawing code by drawing it into a collecting pass round the origin (as halls' proving ground,
`halls/game/depth_demo.c`, does with `props3_rock`):
```c
static Depth3Mesh g_rock;   /* the game's, for the run */

static void make_rock(Depth3 *pass)
{
    static Depth3Vertex shape[4096];      /* static: too big for the stack */
    Depth3 collect;
    depth3_begin_collect(&collect, shape, 4096);
    (void)depth3_begin(&collect, NULL);
    const Props3View view = { 0 };
    const Props3Rock look = props3_rock_default();
    props3_rock(&collect, &view, vec3(0, 0, 0), &look, 11u);
    depth3_end(&collect, NULL, NULL);
    (void)depth3_mesh_init(&g_rock, pass, shape, collect.count);   /* copied: 'shape' may be reused */
}

/* each frame, between depth3_begin and depth3_end */
for (int i = 0; i < rock_count; i++) {
    const Depth3Instance at = depth3_instance(rocks[i].pos, rocks[i].yaw, rocks[i].size);
    depth3_mesh_draw(d, &g_rock, &at);
}
/* frame3_instance(&f) places a mesh by a Frame3 (render3d/shape3d.h): a lander, a planet */

depth3_mesh_release(&g_rock);   /* in the GPU shutdown hook, before depth3_shutdown */
```
At most `DEPTH3_MAX_INSTANCES` (32768) instances a frame (`instances_dropped` counts the rest). A mesh must stay alive until
the `depth3_end` of every frame it is drawn in. In a collecting pass (tests) a mesh draw writes its moved vertices into the
caller's array, so the drawing is counted and checked as before (`depth3_instance_vertex` is the shader's arithmetic).

**Geometry that changes now and then: a pool of refilled meshes.** `depth3_mesh_init_room(&m, pass, capacity)` makes a
mesh with room for `capacity` vertices and none in it (drawing it is refused until it is filled); `depth3_mesh_refill(&m,
pass, vertices, count)` replaces all its vertices with up to `capacity` new ones, copied, with no allocation: into its CPU
copy, and into its GPU buffer on a command buffer of its own submitted at once. The buffer is CYCLED, so a frame still on
the GPU keeps the old vertices. Make a pool of rooms at set-up and refill a slot when what it holds changes: the patches
of a planet refined round the eye, ground built as it comes into view. Refill a mesh before drawing it in a frame (a
copy already listed keeps the old culling sphere). Rooms of one layout (every patch of a planet is the same grid) can
share their triangles: make the vertex numbers once (`depth3_indices_init`, a `Depth3Indices`) and each room with
`depth3_mesh_init_room_indexed`; a refill then gives each vertex once, the GPU shades it once, and on a GPU pass such a
room keeps no CPU copy. Release the numbers after every mesh drawn through them. The MESH REFILL lab
(`labs/game/lab_mesh_refill.c`, `PERDIA_LAB=mesh_refill`) shows both: nine rippling grid patches refilled in turn, FIRE
switching the pool between shared indices and plain triangles, with what each costs on the screen.

**Patterns that ride with a mesh: anchoring.** By default a mesh's patterns (panels, grating, hull plating, stripes...)
and detail pictures are placed by the WORLD position, so a copy that moves or turns has its pattern swim across it, and
a world drawn relative to a moving eye (`depth3d.h`, "WORLDS LARGER THAN FLOATS") has every pattern slide as the eye
moves. Anchor the mesh, once, after it is made:
```c
(void)depth3_mesh_init(&g_hull, pass, shape, count);
depth3_mesh_set_anchored(&g_hull, true);   /* patterns placed in the mesh's own space */
```
Its patterns are then placed in the mesh's OWN space (the vertices as made, before any instance moves, turns or scales
it): they stay put on it wherever it is drawn, and every copy shows the same. It is a property of the mesh, not of a
copy (a mesh's copies share one draw); it costs one small uniform push per mesh, nothing per copy; a refill keeps it,
and `instances_anchored` counts the anchored copies of a frame (collecting passes too). Lighting, shadows, lamps, fog
and the clouds' shadow stay on the world position. Limits: an anchored pattern follows the copy's scale (a copy at scale
2 has panels twice as large); the hull's paint band is at the mesh's own height; lava, the glass's ripple and the sky
stay placed by the world and by time. The ANCHORED lab (`labs/game/lab_anchored.c`, `PERDIA_LAB=anchored`) shows one box
as two meshes, plain and anchored, drifting side by side.

**Shapes from a few numbers: lathes, sweeps and rows of windows** (`render3d/lathe3d.h`, engine 0.47). Hard-surface
shapes for a station, a tower or a tank, as triangles drawn into a `Depth3`. `lathe3_draw(d, points, count, closed,
segments, paint, pattern)` turns a PROFILE, a list of `Lathe3Point` (a distance from the axis and a height), round the
y axis: a domed core, a cone, a spire, or with `closed` a ring of any cross-section. Walk the profile with the solid
on the right (r to the right, y up) and the faces' normals point out of it; each step of the profile is a band with
its own normal, so a sharp edge stays sharp, and round the axis the normals are smooth. `sweep3_draw(d, path, half_w,
half_h, count, up, paint, pattern)` carries a rectangle of changing size along a path, capped at both ends: a beam, a
bridge, a curved pylon. `window3_row_draw(d, &row)` sets small glowing rectangles round a circle just off a lathed
surface (a `Window3Row`: the circle, the surface's lean, how many, the share lit by a hash of its seed, their glow).
Each returns its triangles. A lathe is two triangles a segment for each edge of the profile, so a fine circle on a
long profile reaches tens of thousands: draw the shape ONCE into a collecting pass (`depth3_begin_collect`), keep the
vertices as a retained mesh, and place it every frame by instances (above). Everything is built round the origin, y
up. The LATHE 3D lab (`labs/game/lab_lathe3d.c`, `PERDIA_LAB=lathe3d`) shows a tank, a dome with windows, a ring and a
pylon, each kept as a refilled mesh; FIRE changes the segments.

**A whole planet, finer where the eye is** (`render3d/planet3d.h`, engine 0.50). A sphere whose surface is the
game's own function: for a direction from the centre, the height above the radius, the colour and a glow
(`Planet3Surface` filling a `Planet3Sample`; it must be pure and continuous, since it runs on worker threads). The planet is a cube sphere,
each face the root of a quadtree of patches, every patch the same grid; a patch splits while one of its quads would
span more than `target` pixels from the eye and while it can be seen (in front of the horizon, inside a cone round
the view), and only when its four children are built, so the planet never has a hole and a place refines a level
at a time. Patches live in a fixed pool of refilled indexed meshes (`Planet3Desc.slots`, about 58 KB each on the
GPU) with skirts against cracks, and are placed relative to the eye in doubles. Building a patch is a job on the
game's own queue (`core/jobs.h`, `Planet3Desc.jobs`, borrowed and shared; NULL builds them inside
`planet3_update`): the planet starts no threads.
<!-- from: labs/game/lab_planet3d.c -->
```c
    if (!jobs_init(&g_jobs, workers, "lab_planet3d")) (void)jobs_init(&g_jobs, 0, "lab_planet3d");
    ...
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_planet3d_surface, .ctx = NULL,
        .slots = SLOTS, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
    };
    if (!planet3_init(&g_planet, d, &desc)) return;
    ...
    const Planet3Turn none = { dvec3(1, 0, 0), dvec3(0, 1, 0), dvec3(0, 0, 1) };   /* the planet unturned */
    const float tan_x = SDL_tanf(scene.fov_x * 0.5f), tan_y = tan_x * (1080.0f / 1920.0f);
    const Planet3View view = {
        .eye = eye,
        .forward = dvec3_from_vec3(scene.view.forward),
        .cone = SDL_atanf(SDL_sqrtf(tan_x * tan_x + tan_y * tan_y)) + 0.1f,   /* the view's corners, and a margin */
        .pixels = (float)GAME_WIDTH * 0.5f / tan_x,
        .target = TARGET_PX,
        .builds = BUILDS,
    };
    planet3_update(&g_planet, d, &view);
    depth3_end_casters(d);   /* the planet casts no shadow (the maps reach metres, the planet is kilometres) */
    planet3_draw(&g_planet, d, dvec3_scale(eye, -1.0), &none);
    depth3_end(d, r, &scene);
```
The `Planet3` and the `Jobs` are statics (the planet is about 450 KB, and its jobs hold its address). The scene is
drawn relative to the eye (`scene.eye` at the origin), `eye` is the camera from the planet's centre, and the planet
is released before the pass goes and before its queue is shut down (`planet3_release`, THEN `jobs_shutdown`).
The surface is the same on every machine. Which patches are on the GPU at a given frame is not (it depends on when
the workers finish), so the rules never read the planet's patches or `stats`: they call the surface function
themselves for the ground under a thing. With no queue, or a queue of 0 workers, everything is the same on every
run: tests and collecting passes use that. `planet3_settle` builds the first view whole before it is shown;
`planet3_eye_in_planet` and a `Planet3Turn` serve a planet turned in the world; `planet3_build_patch` builds one
patch with no `Depth3` and no GPU, which is how `perdia_gen` writes a planet to a file. The surface is usually
`core/noise3d.h` sampled at the direction times the radius. The PLANET 3D lab (`labs/game/lab_planet3d.c`,
`PERDIA_LAB=planet3d`) is a globe of that noise, FIRE changing the queue's workers; `view/view_planet.c` is a host's.

**A planet's air, from orbit to the street** (`render3d/depth3d_air.h`). `scene.air` is a shell of air round a
planet (its centre in the scene's world, its radius, an Earth-like air from `depth3_air_default`): the pass then
draws single scattering through it, the faces' share worked out at their vertices and the sky's at its pixels: the
thin bright limb against space, the day side hazed blue, sunlight reddened by a long way through the air near the
terminator, the sky turning black as the eye climbs. The ground's own sky and fog (`scene.sky`, `scene.fog`) are
what is seen below `blend_low` (2 km) and give way to the shell's look by `blend_high` (25 km), so a game keeps
the ground look it tuned; the fog's height is measured from the planet's surface. The pass fits itself to the
eye's height each frame: no sun shadows above `shadow_height` (3 km), the sky box beyond the planet. A planet's
night lights: a surface's `Planet3Sample.glow`, the desc's `glow` colour, and `depth3_material_night` on its
pattern, so they show only where the sun is down (any face can take the flag: windows lit at dusk).
<!-- from: labs/game/lab_planet_air.c -->
```c
    const Planet3Desc desc = {
        .radius = RADIUS, .relief = RELIEF, .surface = lab_planet_air_surface, .ctx = NULL, .slots = SLOTS,
        .pattern = depth3_material_night(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f)),   /* towns glow by night */
        .glow = CITY_LIGHT, .jobs = &g_jobs,
    };
    ...
    const double eye_y = (double)ground_below() + height;
    scene->eye = vec3(0.0f, (float)eye_y, 0.0f);
    ...
    depth3_air_default(&scene->air, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    ...
    const Planet3Turn turn = planet3_turn_below(LAT, LON);
    const DVec3 centre = dvec3(0.0, -RADIUS, 0.0);
    ...
    planet3_draw(&g_planet, d, centre, &turn);
```
The world is placed so the point under the eye is straight down with sea level at y = 0 there (`planet3_turn_below`):
the ground's sky, clouds and fog, which take y as up, are then right where the eye is. A game's ground look by day
and night stays its own: the PLANET AIR lab (`labs/game/lab_planet_air.c`, `PERDIA_LAB=planet_air`) darkens and
reddens its fog, zenith and sun by `depth3_air_sunlight` at the eye. FIRE there moves the sun: day, dusk, night.

## Exposure: how bright the picture is seen
A dark hall and a yard in the noon sun differ by ten stops or more (a stop is twice the light), and one exposure for the
whole program suits only one of them. `scene.lens` (`render3d/depth3d_lens.h`) sets the lit picture's own, as `scene.fog` and
the sun are set, every frame if a game likes. `(Depth3Lens){ .ev = 1.0f }` is a set exposure of one stop (the picture times 2);
it costs nothing. `depth3_lens_auto(tick)` meters the picture on the GPU and adapts over the game's fixed ticks, quickly
towards light and slowly towards dark, so a recorded run repeats; pass the count of ticks the game has run. Only the 3D picture
is exposed: a HUD or any other 2D drawn afterwards keeps its colours. The tone map stays the renderer's
(`renderer_set_look`). A zeroed lens changes nothing. Lab `EXPOSURE`.

**The glow.** `scene.lens.glow` says whose glow the 3D picture has. `DEPTH3_GLOW_RENDERER` (the default) is the renderer's, a
thresholded glow of the whole scene layer that sees the exposed picture. `DEPTH3_GLOW_NONE` gives the 3D picture none.
`DEPTH3_GLOW_LENS` is the lens's own, of the 3D picture alone: there is no threshold; every pixel gives `glow_share` (0 to 1) of
its light to the pixels round it, spread over six half-size levels by `glow_spread` (0 to 0.95: how much goes out to the wider
halos), and keeps the rest, so light is moved and never made. `depth3_lens_glow(lens)` sets it at the defaults
(`DEPTH3_LENS_GLOW_SHARE` 0.08, `DEPTH3_LENS_GLOW_SPREAD` 0.75). A 13-tap filter and a weighting against fireflies on the first
step keep a spark or a thin glowing sign from flashing as it moves, at the price of a little of a lone spark's light.
With NONE and LENS the renderer's glow leaves the 3D picture out by the scene layer's alpha (the picture is handed over as
`RENDER_KIND_OWN_GLOW`, which writes 0 there): opaque 2D drawn over it keeps its renderer glow, additive 2D (an alpha of 0) over
it gets none, and translucent 2D glows by its coverage. The chain costs 5.5 MB of GPU memory at 1080p and 22 MB at 4K, made on
the first frame that asks; a game that keeps the renderer's glow pays nothing. In the lab, UP (W) steps the glows.

## The sky
The pass draws its own sky: `depth3_scene_default` sets `sky_box` (10,000 km) and `depth3_end` draws a box that far
round the eye with the sky pattern (`scene.sky`: `DEPTH3_SKY_SPACE`, `DEPTH3_SKY_ATMOSPHERE`) AFTER the streamed
vertices, the meshes and the ground, before the water. The depth test then leaves out every pixel something already
covers, so the sky's shader (stars, the galaxy, nebulae: the most per-pixel work in the pass) runs only where the sky
shows. Keep `sky_box` farther than anything drawn: it hides what lies beyond it. `sky_box = 0` turns it off; faces a
game draws with `DEPTH3_PATTERN_SKY` are then the sky (drawn first, so every pixel of them is shaded).

## The sky by the hour
A game with a time of day sets the scene's light, sky and moon from the hour instead of by hand. `systems/dayclock.h` holds
the day and the tick (see "Time of day and spawning" in [the world toolset](3d-world-toolset.md)); `systems/daylight.h`
turns an hour into a `DayLight` (the sun's direction and light, the sky's zenith and horizon colours, the ambient light and
the light from above, a moon with its phase, an exposure hint and `daylight`, 0 to 1); `systems/daylight3d.h` writes it:

```c
DayLight light;
day_light(&keys, &arc, &clock, alpha, &light);     /* keys: day_keys_default; arc: day_arc_default */
day3_apply(&light, &scene, DAY3_LIGHT | DAY3_SKY | DAY3_MOON | DAY3_EXPOSURE);
```

`day3_apply` changes only the parts named, and only what they own: the sun and ambient light, the zenith and fog colour, the
planet used as the moon, and the lens's `ev` when the lens is MANUAL. Fog density, clouds, shadows, lamps, glow and an automatic
exposure stay as the game set them. Colours are keyed by the sun's height, so latitude and season move the dawn by
themselves; the moon lights only the ambient light and casts no shadows. The ground sky draws no stars yet. Lab: DAY.

## Many lights: points and spots, clustered
`render3d/depth3d_lights.h`: the scene's own lights (`Depth3Scene.lights`, up to 16) and any added with
`depth3_add_light` (up to `DEPTH3_MAX_FRAME_LIGHTS`, 4096, a frame) are shaded the same way. A `Depth3Lamp` is a point
light, or a SPOT with an axis and two half-angles (`depth3_spot`): full inside the inner one, gone at the outer one.
Each frame `depth3_end` drops the lights out of view or faded out, keeps at most `DEPTH3_MAX_SHADED_LIGHTS` (1024) of
the rest (the brightest and nearest), and lists for each box of the view (16 x 9 tiles x 24 slices of distance, thin
near the eye) the lights that can reach it, conservatively: a box a light reaches is never left out. The lists go to the
GPU in two storage buffers and each pixel loops over its own box's list only, so the cost follows how many lights
really reach a pixel. `light_fade_distance` (the scene's, or a lamp's own `fade_distance`) fades lights out with
distance from the eye, and sets how deep the slices reach. A lamp casts no shadow unless it asks (next section). The binning is pure arithmetic
(`depth3_light_grid`, `depth3_lamp_cells`, `depth3_lamp_pick`), tested headless.

A mesh copy may have a LOOK of its own (`depth3_mesh_draw_look`, `Depth3InstanceLook`): a glow colour (a lamp's bulb in
its light's colour, a lit window, a hit flash; it keeps casting its shadow) and a see-through joined with its faces'
own (a ghost fading out). All zero is `depth3_mesh_draw`.

## Shadows from lamps
`render3d/depth3d_lamp_shadow.h`: a `Depth3Lamp` with `shadow = true` (or every scene light, with
`Depth3Scene.lamp_shadows.scene_lights`) casts. The engine sees the scene again from the lamp, keeping only depth, and a
pixel the lamp lights asks whether something is nearer to the lamp on its line to it. A spot draws one face, a point lamp six
(a cube round it, a guard band of 4 texels so the faces meet with no seam), each a square tile of one depth atlas: 4096
texels a side (64 MiB, `Depth3LampShadows.atlas` 512 to 8192), cut into 8 tiles of 1024, 24 of 512 and 32 of 256 texels.

The budget follows from the frame, not from a number to tune. The lamps that ask and that the light pick kept are served in
order of importance (brightness, size, nearness to the eye), each at the tile size its place on the screen asks for or the
next smaller with room; the first lamp without room and every lamp after it light without a shadow, and a lamp near that
edge fades its shadow out, so none pops in or out and a recorded run draws the same picture again. `max_lamps` lowers the
count (default 16, at most 32). Tiles are kept from frame to frame and drawn again only when the lamp, or a caster inside its
reach, changed (a key of the lamp's place, axis, reach, cone and tile size, and an order-independent sum of what casts), so a
room that stands still draws none; skinned copies, bending models and what a compute shader writes redraw the tiles they
reach every frame. Call `depth3_lamp_shadows_reset` after changing a model's vertices in place. Everything the sun's shadow
pass draws casts here too, except terrain, which receives and does not cast; blended quads, particles, water, height fields
and volumes get no lamp shadows. Edges are soft, about 3 texels (`softness`, `normal_bias`). `depth3_lamp_shadow_stats` gives
the tiles drawn and kept and the lamps refused. A game whose lamps never cast pays no atlas and no pass. Lab `LAMP SHADOWS`
(`PERDIA_LAB=lamp_shadows`; FIRE stills everything, ALT turns the shadows off and on); the cache is read by `ctest -R
depth3d_lamp_shadow`.

## Decals: marks on any lit surface
`render3d/depth3d_decals.h`. A decal is a box in the world (place, normal, turn, width, height, depth) that the lit shaders read:
where a pixel's world point lies inside the box, the mark changes the surface's colour, shine and glow before lighting, so it is
lit, shadowed and fogged as the surface is. Faces, mesh copies, the ground, skinned copies and the still, bending and morphing
models take marks; blended quads, particles, water, height fields, volumes and the sky do not. A mark stays in the world when a
model moves or bends away from it.

Once a frame the game calls `depth3_decals_clock(d, tick, alpha)`; each mark is given with `depth3_decal(d, &decal, tick)` (while it
is recent: it is made once, at its tick) or with the ready-made `depth3_decal_blood`, `_scorch`, `_bullet` and
`depth3_decal_preset`. A mark is **a picture and never game state**, as the particles are: it lives and fades by the game's tick
and a World never reads it back, so a replay shows the same marks. Looks are worked out in the shader from a profile and a seed
(SPLAT, POOL, SCORCH, HOLE, CRACKS, RING, GLYPH, SQUARE), laid OVER the surface's colour or MULTIPLYING it, with an optional
shine, gloss and glow, fading by angle, depth and life and growing over `grow` seconds. A textured surface's own colour picture
may tint a mark (faces only); the engine ships no pictures.

The pool is a ring of 4096 (`depth3_decals_limit` for a smaller one), where the oldest is replaced; up to 1024 are shown a frame
(the youngest in view) and at most 32 reach a box of the view; overlaps blend oldest first. Marks are binned with the lamps' boxes
and ride in the lamps' two storage buffers (the Scene's spare slots `ambient.a`, `sky_up.a` and `sun_dir.w` carry their count and
offsets), so a game's own shader that includes `engine_lit3d.glsl` must leave those three alone. A game that gives no decal pays
no memory and no CPU work and one uniform test a lit pixel. `depth3_decals_stats` gives the alive, shown, replaced and
box-full counts. Lab `DECALS` (`PERDIA_LAB=decals`); the sums are read by `ctest -R depth3d_decals`.

## Irradiance probes: light that bounces, baked
`render3d/probe3d.h` and `probe3d_gpu.h` bake (a generator beside the lit pass: a pure function of a level's brushes, lamps, sun and
sky); `render3d/depth3d_probes.h` binds the bake to the lit pass, and `systems/lamps3d_probes.h` feeds it the lamps. A probe holds
only what the lit pass does not add itself: the sky's light with what hides it, glowing faces, and lamp and sun light after at
least one bounce, never direct light (it would be counted twice). It is first-order spherical harmonics, 48 bytes a probe a layer:
light for a normal `n` is `max(a + b.n, 0)` for each colour. Probes inside a solid are invalid, and six free distances a probe
keep a corner from counting through a wall. `probe3_bake` (job queue, the reference: 96 rays and 3 bounces by default) and
`probe3_bake_gpu` (held to it within 2 %) make a `Probe3Block`; one layer for each switching source (sky, sun, steady lamps, and up
to 13 numbered lamp groups), mixed by weights with nothing traced again. `probe3_save` and `probe3_load` cache the block in a file
found stale by a hash of what the bake read; the same bytes come on every run and every IEEE 754 machine. Terrain and models do
not block or reflect in the bake, and every ray meets every brush, so a level of thousands of brushes wants a tree first. Labs
`PROBES` (the bake) and `PROBE LIGHT` (the lit pass reading it), `ctest -R probe3d`.

How the read works. Where a grid of the bake holds a pixel, the pixel's light is the probes' in place of the ambient and sky
terms: eight probes round the point are blended by their free distances and the normal (`pr3_lit`, in
`assets/shaders/engine_probe3d.glsl`; `probe3_lit_at` is the same on the CPU), and the sun and the lamps are added as before.
Inside a grid's box the read is exactly the bake's; in a band one grid spacing wide outside it, it gives way to the next
coarser grid and then to today's ambient, so a grid's edge shows no seam. A pixel a grid holds but no corner counts for (behind
a wall) is black, not ambient, so light does not shine through. Ambient occlusion still multiplies the picture after. The
shaders that read are every one with an ambient term: brush faces, surfaces, meshes, skinned copies, the ground, textured
models, blended quads and particles. Water, a planet's sea, volumes and height fields keep today's ambient on purpose. A mirror
or a metal reads the probes along the reflected ray in place of the sky where a grid holds the pixel, so it shows the room's
light as a soft, diffuse reflection.

How a game uses it. Once, after the bake (or `probe3_load`): `depth3_probes_bind(d, &block, &level)`; the pass keeps its own
GPU copy, so the block may be freed after. Each frame, between `depth3_begin` and `depth3_end`, with lamps in a `Lamps3` pool:
`lamps3_probes_feed(&lamps, &map, d, alpha)`, where `map` was made once by `lamps3_probe_layers(&lamps, &level, &map)` and the
bake's lamps came from `lamps3_probe_lamps`. The map gives a lamp with a pattern, or a name, a layer of its own, an unnamed group
one together, and steady lamps the static layer; a lamp that switches or flickers takes its bounced light with it, mixed on the
GPU only in a frame where a weight changed. The sky's and the sun's layers follow the scene's colours (a sun that moves needs a
new bake). Without a pool, `depth3_probes_set_weight` sets a layer's weight by hand, `depth3_probes_set_strength` is the
artist's dial (0 is a dark level, not "off"; `depth3_probes_unbind` is off), and `depth3_probes_stats` says what is bound. A game
that binds nothing reads no probes and keeps its ambient. Left out: a bake split into chunks
and asynchronous before a level ten times larger, second-order harmonics or a sharper visibility if a door's edge leaks, and
terrain and models as occluders.

## Textured surfaces: walls, floors and ceilings from pictures
`render3d/depth3d_surface.h`: a face drawn by `depth3_polygon` (or built as `Depth3Vertex`, a retained mesh, the
ground) may name a SURFACE: a material made of pictures, as a textured model's. Its colour, its relief (a normal
picture: mortar lines and dents catch the light), how much each texel shines and where it glows are read per pixel
and lit by everything the pass has: the sun and its shadows, every lamp with its highlight, the fog, the sky's
reflection. Up to `DEPTH3_MAX_SURFACES` (32) are loaded at once, each a layer of two array textures, so faces of every
surface stay in the one draw the frame's polygons already are.
```c
#include "render3d/depth3d_surface.h"

Depth3SurfaceSource src[2];
depth3_surface_sources_default(src, 2);
src[0].colour = "assets/surfaces/brick_colour.png";    /* surface 1, from files (PNG, beside the program) */
src[0].relief = "assets/surfaces/brick_relief.png";    /* a normal map; relief_green_up for the OpenGL kind */
src[0].shine  = "assets/surfaces/brick_rough.png";     /* grey: white shines ... */
src[0].shine_is_roughness = true;                       /* ... or a roughness map, turned over */
src[0].look.tile = 1.5f;                                /* metres one repeat covers */
src[1].pixels = &baked;                                 /* surface 2, from memory: a Depth3MaterialPixels */
(void)depth3_load_surfaces(&g_depth, src, 2, 1024);     /* once after depth3_init, or at a level's start */

/* each frame, between depth3_begin and depth3_end: */
depth3_set_surface(&g_depth, 1);                        /* polygons from now on */
depth3_polygon(&g_depth, wall, 4, normal, white, 0.0f, DEPTH3_PATTERN_PANELS);
depth3_set_surface(&g_depth, 0);
```
There are NO texture coordinates to author. The shader reads the pictures by the face's place in the WORLD: a wall
facing east or west by (z, y), one facing north or south by (x, y), a floor or a ceiling by (x, z), in metres over the
surface's `tile`; u runs to the right as the face is seen and a picture stands upright on a wall
(`depth3_surface_uv` is the same arithmetic in C). Two brushes side by side continue each other's bricks, whatever
their sizes. A slanted face blends the readings it lies between, and the relief is turned with each reading
(`depth3_surface_frame`, `depth3_surface_relief`), so it is lit from the right side on every face. A door or a lift
that MOVES would have its picture slide across it: build it as an anchored mesh (`depth3_mesh_set_anchored`) and the
surface rides with it. Vertices a game builds itself take the surface in their material code:
`depth3_material_surface(code, surface)`.

The pictures: a colour picture and a surface picture as `Depth3MaterialPixels` (so one set serves a model or a
surface), or up to four PNG files packed into those two when loaded (colour, relief, shine, glow), all made to repeat
with no seam and scaled to one size for the set (a power of two up to 2048; 11 MB a surface at 1024 with its
mipmaps). A relief, shine or glow file that is missing is logged and left flat; a surface whose colour is missing is
logged and not loaded: its faces are then drawn with their own colour and pattern, as before surfaces.

Loading is the slow part (sixteen surfaces of 1024 texels from files: about 0.8 s in a Release build, 3 s in a Debug
one), so it runs on worker threads, one job a surface (`core/jobs.h`). `depth3_load_surfaces` waits for them;
`depth3_load_surfaces_begin` (same arguments) does NOT: it returns at once, the faces keep their colour and pattern
(or the surfaces loaded before) for the frames the pictures take, and the first `depth3_begin` that finds them all
ready sends them to the GPU. `depth3_surfaces_loading` says whether a load is still on its way (for a snapshot or a
loading screen to wait on). Anything that reads `depth3_surface_loaded` to choose a colour or a skin must ask it each
frame, not once at a level's start. A surfaced
face keeps its vertex colour (a tint: white is the picture as painted), its emissive, its see-through and a detail
picture over it; the surface replaces the pattern and the shine of `depth3_set_shine` (`Depth3SurfaceLook` says how
it shines: `shine`, `gloss`, with `relief`, `glow` and `tile`; `depth3_surface_set_look` changes it at any time). The
cost is two texture reads a pixel of a face square to an axis; no pass is added. The SURFACE lab
(`labs/game/lab_surface.c`, `PERDIA_LAB=surface`) is a room of four baked surfaces under a moving lamp.

## A model's material from glTF
`render3d/depth3d_model.h`, `assets/shaders/engine_pbr3d.glsl`. A textured model is drawn with glTF's metallic-roughness
material. A `Depth3Material` holds numbers (`base[4]`, `metallic`, `roughness`, `relief`, `occlusion`, `glow[3]`, `alpha`,
`cutoff`, `double_sided`, `wrap_u`, `wrap_v`; the game sets them after `depth3_material_init`, at any time outside `depth3_end`)
and up to three pictures given as `Depth3ModelPictures`, all of one size: **colour** (rgb the base colour, a the coverage), **finish**
(r, g the normal's lean, b roughness, a metalness) and **light** (rgb glow, a occlusion). A picture not given is a
stand-in of the pass's own, so a colour-only material is matt (roughness 1) and costs one texture. A model's vertices may carry
a colour (`Depth3ModelVertex.colour`; all zero is none) and a tangent (`depth3_model_tangents` computes them, angle-weighted,
when a file has none).
```c
const Depth3ModelPictures px = { .size = 256, .colour = colour, .finish = finish, .light = NULL };
if (depth3_material_init(&mat, d, &px)) {
    mat.roughness = 0.6f;          /* times the finish picture's b */
    mat.alpha     = DEPTH3_ALPHA_MASK;   /* a leaf: pixels below mat.cutoff are left out, in the shadows too */
}
```
Each light (the sun, every lamp that reaches the pixel) adds a GGX highlight with Smith visibility and Schlick Fresnel (F0 from
0.04 to the base colour by metalness) and a matt layer that is the base colour less the share that was mirrored, with energy
kept (it never returns more than fell). **The environment is an approximation:** the matt layer takes the ambient and sky light
as every face of the pass does, and the mirror layer the sky's cube map (blurred by roughness) or, where the scene has none,
the sky's own colours with a dim ground. A metal mirrors the sky only, never the world, and has no multiple-scattering term, so
a rough metal is dark (a white one head on returns 31 % at roughness 1). Colour and glow pictures are not sRGB-decoded, as
nothing else in the pass is. MASK cuts pixels (shadows too); BLEND is the pass's screen door, so a glass pane shows a halftone
close up and a dot grid in its shadow. A decal on a model changes its base colour, roughness and glow, and keeps its metalness.
`depth3_gltf_pictures` packs a glTF material's five pictures into the three. The lab `PBR` (`PERDIA_LAB=pbr`) draws the
materials sample (`labs/models/materials.glb`); the sums are read by `ctest -R pbr3d`.

## Ground kept on the GPU (a height field drawn in rings)
`render3d/depth3d_terrain.h`: a `Depth3Terrain` is a square HEIGHT FIELD (N x N texels, a power of two, `metres_per_texel`
apart, wrapping) kept on the GPU, with an optional albedo texture of the same layout. The game fills a float array ONCE
from its own height function (`depth3_terrain_upload`; later a rectangle again when the ground changes, a crater say),
and each frame `depth3_terrain_draw` draws it round the eye as nested RINGS of one fixed grid (each ring 128 x 128 cells,
each twice as wide as the one inside), placed and shaded by the vertex shader from the texture: the CPU does nothing per
vertex. Rings morph into the coarser ring round them over their outer cells, so there are no cracks and no popping;
coarse rings read blurred levels of the field. The look (`Depth3TerrainLook`) picks a flat and a steep material by the
slope, per pixel, with a dithered band between; a tint (times the albedo); the number of rings; and an optional curve,
the ground dropping by distance² / (2 x radius) to a near horizon. Lighting, fog and sun shadows are the pass's own.
```c
static Depth3Terrain g_ground;

static void make_ground(Depth3 *pass)
{
    static float heights[1024 * 1024];   /* 4 MB: static, filled once */
    for (int z = 0; z < 1024; z++) {
        for (int x = 0; x < 1024; x++) heights[z * 1024 + x] = my_height((float)x * 0.5f, (float)z * 0.5f);
    }
    if (depth3_terrain_init(&g_ground, pass, 1024, 0.5f)) (void)depth3_terrain_upload(&g_ground, heights, 0, 0, 1024, 1024);
}

/* each frame, before depth3_end_casters (the ground casts shadows) */
Depth3TerrainLook look;
depth3_terrain_look_default(&look);
look.flat_material = depth3_material_code(DEPTH3_PATTERN_SAND, 1, 1.0f);   /* with detail picture 1 */
look.steep_material = (float)DEPTH3_PATTERN_ROCK;
look.steep_below = 0.85f;              /* steeper than about 32 degrees: rock */
look.curve_radius = 1200.0f;           /* 0: flat */
depth3_terrain_draw(d, &g_ground, &look);

depth3_terrain_release(&g_ground);     /* in the GPU shutdown hook, before depth3_shutdown */
```
The texture is a SAMPLED COPY: detail finer than a texel is not drawn, and between texels the ground is flat triangles.
Keep the game's own height function for its rules (standing, collisions); the two agree at the texels. With a curve, drop
whatever stands on the ground by `depth3_terrain_drop(&look, eye, pos)` as well. In tests the CPU side is checked
through `depth3_terrain_rings` and `depth3_terrain_vertex` (the vertex shader's arithmetic); a collecting pass only counts
a terrain draw.

Measured on the development machine (Ryzen 9 9950X, RX 7900 XT; Release, 3840 x 2160, `PERDIA_BENCH=1`), halls' proving
ground (`PERDIA_HALLS_DEPTH_DEMO`, `halls/game/depth_demo.c`): ground of 128 x 128 one-metre cells round the eye and 700
rocks, about 200,000 vertices. Built on the CPU every frame (`stream`): 6.35 ms of draw (CPU) a frame, 6.39 ms a frame
(156 fps). Kept on the GPU (`gpu`, the ground in 6 rings reaching 4 km, the rocks four meshes): 0.07 ms of draw, 1.67 ms
a frame (597 fps; 0.54 ms at RENDER 1080P); with one ring, the same triangles as the CPU ground: 1.57 ms a frame.

**Culling** (`render3d/depth3d_cull.h`) is on by itself: `depth3_end` leaves each mesh copy and each block of the ground
(8 x 8 blocks a ring) out of the main pass when it is outside the camera's view, and out of a shadow map when it is
outside that map or its shadow cannot fall on anything in view (a house behind you with the sun ahead). It never leaves
out something visible: near a corner of the view a copy may be drawn needlessly, never the other way. A copy can also be
given a reach, `depth3_mesh_draw_reach(d, &mesh, &at, &(Depth3Reach){ .max_distance = 300.0f, .min_pixels = 1.0f })`,
and a game picks a simpler mesh far off with `depth3_instance_bounds` and `depth3_projected_radius` (pixels of the game
picture). `depth3_set_culling(d, false)` draws everything, to compare; the benchmark's `culling` line counts what was
kept, and `PERDIA_BENCH_PARTS=1` says what culling saves (chapter 8).

## Water: a sea round the eye, its waves shared with the rules
`render3d/depth3d_water.h`: a `Depth3Water` is a plain value (no GPU objects: the pass keeps them) holding a sea's LEVEL,
up to eight WAVES and its look. Each `Depth3Wave` is a Gerstner (trochoidal) wave: a way (a yaw), a length, an amplitude, a
speed (0: deep water's own) and a steepness (0 a rounded sine .. 1 sharp crests; the surface never folds).
`depth3_water_sea(&w, storm, wind)` fills a natural set from a calm-to-storm amount. Each frame `depth3_water_draw(d, &w,
time)` draws it round the eye as nested rings of the ground's fixed grid (`depth3_terrain_rings`, 10 rings of 0.5 m cells
by default, about 16 km), each vertex placed by the waves in the vertex shader, the rings morphing into each other at their
edges as the ground's do; it is drawn last in the main pass, BLENDED, and never in the shadow pass (it casts no shadow,
receives the sun's). Like the ground, each ring is drawn block by block (8 x 8 blocks): a block whose box (the waves'
reach round it, `depth3_water_block_box`) is out of the camera's view is left out, so looking at the sky or inland costs
almost nothing.

The RULES read the same waves: `depth3_water_height_at(&w, x, z, time)` and `depth3_water_normal_at` are the surface
over a point (the Gerstner inverse, by Newton's method), so a ship bobs and tilts on the waves the player sees, and a
splash lands on them. Near the eye they agree to a fraction of a millimetre (`tests/test_water3d.c`). Far away the drawing
leaves out the waves too short for its cells (a wave is whole within about five of its lengths, if it is at least six of
ring 0's cells long), so a far ship is drawn on `depth3_water_height_seen(&w, eye, x, z, time)`, the surface as drawn.
Phases are worked out in double on the CPU and wrapped, so the sea is as smooth after days of play and kilometres out.

The look: `deep` and `shallow` colours, a FRESNEL mix with the sky mirrored (the scene's zenith and fog colours and the
sun's glow), the sun's glitter (`gloss`), the many lights (`depth3_add_light` and the scene's: the main pass's own
clustered lists) on the water and their long reflections, foam on pinched crests (more in a storm: `storm`),
and with a SHORE (`w.shore = &terrain`, a `Depth3Terrain`) foam in the last `shore_foam` metres and the ground seen
through the shallows (`clarity` metres for most of it to fade), the depth read from the terrain's height field in the
pixel shader. The normal is worked out per pixel from the same waves, each faded by the pixel's size, the lost slope
widening the glitter: far water is a soft mirror, never a shimmer, at any resolution. Fog applies as everywhere. RIPPLES
(`depth3_water_ripple(&w, x, z, time, strength)`, up to 16, each 4 s) add spreading rings and a foam patch: a cannon ball's
splash, a ship's wake (drawn only: the rules' height has none). A `curve_radius` drops the water as the ground's curve does.
```c
static Depth3Water g_sea;   /* the game's state: a value it may copy, save, change each tick */

depth3_water_default(&g_sea);
g_sea.level = 0.0f;
depth3_water_sea(&g_sea, 0.6f, wind_yaw);   /* rough */
g_sea.shore = &g_ground;                     /* optional: foam and clear shallows over this ground */
(void)depth3_water_init(pass);               /* once; depth3_shutdown releases it */

/* each frame, after the ground (between depth3_begin and depth3_end) */
depth3_water_draw(d, &g_sea, seconds);

/* the rules: a ship floats */
ship.pos.y = depth3_water_height_at(&g_sea, ship.pos.x, ship.pos.z, seconds) - ship.draught;
ship.up = depth3_water_normal_at(&g_sea, ship.pos.x, ship.pos.z, seconds);
```
At most `DEPTH3_MAX_WATERS` (2) a frame; a collecting pass only counts them (`d->water_count`). In tests,
`depth3_water_rings` and `depth3_water_vertex` are the vertex shader's arithmetic. Limits (no reflections of things,
no refraction, the view from under the water): TECH_DEBT TD-030.

## The shapes
A `Frame3` is a point, three axes and a scale. A body is a tree of frames: a limb's frame is its parent's moved to the
joint (`frame3_move`) and turned (`frame3_turn`). `shape_box_in`, `shape_taper_in`, `shape_prism_in` and
`shape_spike_in` place a solid in a frame, each face with its outward normal; `shape_quad_facing` and `shape_streak`
face the eye (sparks, tracers); `shape_veil` is a soft see-through disc (smoke, dust, a fireball) that thins to nothing
at its rim and near the eye, by the look's `veil_` values, and casts no shadow. `Paint` is a colour and a glow (the glow
is added unlit and may exceed 1, so it blooms).

## Blended things: smoke, fire, beams, glass
The pass's own see-through is a dither (`depth3_set_see_through`, `shape_veil`): it needs no sorting and still casts a
shadow, but anything large and soft shows it as a halftone. Such things are BLENDED quads (`render3d/depth3d_blend.h`),
drawn after everything opaque and the water in a second render pass: depth-tested, never depth-written, sorted far to
near by each quad's centre, fogged, and faded out where they come within their `soft` metres of a solid. An ALPHA quad
(smoke, dust, glass) is lit by the sun through its shadow map, the ambient light and, if asked
(`depth3_blend_set_lamps`), the lamps; an ADDED quad (fire, beams, flashes) is unlit light that feeds the bloom. What a
quad looks like is a profile the shader works out, no picture needed:

```c
depth3_blend_set_soft(d, 0.5f);                                            /* fade within half a metre of a solid */
depth3_blend_puff(d, at, 0.6f, (Color){ 0.3f, 0.3f, 0.32f, 0.5f }, seed);  /* smoke: alpha, a is its opacity */
depth3_blend_flame(d, base, 0.25f, 0.9f, (Color){ 1.4f, 0.4f, 0.06f, 0.6f }, seed);
depth3_blend_beam(d, lamp, floor_point, 0.05f, 0.7f, (Color){ 1.0f, 0.9f, 0.7f, 0.3f }, 0.6f);
depth3_blend_flash(d, muzzle, 0.3f, (Color){ 8.0f, 5.5f, 2.0f, 1.0f }, shot);
depth3_blend_pane(d, centre, half_u, half_v, (Color){ 0.5f, 0.78f, 0.84f, 0.22f });   /* glass */
```

`depth3_blend_glow` (a spark, a halo), `depth3_blend_ring` (a shock wave) and `depth3_blend_quad` (every field by name)
complete the set; after `depth3_set_blend(d, DEPTH3_BLEND_ALPHA)` or `_ADD` the existing `shape_veil` and `shape_streak`
are blended quads too. A frame with no quad pays nothing; a frame with any pays one more resolve of the picture, the
kept multisampled targets and one triangle over the screen, then each quad's pixels. The BLEND lab shows all of it, with
the dither to compare.

Showers of things (sparks that bounce, a column of smoke) are too many to place from the CPU: `render3d/depth3d_particles.h`
simulates them in a compute shader, hits them against the frame's depth, and draws them as these same quads. The game
gives a clock and emitters only (`depth3_particles_clock`, `_burst`, `_stream`, or `_smoke`, `_sparks`, `_dust`,
`_blood`, `_muzzle`); a burst carries its tick and is made once. The PARTICLES lab shows them.

## Pictures for a pass of your own
`render/texture_array.h`: `texture_array_load` reads picture files into the layers of ONE array texture, with every
mipmap made on the CPU (an array of pictures need not be a render target), a flat layer where a file is missing, never an
error. A prepare function per layer may turn a picture into what a shader wants (the detail pictures take their grey,
even it out and store its slopes). `texture_array_flat` makes a 1 x 1 stand-in a shader can always bind.

## A GPU pass of your own
The lit pass reaches the renderer only through four functions any game's own pass may use: `renderer_gpu` (the device),
`renderer_frame_commands` (the frame's command buffer, between begin and end frame; NULL otherwise and in tests),
`renderer_scene_width` (how wide to make a picture that covers the scene) and `renderer_is_collecting`.

## Shaders
The pass's shaders are the engine's: `assets/shaders/engine_depth3d.*` and `engine_shadow3d.*` (with `_mesh` and `_terrain` vertex
shaders for retained meshes and the ground, and `engine_terrain3d.glsl`, the ground's arithmetic both include; `engine_depth3d_water.*`
and `engine_water3d.glsl` for water), copied beside every game.
A game's own shaders (`PERDIA_GAME_SHADERS`) may not be named `engine_...`.

## Tests
`depth3_begin_collect` makes a pass with no GPU that writes into the caller's array: a game's drawing can be checked
headless (counts, normals, materials, see-through). The camera, projection and shadow maths are pure functions
(`depth3_view_projection`, `depth3_project`, `depth3_shadow_matrix`). The engine's own checks
are `tests/test_depth3d.c`.

## Debug speed
A Debug build compiles the pass, its shapes and the array loader at -O2 (`PERDIA_ENGINE_FAST_DEBUG`, on by default) with the
sanitizers still on: at -O0 a 3D game plays at a fraction of its speed. `-DPERDIA_ENGINE_FAST_DEBUG=OFF` to step through them.
