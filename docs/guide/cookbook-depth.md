# Cookbook: a 3D depth game

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). A **depth** game is drawn by the
engine's lit, depth-buffered pass (`render3d/depth3d.h`): solid shapes with a sun, shadows, point lights and fog, usually
seen in first person and walked through on foot. Its levels are made of brushes (convex solids), its player moves by
Quake's rules (`physics/pmove3d.h`), and the world toolset gives it ready-made trees, rocks, crates, barrels, doors, pickups
and walking monsters. A new depth game begins from the blank starter ([`starter/`](../../starter/), made by `tools/new_game.py`) and borrows from the example to read, `halls/` (PerDia Halls), which is nearly all world toolset. Every snippet below is copied from
`halls/` and checked against it by `tools/check_docs.py`. The details are in the chapters: [the world
engine](3d-world-toolset.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md) and [walkers and
their way](3d-walkers-nav.md). The other cookbook: [every
game](cookbook-shared.md).

## I want ... (the table)
| I want | Header | Functions and types | Where a game does it |
|---|---|---|---|
| a lit 3D scene with depth | `render3d/depth3d.h` | `depth3_init`, `depth3_begin`, `depth3_end_casters`, `depth3_end`, `Depth3Scene`, `depth3_shutdown` | `halls/game/world_draw.c` |
| the sun, fog, sky and shadows | `render3d/depth3d.h` | `depth3_scene_default`, `Depth3Scene` fields, `DEPTH3_SKY_ATMOSPHERE`, `sky_box` | `halls/game/world_draw.c` |
| point lights (up to 16) | `render3d/depth3d.h` | `Depth3Light`, `DEPTH3_MAX_LIGHTS` | `halls/game/world_draw.c` |
| many point lights, spot lights (a torch, headlights) | `render3d/depth3d_lights.h` | `depth3_add_light`, `depth3_spot`, `Depth3Lamp` | `halls/game/lights_demo.c` |
| a mesh copy glowing in its own colour, or see-through | `render3d/depth3d_mesh.h` | `depth3_mesh_draw_look`, `Depth3InstanceLook` | `halls/game/lights_demo.c` |
| a thing whose detail is in pictures (colour, relief, shine, glow): a face, a prop | `render3d/depth3d_model.h` | `Depth3Model`, `Depth3Material`, `depth3_model_tangents`, `depth3_model_init`, `depth3_material_init`, `depth3_model_draw`, `depth3_model_refill`, `depth3_material_refill` | `labs/game/lab_model.c` |
| a model made in a modelling tool or a generator, read from a glTF file (.glb, .gltf), drawn lit, many copies | `systems/gltf_read.h`, `render3d/depth3d_gltf.h` | `GltfModel`, `gltf_model_load`, `gltf_model_read`, `gltf_model_free`, `Depth3Gltf`, `depth3_gltf_init`, `depth3_gltf_draw`, `depth3_gltf_release` | `labs/game/lab_gltf.c` |
| a model with morph targets: a face that blinks, talks or swells, on the GPU, still or skinned | `systems/gltf_read.h`, `systems/gltf_anim.h`, `render3d/depth3d_model_morph.h` | `gltf_model_target`, `gltf_anim_rig_morph`, `GltfAnim`, `depth3_model_vertex_morphed`, `depth3_gltf_draw_posed` | `labs/game/lab_morph.c` |
| a model that is animated: its clips played, crossfaded, a thing held at a joint; bent on the GPU | `systems/gltf_pose.h`, `render3d/depth3d_gltf.h`, `render3d/depth3d_model_skin.h` | `GltfPose`, `gltf_pose_clip`, `gltf_pose_crossfade`, `gltf_pose_blend`, `gltf_pose_world`, `gltf_matrix_point`, `gltf_model_clip`, `gltf_model_joint`, `depth3_gltf_put_pose`, `depth3_gltf_draw_posed` | `labs/game/lab_gltf.c` |
| brick, tiles, plaster or metal on walls, floors and ceilings: surfaces from pictures, no texture coordinates | `render3d/depth3d_surface.h` | `Depth3SurfaceSource`, `depth3_surface_sources_default`, `depth3_load_surfaces` (or `depth3_load_surfaces_begin`: on worker threads, not waited for; `depth3_surfaces_loading`), `depth3_set_surface`, `depth3_material_surface`, `Depth3SurfaceLook`, `depth3_surface_set_look` | `labs/game/lab_surface.c` |
| a sea with waves, a boat bobbing on it | `render3d/depth3d_water.h` | `Depth3Water`, `depth3_water_default`, `depth3_water_sea`, `depth3_water_init`, `depth3_water_draw`, `depth3_water_height_at`, `depth3_water_normal_at`, `depth3_water_ripple` | `halls/game/water_demo.c` |
| a black hole in the sky: bent light, a turning disc | `render3d/depth3d.h`, `render3d/blackhole3d.h` | `Depth3BlackHole`, `depth3_black_hole_default`, `Depth3Scene.hole` | `labs/game/lab_black_hole.c` |
| the pass's colours and patterns | `render3d/depth3d.h` | `Depth3Look`, `depth3_look_default`, `depth3_set_look` | [the lit pass](3d-lit-pass.md) |
| a level of walls and floors | `physics/brush3d.h` | `Brush3`, `brush3_box`, `brush3_prism` | `halls/game/level.c` |
| a level as a text file, read again when the file is saved | `systems/level3d_text.h`, `core/filewatch.h` | `Level3`, `Level3Words` (`Level3Kind`, `Level3Key` and its `LEVEL3_KEY_...` macros, `Level3RecordKind`, `check`), `level3_load`, `level3_parse`, `level3_refuse`, `level3_find_area`, `level3_find_record`, `level3_thing_number`, `level3_thing_text`, `level3_value`, `level3_setting`, `level3_surface_material`, `FileWatch`, `filewatch_init`, `filewatch_poll` ([the format](../level_format.md)) | `labs/game/lab_level_text.c` |
| to draw brushes | `physics/brush3d.h`, `render3d/depth3d.h` | `brush3_face`, `depth3_polygon`, `Depth3Pattern` | `halls/game/scene_draw.c` |
| to sweep a box through the level | `physics/brush3d.h` | `Trace3`, `brush3_trace_begin`, `brush3_trace_may_touch`, `brush3_trace_clip`, `brush3_trace_finish` | `halls/game/world.c`, `halls/game/level.c` |
| fast traces in a big level | `physics/brushgrid3d.h` | `BrushGrid3`, `brushgrid3_build`, `brushgrid3_trace` | the header |
| sliding doors and lifts | `physics/mover3d.h` | `Mover3`, `mover3_slide_offset`, `mover3_trace` | `halls/game/scene_draw.c` (through `systems/doors3d.h`) |
| a first-person player that walks, jumps and crouches | `physics/pmove3d.h` | `PmoveBody`, `PmoveTuning`, `pmove3_default_tuning`, `pmove3_spawn`, `pmove3_tick`, `PmoveCmd`, `PmoveWorld` | `halls/game/world.c` |
| mouse-look | `game/game_info.h`, `input/input.h` | `GAME_MOUSE_LOOK`, `Input.mouse_dx`, `angle_delta` | `halls/game/world.c`, `halls/game/game_info.h` |
| the view between ticks | `render3d/math3d.h` | `vec3_lerp`, `angle_delta` | `halls/game/world.c` (`world_eye`) |
| trees, bushes, grass, mushrooms, rocks | `render3d/props3d.h` | `props3_tree`, `props3_bush`, `props3_grass`, `props3_mushroom`, `props3_rock`, `Props3View` | `halls/game/scene_draw.c` |
| crates, pillars, wall panels, an arch | `render3d/props3d.h` | `props3_crate`, `props3_pillar`, `props3_wall_panel`, `props3_arch`, `frame3_yaw` | `halls/game/scene_draw.c` |
| a lamp that lights the scene | `render3d/props3d.h` | `props3_lamp_post`, `Props3Lamp` | `halls/game/scene_draw.c` |
| doors and keys | `systems/doors3d.h` | `Doors3`, `doors3_add`, `doors3_tick`, `Door3Body`, `Keys3`, `keys3_with`, `keys3_has`, `doors3_trace`, `props3_door` | `halls/game/combat.c`, `halls/game/level.c` |
| health, ammo and key pickups | `systems/pickups3d.h` | `Pickups3`, `pickups3_add`, `pickups3_collect`, `pickups3_tick`, `props3_health`, `props3_ammo`, `props3_keycard` | `halls/game/combat.c` |
| explosive barrels | `systems/hazards3d.h` | `Hazards3`, `hazards3_add`, `hazards3_hurt`, `hazards3_tick`, `hazards3_damage_to_box`, `hazards3_reaches`, `props3_barrel` | `halls/game/combat.c` |
| the engine's events as the game's (a table) | `systems/events3d.h` | `Events3Row`, `Events3Map`, `Events3Event`, `events3_doors`, `events3_pickups`, `events3_hazards`, `events3_walkers`, `events3_units` | `halls/game/combat.c` |
| monsters that walk to the player | `systems/walker3d.h` | `Walkers3`, `walker3_config_default`, `walkers3_spawn`, `walkers3_tick`, `walkers3_hurt`, `Walker3World` | `halls/game/world.c`, `halls/game/combat.c` |
| a turret that turns and a drone that hovers; one number for either | `systems/units3d.h`, `systems/targets3d.h` | `Units3`, `unit3_config_default`, `units3_spawn`, `units3_tick`, `units3_hurt`, `Unit3World`, `Targets3`, `targets3_on_line`, `targets3_hurt` | the lab UNITS (`labs/game/lab_units.c`) |
| a walking figure or a hound | `render3d/props3d.h` | `props3_humanoid`, `props3_quadruped`, `props3_pose_walk`, `props3_pose_attack`, `props3_quad_pose_walk`, `props3_quad_pose_attack` | `halls/game/scene_draw.c` |
| a thing in a figure's hand | `render3d/props3d.h` | `props3_humanoid_limbs`, `Props3Limbs`, `PROPS3_LIMB_HAND_R`, `props3_quadruped_limbs` | `halls/game/scene_draw.c` (`draw_torch`) |
| the way round walls | `systems/nav3d.h` | `Nav3d`, `nav3d_config_default`, `nav3d_build`, `Nav3dWorld`, `nav3d_budget`; for a level's test: `nav3d_why_unreached`, `nav3d_reason_text` | `halls/game/world.c` |
| a hitscan gun | `physics/collide3d.h` | `ray3_aabb`, `Ray3`, `Aabb3`, `Hit3` | `halls/game/combat.c` |
| a gun in hand, tracers, fireballs | `render3d/shape3d.h` | `frame3_axes`, `shape_box_in`, `shape_streak`, `shape_veil` | `halls/game/scene_draw.c` |
| the HUD over the scene | `ui/hud.h`, `render/font.h` | `hud_size`, `font_draw_text`, `renderer_rect` | `halls/game/hud_draw.c` |
| a demo bot in first person | `input/input.h` | `Input.mouse_dx`, `Input.axis`, `Input.down` | `halls/game/demo_bot.c` |
| to free the pass's GPU objects | `game/game_info.h` | `GAME_GPU_SHUTDOWN`, `depth3_shutdown` | `halls/game/game_info.h`, `halls/game/world_draw.c` |

## The World of a depth game
Everything the rules touch is plain data in the `World`: the player's `PmoveBody`, the level's fixed arrays, and one
pool for each part of the world toolset. No pool allocates; each has a fixed size (`DOORS3_MAX`, `WALKERS3_MAX`...) and
an `active` flag or a count. The walking map is big (about 4 MB), so the App and the tests keep the World in static
memory, never on the stack.
<!-- from: halls/game/world.h -->
```c
    Player     player;
    Level      level;
    Doors3     doors;
    Pickups3   pickups;
    Hazards3   hazards;
    Walkers3   walkers;
    Nav3d      nav;             /* the walkers' map, built with the level */
    /* The level's living parts (data/halls.level, game/level_text.c): */
    Lamps3     lamps;           /* its lights, on or off, steady or not */
    Switches3  switches;
    Lifts3     lifts;
    Areas3     areas;
    Links3     links;           /* what drives what */
    Vec3       carry;           /* this tick's move of the lift the player stands on (lifts3_tick) */
    PmoveTuning move;           /* the bodies' numbers (pmove3_default_tuning, the engine's speed) */
```

## A level of brushes
A brush is a convex solid of planes (`physics/brush3d.h`). A level is a fixed array of them, built once in code;
`brush3_box` makes an axis-aligned box and `brush3_prism` an upright prism (a tree trunk's solid). The material number
is the game's own: it says how a brush is drawn, and one material (`MAT_CLIP` here) is solid but never drawn, for the
invisible solid round a prop. Counting what did not fit (`dropped`) keeps a full array from failing silently.
<!-- from: halls/game/level.c -->
```c
static Brush3 *box(Level *l, Vec3 lo, Vec3 hi, Material m)
{
    if (l->brush_count >= LEVEL_MAX_BRUSHES) {
        l->dropped++;
        return NULL;
    }
    Brush3 *b = &l->brushes[l->brush_count++];
    brush3_box(b, lo, hi, (int)m);
    return b;
}

/* A wall along z at x = 'x' from z0 to z1, 'h' tall. */
static void wall_x(Level *l, float x, float z0, float z1, float h, Material m)
{
    (void)box(l, vec3(x - WALL, 0.0f, z0 - WALL), vec3(x + WALL, h, z1 + WALL), m);
}
```

## Sweeping a box through the level
Every question "can this box move from here to there" is a trace (`Trace3`): begin it, clip it by each solid thing, finish
it. Brushes, doors (`doors3_trace`) and barrels (`hazards3_trace_box`) are clipped into the same trace, each with its own
range of hit numbers, so `t.hit` says what was struck. A zero half size makes it a line: the line of sight.
<!-- from: halls/game/world.c -->
```c
void world_trace(const World *w, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    brush3_trace_begin(t);
    level_trace_brushes(&w->level, start, end, half, t);
    doors3_trace(&w->doors, t, HIT_DOORS, start, end, half);
    lifts3_trace(&w->lifts, t, HIT_LIFTS, start, end, half);
    hazards3_trace_box(&w->hazards, t, HIT_BARRELS, start, end, half);
    brush3_trace_finish(t, start, end);
}

bool world_open_line(const World *w, Vec3 a, Vec3 b)
{
    Trace3 t;
    brush3_trace_begin(&t);
    level_trace_brushes(&w->level, a, b, vec3(0, 0, 0), &t);
    doors3_trace(&w->doors, &t, HIT_DOORS, a, b, vec3(0, 0, 0));
    lifts3_trace(&w->lifts, &t, HIT_LIFTS, a, b, vec3(0, 0, 0));
    brush3_trace_finish(&t, a, b);
    return !t.start_solid && t.fraction >= 0.999f;
}
```

The level's own part tests only the brushes the move may touch:
<!-- from: halls/game/level.c -->
```c
void level_trace_brushes(const Level *l, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    for (int i = 0; i < l->brush_count && !t->all_solid; i++) {
        if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(t, &l->brushes[i], i, start, end, half);
    }
}
```

## Fast traces in a big level
A level with hundreds or thousands of brushes (up to 8192) keeps a `BrushGrid3` (`physics/brushgrid3d.h`) beside them: `brushgrid3_build` once the
brushes stand, then `brushgrid3_trace` in place of the loop above, with the same results. It is about 274 KB: keep it in
the level, not on the stack. `brushgrid3_floors` is the same gather for the walking map's `Nav3dWorld.floors`: the walkable
tops straight under a point (`brush3_top_at` for each brush near it), so a game's `my_floors` is one call. `halls/` is small
enough to test every brush; the declarations:
<!-- from: src/physics/brushgrid3d.h -->
```c
/* Indexes brushes[0 .. count - 1] into '*g' (the caller's; overwritten).
 * 'brushes' is read during the call only. Leaves the grid unbuilt (every brush
 * tested) when there are none, more than BRUSHGRID3_MAX_BRUSHES, or more
 * listings than BRUSHGRID3_REFS. On purpose, not for two threads at once:
 * it sorts and counts in 'static' scratch arrays of its own (64 KB, too big
 * for the stack of a small thread), as a level is built once, on one thread,
 * before play. The traces and gathers after it only read and are safe. */
void brushgrid3_build(BrushGrid3 *g, const Brush3 *brushes, int count);
    ...
/* Clips the move of a box (centre start..end, 'half' its half size) by
 * every brush near it (with the cheap box test), brush i numbered i, into trace 't' (as
 * brush3_trace_clip; stops once all_solid). Call between
 * brush3_trace_begin and _finish; movers (physics/mover3d.h) may follow. */
void brushgrid3_trace(const BrushGrid3 *g, const Brush3 *brushes, int count, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);
```

## Drawing the brushes
Each face of a convex brush is a convex polygon (`brush3_face`); `depth3_polygon` draws it lit, in a colour and a shader
pattern (`Depth3Pattern`: plates, panels, sand, rock...). The look of each material is a table in the game.
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_brushes(Depth3 *d, const Level *l)
{
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        if (b->material == MAT_CLIP || b->material < 0 || b->material >= MAT_COUNT) continue;
        const MaterialLook *m = &MATERIALS[b->material];
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, m->color, 0.0f, m->pattern);
        }
    }
}
```

## The player's movement
`physics/pmove3d.h` is Quake's movement: walking with friction and acceleration, stepping up stairs, jumping, crouching,
sliding along walls. The game keeps a `PmoveTuning` (`pmove3_default_tuning`, then its own numbers from the tuning file),
places the body with `pmove3_spawn`, and each tick gives `pmove3_tick` a command and its trace as a callback
(`PmoveWorld`). The look turns with the mouse (`Input.mouse_dx`, filled because `GAME_MOUSE_LOOK` is 1) and the right
stick. The previous values are kept for drawing between ticks.
<!-- from: halls/game/world.c -->
```c
static void look_and_move(World *w, const Input *in, float dt)
{
    PmoveBody *b = &w->player.body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->pos = vec3_add(b->pos, w->carry);   /* the lift under the feet moved this tick: after prev_, so drawing glides */
    b->yaw = angle_delta(0.0f, b->yaw + in->mouse_dx * tune.mouse_turn + in->axis[AXIS_LOOK_X] * tune.turn_rate * dt);
    b->pitch = SDL_clamp(b->pitch + in->mouse_dy * tune.mouse_turn + in->axis[AXIS_LOOK_Y] * tune.turn_rate * dt,
                         -tune.pitch_limit, tune.pitch_limit);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = input_down(in, ACTION_JUMP),
                           .crouch = input_down(in, ACTION_CROUCH) };
    const PmoveWorld pw = { trace_cb, w };
    pmove3_tick(b, &w->move, &pw, &cmd, dt);
}
```

## The view between ticks
The rules run 60 times a second; the screen may draw more often. `world_draw` gets `alpha` (0..1, how far between the
last tick and the next) and blends the kept values. `angle_delta` takes the short way round, so a yaw that crosses a
half turn does not spin.
<!-- from: halls/game/world.c -->
```c
Vec3 world_eye(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    return vec3_add(feet, vec3(0.0f, b->prev_eye + (b->eye - b->prev_eye) * alpha, 0.0f));
}

float world_yaw(const World *w, float alpha)
{
    const PmoveBody *b = &w->player.body;
    return b->prev_yaw + angle_delta(b->prev_yaw, b->yaw) * alpha;
}
```

## The lit pass, once a run
One `Depth3` serves the whole run. It needs the GPU, so it is made on the first frame that has one (`renderer_gpu`
returns NULL in the headless tests, where only the HUD is drawn), and released by the game's `GAME_GPU_SHUTDOWN` hook
while the device still exists. The `static` variables live for the whole program.
<!-- from: halls/game/world_draw.c -->
```c
static Depth3 g_depth;
static bool   g_depth_tried;

static Depth3 *depth_for(Renderer *r)
{
    SDL_GPUDevice *gpu = renderer_gpu(r);   /* NULL for a collecting renderer */
    if (gpu == NULL) return NULL;
    if (!g_depth_tried) {
        g_depth_tried = true;
        (void)depth3_init(&g_depth, gpu);   /* the engine's look: depth3_look_default */
    }
    return &g_depth;
}

void halls_gpu_shutdown(struct SDL_GPUDevice *gpu)
{
    (void)gpu;
    depth_demo_shutdown();   /* the proving grounds' meshes (off unless asked for) */
    lights_demo_shutdown();
    depth3_shutdown(&g_depth);
    g_depth_tried = false;
}
```

The hook is named in `game/game_info.h`:
<!-- from: halls/game/game_info.h -->
```c
/* The 3D pass's GPU objects (render3d/depth3d.h), released at shutdown
 * while the device still exists (game/world_draw.c). */
struct SDL_GPUDevice;
void halls_gpu_shutdown(struct SDL_GPUDevice *gpu);
#define GAME_GPU_SHUTDOWN halls_gpu_shutdown
```

## A frame of the lit pass
`depth3_begin` opens the frame; everything that casts shadows is drawn; `depth3_end_casters` closes that part (the gun in
hand casts none); `depth3_end` draws it all with the scene's light and air (`Depth3Scene`) into the HDR picture, so
bloom applies. The HUD is drawn after, in the interface layer (`render/layer.h`), so it gets no bloom and a saved frame
takes the scene alone.
<!-- from: halls/game/world_draw.c -->
```c
void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha)
{
    (void)art;
    (void)ui_tick;
    Depth3 *d = depth_for(r);
    if (d != NULL && depth3_begin(d, r)) {
        float yaw = world_yaw(w, alpha), pitch = world_pitch(w, alpha);
        const float time = w->time + alpha * GAME_TICK_DT;
        Vec3 eye = world_eye(w, alpha);
        depth_demo_view(&eye, &yaw, &pitch, (double)time);   /* the water demo's own eye; else nothing */
        const Basis3 view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
        const Vec3 right = view.right, up = view.up;
        /* The screen shake moves the eye a little along the view's right and up. */
        const Vec2 shake = shake_offset(&w->shake, tune.shake_max, w->shake_strength, w->time);
        eye = vec3_add(eye, vec3_add(vec3_scale(right, shake.x * 0.002f), vec3_scale(up, -shake.y * 0.002f)));
        Depth3Scene scene;
        fill_scene(&scene, w, eye, yaw, pitch, time);
        if (lights_demo_on()) lights_demo_scene(&scene);   /* by night */
        depth_demo_scene(&scene);   /* the water demo's weather; else nothing */
        Depth3Light lamps[SCENE_MAX_LAMPS];
        const int lamp_count = scene_draw_world(d, w, eye, alpha, lamps);
        depth3_end_casters(d);
        lights_demo_draw(d, time);   /* many lights and their markers (off unless asked for) */
        scene_draw_gun(d, w, eye, yaw, pitch);
        /* The lamp posts first (the courtyard's light), then the rooms' own, nearest first. */
        for (int i = 0; i < lamp_count; i++) {
            if (vec3_length(vec3_sub(lamps[i].pos, eye)) < 40.0f) add_light(&scene, lamps[i].pos, lamps[i].radius, lamps[i].color);
        }
        nearest_lights(&scene, &w->lamps, eye, alpha, DEPTH3_MAX_LIGHTS - scene.light_count);
        halls_probes_frame(d, r, w, &scene, alpha);   /* the bounced light, baked (off unless asked for: game/probes.h) */
        depth3_end(d, r, &scene);
    }
    /* The HUD is the interface: its layer, so a saved frame takes the scene alone unless PERDIA_SNAP_HUD asks for it (render/layer.h). */
    const RenderLayer before = renderer_set_layer(r, RENDER_LAYER_UI);
    hud_draw(w, r);
    renderer_set_layer(r, before);
}
```

## The sun, the sky, fog and shadows
A `Depth3Scene` is filled each frame. `depth3_scene_default` starts it (every field written, so no clearing first)
with the halls example's late afternoon: an atmosphere sky with a blue zenith over a grey-blue haze, a warm sun, a little
ambient and sky light, a ringed planet, clouds and shadows. The game then sets the eye and the view, and changes what
is its own: halls keeps the default sun and planet and writes over them the numbers in its tuning file (fog, shadows, clouds); then its point lights.
<!-- from: halls/game/world_draw.c -->
```c
static void fill_scene(Depth3Scene *s, const World *w, Vec3 eye, float yaw, float pitch, float time)
{
    depth3_scene_default(s);   /* every field written; no lights yet */
    s->eye = eye;
    s->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   /* on foot: no roll */
    s->fov_x = tune.fov_degrees * SDL_PI_F / 180.0f;
    s->near = tune.eye_near;
    s->time = time;
    s->fog_density = tune.fog_density;
    s->shadow_map_size = tune.shadow_map_size;
    s->shadow_range = tune.shadow_range;
    s->shadow_far_range = tune.shadow_far_range;
    s->shadow_depth = tune.shadow_depth;
    s->shadow_normal_bias = tune.shadow_normal_bias;
    s->shadow_slope_bias = tune.shadow_slope_bias;
    s->shadow_strength = tune.shadow_strength;
    s->cloud_speed = tune.cloud_speed;
    s->cloud_cover = tune.cloud_cover;
    s->fog_falloff = tune.fog_falloff;
    s->sun_scatter = tune.sun_scatter;
    for (int i = 0; i < FLASH_MAX; i++) {
        const BlastFlash *f = &w->flashes[i];
        const float k = 1.0f - f->age / SDL_max(tune.blast_light_time, 0.01f);
        if (f->active && k > 0.0f) add_light(s, f->pos, f->radius * 3.0f, (Color){ 4.0f * k, 2.2f * k, 0.8f * k, 1 });
    }
    if (w->shot_age < tune.tracer_time) add_light(s, w->shot_from, 6.0f, (Color){ 0.8f, 1.6f, 2.0f, 1 });
}
```

The sky is the engine's own: `depth3_scene_default` sets `sky_box` (10,000 km), and `depth3_end` draws a box that
far round the eye in the sky pattern AFTER everything opaque, so the sky's shader runs only on the pixels nothing
else covers. Nothing to draw for it; `sky_box = 0` turns it off (then faces a game draws with `DEPTH3_PATTERN_SKY`
are the sky, drawn first).

## A black hole in the sky
A `Depth3Scene` may hold a black hole (`hole`, a `Depth3BlackHole`), drawn by the sky's own shader in either sky, as
scenery: a Schwarzschild hole whose light is traced pixel by pixel through the orbit equation u'' + u = 3u^2 (the
shadow, the thin photon ring, the stars and galaxy bent round it in space), and a thin accretion disc from the ISCO
(6 M) out to `disc_outer`, its thin-disc temperature seen through Doppler shift and gravitational redshift (one side
brighter and bluer), its far side bent over the top and under the bottom of the shadow. The game gives the shadow's
angular size (`radius`; the observer's distance in M follows from it), the disc's axis, its brightness and hottest
temperature, the hole's mass, and the disc's `clock` in seconds: the disc's streaks go round at their orbits' speeds,
so a game that wants to see them move runs that clock faster than its own (an inner orbit of a hole of 1e9 suns takes
5.3 days). `depth3_scene_default` leaves it off; `depth3_black_hole_default` fills one worth seeing. The BLACK HOLE
lab draws the default, its clock time-lapsed:
<!-- from: labs/game/lab_black_hole.c -->
```c
    Depth3BlackHole hole;
    depth3_black_hole_default(&hole);   /* the engine's own: what this lab shows */
    Depth3Scene scene;
    fill_scene(s, &scene, &hole, alpha, time);
```
and in `fill_scene`, after `depth3_scene_default`:
<!-- from: labs/game/lab_black_hole.c -->
```c
    scene->hole = *hole;
    scene->hole.clock = s->prev_disc_clock + (s->disc_clock - s->prev_disc_clock) * (double)alpha;
```
Only the sky's pixels near the hole trace rays (within about six shadow radii, at most `BLACKHOLE3_STEPS` steps
each); the rest of the sky pays a few multiplications. By day in a planet's sky the disc shines through the air and
the shadow darkens the sky by half; at night it is the brightest thing in the sky. The formulas, the units and what
is approximated are in `render3d/blackhole3d.h`; its C copy of the ray's steps is what `engine.blackhole3d` tests.

## Point lights
A scene holds up to `DEPTH3_MAX_LIGHTS` (16) point lights. A level with more keeps its own list and hands the pass the
nearest each frame; short-lived lights (a blast, the muzzle) are added the same way. A light is a place, a radius and a
colour whose parts may go above 1 (HDR: it blooms).
<!-- from: halls/game/world_draw.c -->
```c
static void add_light(Depth3Scene *s, Vec3 pos, float radius, Color c)
{
    if (radius > 0.0f && s->light_count < DEPTH3_MAX_LIGHTS) s->lights[s->light_count++] = (Depth3Light){ pos, radius, c };
}

/* The level's own lamps (systems/lamps3d.h: on or off, fading, flickering) nearest the eye
 * first, up to 'room' of them, each at its brightness between the last tick and this. */
static void nearest_lights(Depth3Scene *s, const Lamps3 *lamps, Vec3 eye, float alpha, int room)
{
    bool used[LAMPS3_MAX] = { false };
    for (int n = 0; n < room; n++) {
        int best = -1;
        float best_d = 1e30f;
        for (int i = 0; i < lamps->count; i++) {
            const float d = vec3_length(vec3_sub(lamps->items[i].lamp.light.pos, eye));
            if (!used[i] && lamps3_brightness(lamps, i, alpha) > 0.0f && d < best_d) {
                best = i;
                best_d = d;
            }
        }
        if (best < 0) return;
        used[best] = true;
        Depth3Lamp lamp;
        if (lamps3_lamp(lamps, best, alpha, &lamp)) add_light(s, lamp.light.pos, lamp.light.radius, lamp.light.color);
    }
}
```

### Many lights, and spot lights
Past the scene's 16, a frame takes up to `DEPTH3_MAX_FRAME_LIGHTS` (4096) more with `depth3_add_light`
(`render3d/depth3d_lights.h`), between `depth3_begin` and `depth3_end`: street lamps, a car's headlights, muzzle
flashes. The pass leaves out what is out of view, shades at most `DEPTH3_MAX_SHADED_LIGHTS` (the most important), and
cuts the view into boxes so each pixel only loops over the lights that reach its own. `light_fade_distance` on the
scene fades far lights out without popping. These lights cast no shadows: keep their radii to the room they light.
```c
scene.light_fade_distance = 80.0f;                         /* lights gone 80 m from the eye */
/* ... depth3_begin, the world ... */
for (int i = 0; i < lamp_count; i++) {                     /* street lamps: points */
    depth3_add_light(d, &(Depth3Lamp){ .light = { lamps[i].pos, 9.0f, warm } });
}
const Depth3Lamp beam = depth3_spot(car.light_pos, car.ahead, 25.0f, white, 0.25f, 0.45f);   /* a headlight */
depth3_add_light(d, &beam);
```
After `depth3_end`, `d->lights_shaded` and `d->lights_dropped` say how it went (`PERDIA_BENCH=1` reports them too).
halls' `PERDIA_HALLS_LIGHTS=500` shows it (`halls/game/lights_demo.c`), with a glowing marker per light drawn by
`depth3_mesh_draw_look` in the light's own colour.

## A sea with a boat bobbing on it
A `Depth3Water` is a plain value in the game's state: a level, a few waves (`depth3_water_sea` makes them from a storm
amount and a wind), the look, and optionally the ground under it (its shore: foam and clear shallows). It is made once,
the pass's water objects once (`depth3_water_init`), and it is drawn each frame after the ground. The boat is placed by
the RULES' height and normal of the same waves, so it rides what is drawn; its wake and a splash are ripples
([the lit pass](3d-lit-pass.md), "Water"). Halls draws this in its proving ground (`PERDIA_HALLS_DEPTH_DEMO=water`):
<!-- from: halls/game/water_demo.c -->
```c
static void make_sea(void)
{
    depth3_water_default(&g_sea);
    g_sea.level = SEA_LEVEL;
    depth3_water_sea(&g_sea, SDL_max(g_storm, 0.0f), 0.6f);   /* waves from the north-east, towards the beach */
    for (int i = 0; i < g_sea.wave_count; i++) g_sea.waves[i].angle += SDL_PI_F;   /* ... travelling south, onto it */
    g_sea.shore = g_beach.levels != NULL ? &g_beach : NULL;
}
```
The boat: where the rules put it, turned to the water's normal, its wake a small ripple at the bow:
<!-- from: halls/game/water_demo.c -->
```c
    Vec3 at = boat_place(time);
    at.y = depth3_water_height_at(&g_sea, at.x, at.z, time) + 0.15f;   /* the rules' height: it floats */
    const Vec3 up = depth3_water_normal_at(&g_sea, at.x, at.z, time);
    const Vec3 fwd = vec3_normalise(vec3_sub(vec3(1.0f, 0.0f, 0.0f), vec3_scale(up, up.x)), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 right = vec3_cross(up, fwd);
    const Frame3 f = frame3_axes(at, right, up, fwd);
    shape_box_in(d, &f, vec3(0, 0.1f, 0), vec3(1.2f, 0.45f, 3.6f), (Paint){ { 0.55f, 0.16f, 0.10f, 1 }, 0.0f });   /* the hull */
    ...
    if (time - g_last_wake >= 0.6 || time < g_last_wake) {
        g_last_wake = time;
        const Vec3 bow = frame3_point(&f, vec3(0, 0, 3.6f));
        depth3_water_ripple(&g_sea, bow.x, bow.z, time, 0.35f);
    }
```
Each frame, the ground, the boat, then the water (once made, with `depth3_water_init`):
<!-- from: halls/game/water_demo.c -->
```c
    depth3_terrain_draw(d, &g_beach, beach_look());
    draw_boat(d, time);
    ...
    if (g_storm >= 0.0f) depth3_water_draw(d, &g_sea, time);   /* "none": the same scene without it, to measure */
```
A game's World keeps the sea (its level and waves) and its time in seconds as a double; a ship far from the eye is drawn on
`depth3_water_height_seen` (the surface as drawn there, its short waves faded) while the rules keep `depth3_water_height_at`.

## Models from glTF files
A model made in a modelling tool, or by a generator, comes as a glTF 2.0 file: a binary `.glb`, or a `.gltf` text with
its buffers inside it or beside it. `systems/gltf_read.h` reads one into a `GltfModel` (plain arrays: parts, materials,
a skeleton, clips; no GPU, so the tests read models headless), and `render3d/depth3d_gltf.h` turns that into the lit
pass's own textured models (`render3d/depth3d_model.h`): each part a `Depth3Model`, each material a `Depth3Material`
whose numbers and pictures are glTF's metallic-roughness material (the base colour, metallic and roughness, normal, occlusion and emissive). The model is then lit, shadowed and
culled as every textured model is. A missing or broken file is never fatal: the reader logs why and returns false, and
the game draws its vector shape instead. The GLTF lab reads its models from beside the program, as a game reads its own:
<!-- from: labs/game/lab_gltf.c -->
```c
    static GltfModel file;   /* the CPU copy, only while the pass's is made */
    const bool ok = gltf_model_load(&file, path) && depth3_gltf_init(out, d, &file);
    gltf_model_free(&file);
    return ok;
```
and draws one model many times a frame, each copy placed by its own `Depth3Instance` (every part of every copy counts
against `DEPTH3_MAX_MODEL_DRAWS`, 1024 a frame):
<!-- from: labs/game/lab_gltf.c -->
```c
        Depth3Instance in = depth3_instance(at, spin + a, BOX_SCALE);
        const float shade = 0.7f + 0.3f * (float)(i % 3) / 2.0f;   /* each copy its own tint */
        in.tint = (Color){ shade, 1.0f, 1.0f - 0.25f * (float)(i % 2), 1.0f };
        depth3_gltf_draw(d, &g_box, &in);
```
`depth3_gltf_release` frees the pass's copies before `depth3_shutdown`. What is read and what is left out (a texture
coordinate set other than 0, texture transforms, other material extensions, compressed meshes) is listed in
`systems/gltf_read.h`; how a glTF material's numbers and pictures become the pass's is in `render3d/depth3d_gltf.h`. The engine's
own writer, `systems/gltf_write.h`, writes the same format (with materials, a skin and clips if asked), and
`systems/gltf_samples.h` uses it to write the small models the labs and the tests read.

### Animated models: poses, crossfades and a thing held at a joint
A model with a skin keeps its `GltfModel` (the skeleton and the clips) beside its `Depth3Gltf`. Each frame the game
POSES the skeleton (`systems/gltf_pose.h`: a pure function of the clip, the time and the blend, so the World keeps the
times and a replay poses the same), PUTS the pose in the frame (`depth3_gltf_put_pose`: one matrix a joint in the
frame's rows; any number of copies may share a pose) and draws with `depth3_gltf_draw_posed`: the skinned parts are bent
on the GPU, their shadows too. The GLTF lab crossfades from the clip that was playing into the next over half a second:
<!-- from: labs/game/lab_gltf.c -->
```c
        gltf_pose_crossfade(&pose, &g_bar_file, s->from, s->from_time - lag, s->clip, s->time - lag, fade);
        const Uint32 posed = depth3_gltf_put_pose(d, &g_bar_file, &pose);
        const Depth3Instance in = depth3_instance(vec3(BAR_APART * (float)(b - 1), 0.0f, 0.0f), 0.0f, 1.0f);
        depth3_gltf_draw_posed(d, &g_bar, &in, posed, pose.weights);
```
and puts a small glowing box on a bar's tip from the tip joint's world matrix (a muzzle flash on a gun, a torch in a
hand: `gltf_model_joint` finds a joint by name):
<!-- from: labs/game/lab_gltf.c -->
```c
        const Vec3 top = gltf_matrix_point(&world[1], vec3(0.0f, 1.15f, 0.0f));
```
The budget: up to 128 joints a skeleton (`GLTF_MODEL_MAX_JOINTS`); the frame's rows are shared with the skinned figures
of `render3d/skin3d.h` (`SKIN3_MAX_ROWS`, three a joint: 682 poses of 128 joints a frame); every part of every copy,
still or bent, counts against `DEPTH3_MAX_MODEL_DRAWS`.

### Morph targets: a face that blinks and talks
A glTF mesh may carry morph targets: named deltas of the points and normals (`blink`, `open`, `swell`), each mixed in by a
weight from 0 to 1. A model keeps its `GltfModel` and finds a target by name (`gltf_model_target`). A clip with a "weights"
channel moves the weights in a `GltfPose`, which `depth3_gltf_draw_posed` takes beside the skin, so one head is morphed and
bent in a draw, its shadow too. A weight the game drives (a blink on a key, a wound that swells over a second) is a slot of
the `GltfAnim`, found once from the target's name; the step fades it and the pose adds it to the clips':
<!-- from: labs/game/lab_morph.c -->
```c
    if (input_pressed(t->in, ACTION_ALT)) {   /* a blink: shut, then (below) open again */
        blink->goal = 1.0f;
```
and the draw takes the pose's weights with its joints:
<!-- from: labs/game/lab_morph.c -->
```c
    depth3_gltf_draw_posed(d, &g_face, &left, depth3_gltf_put_pose(d, &g_file, pose), pose->weights);
```
The budget: up to 64 targets a model, all active at once; each costs 24 bytes a vertex on the GPU and as much on the CPU, and
a model's deltas are one storage buffer, so a very large face can exceed what a device binds whole. Tangents are not morphed.
`depth3_model_vertex_morphed` (`render3d/depth3d_model_morph.h`) does the same sum on the CPU for a pass that collects
vertices.

## Trees, bushes, grass, mushrooms and rocks
`render3d/props3d.h` draws plants and rocks into a Depth3. Each look starts from the engine's default
(`props3_tree_default` by kind: broadleaf, pine, palm, dead) and the game changes what it wants; each shape comes from a
seed, so the same seed always gives the same tree. A `Props3View` carries the time and the wind (the leaves sway), and
`low = true` draws fewer faces for things far off.
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_plant(Depth3 *d, const LevelThing *t, const Props3View *v)
{
    switch (t->type) {
    case THING_TREE: {
        Props3Tree tree = props3_tree_default((Props3TreeKind)t->kind);
        if (t->size > 0.0f) tree.height = t->size;
        props3_tree(d, v, t->pos, &tree, t->seed);
        break;
    }
    case THING_BUSH: {
        const Props3Bush b = props3_bush_default();
        props3_bush(d, v, t->pos, &b, t->seed);
        break;
    }
    case THING_GRASS: {
        const Props3Grass g = props3_grass_default();
        props3_grass(d, v, t->pos, &g, t->seed);
        break;
    }
    case THING_MUSHROOM: {
        Props3Mushroom m = props3_mushroom_default();
        m.gills = (Paint){ { 0.55f, 1.0f, 0.85f, 1 }, 1.4f };   /* this game's fungus glows a little */
        props3_mushroom(d, v, t->pos, &m, t->seed);
        break;
    }
    case THING_ROCK: {
        Props3Rock r = props3_rock_default();
        if (t->size > 0.0f) r.size = t->size;
        props3_rock(d, v, t->pos, &r, t->seed);
        break;
    }
    default: break;
    }
}
```

The near and far views are set once a frame:
<!-- from: halls/game/scene_draw.c -->
```c
    Props3View near = props3_view_default(), far;
    near.time = time;
    near.wind = vec3(tune.wind_sway, 0.0f, tune.wind_sway);
    far = near;
    far.low = true;
```

A tree's solid matches its drawing: the trunk's radius comes from the same params.
<!-- from: halls/game/level.c -->
```c
static void tree(Level *l, float x, float z, Props3TreeKind kind, float height, Uint32 seed)
{
    Props3Tree t = props3_tree_default(kind);
    t.height = height;
    (void)thing(l, THING_TREE, x, z, 0.0f, height, (int)kind, seed);
    if (l->brush_count < LEVEL_MAX_BRUSHES) {
        brush3_prism(&l->brushes[l->brush_count++], vec3(x, 0.0f, z), props3_tree_trunk_radius(&t) + 0.05f, 3.0f, 6, MAT_CLIP);
    }
}
```

## Crates, pillars, wall panels, an arch and lamp posts
Built things are drawn in a `Frame3` (a place and a turn: `frame3_yaw`). A lamp post returns its light, which the game
adds to the scene's point lights. The solid round each is the level's business (an invisible clip brush), not the prop's.
<!-- from: halls/game/scene_draw.c -->
```c
static bool draw_built(Depth3 *d, const LevelThing *t, Depth3Light *lamp)
{
    const Frame3 f = frame3_yaw(t->pos, t->yaw);
    switch (t->type) {
    case THING_CRATE: {
        Props3Crate c = props3_crate_default();
        if (t->size > 0.0f) c.half = vec3(t->size * 0.5f, t->size * 0.5f, t->size * 0.5f);
        props3_crate(d, &f, &c);
        return false;
    }
    case THING_PILLAR: {
        Props3Pillar p = props3_pillar_default();
        p.height = 4.0f;
        props3_pillar(d, &f, &p);
        return false;
    }
    case THING_PANEL: {
        const Props3Panel p = props3_panel_default();
        props3_wall_panel(d, &f, &p);
        return false;
    }
    case THING_ARCH: {
        const Props3Arch a = props3_arch_default();
        props3_arch(d, &f, &a);
        return false;
    }
    case THING_LAMP: {
        const Props3Lamp l = props3_lamp_default();
        *lamp = props3_lamp_post(d, t->pos, t->yaw, &l);
        return true;
    }
    default: return false;
    }
}
```

## Doors and keys
`systems/doors3d.h` keeps a pool of doors, each a mover (a brush that slides by an offset) with an optional key. Keys are a
small bit set (`Keys3`: `keys3_with`, `keys3_has`). Each tick the game lists the bodies near doors (the player with its
keys, every walker), `doors3_tick` opens a door for a body that may pass, holds it, never closes it on anyone, and hands
back events. A door is added with its closed box, how far it slides, its key (0: none) and a material:
<!-- from: halls/game/level.c -->
```c
    /* The doors: slabs filling the doorways, thinner than the walls. */
    (void)doors3_add(doors, vec3(-DOOR_W, 0.0f, -12.1f), vec3(DOOR_W, DOOR_H, -11.9f), vec3(0, DOOR_H - 0.1f, 0), 0, MAT_DOOR);
    (void)doors3_add(doors, vec3(-DOOR_W, 0.0f, 1.9f), vec3(DOOR_W, DOOR_H, 2.1f), vec3(DOOR_W * 2.0f - 0.1f, 0, 0),
                     LEVEL_RED_KEY, MAT_DOOR);
```

The bodies, the tick, and the events through the game's table (below, "The engine's events as the game's"):
<!-- from: halls/game/combat.c -->
```c
void combat_doors(World *w, float dt)
{
    Door3Body bodies[1 + WALKERS3_MAX];   /* the player and every walker: on the stack, rebuilt each tick */
    int n = 0;
    const Player *p = &w->player;
    if (p->alive) {
        const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
        bodies[n++] = (Door3Body){ vec3_sub(c, h), vec3_add(c, h), p->keys, DOOR3_BODY_OPENS | DOOR3_BODY_TOLD, -1 };
    }
    const Walker3World ww = world_walker_world(w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        if (!m->active) continue;
        Door3Body *b = &bodies[n++];
        walkers3_box(&w->walkers, &ww, i, &b->lo, &b->hi);
        b->keys = 0;
        b->flags = walker3_alive(m) ? DOOR3_BODY_OPENS : 0;   /* a body lying in a doorway only holds it open */
        b->id = i;
    }
    doors3_tick(&w->doors, bodies, n, dt);
    const Events3Map map = engine_events(w);
    (void)events3_doors(&map, &w->doors);
}
```

Drawn between ticks with the slab where it was and where it is going:
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_doors(Depth3 *d, const World *w, float alpha, float time)
{
    for (int k = 0; k < w->doors.count; k++) {
        const Door3 *door = &w->doors.doors[k];
        const Vec3 offset = mover3_slide_offset(door->slide, doors3_open_between(&w->doors, k, alpha));
        Vec3 h;
        const Frame3 f = props3_door_frame(door->mover.shape.mins, door->mover.shape.maxs, offset, &h);
        /* A door a link holds shut (the closet's, until its switch) reads as locked: red, no key opens it. */
        const bool shut = door->held == DOOR3_HELD_SHUT, locked = door->key != 0 || shut;
        Props3Door p = props3_door_default(level_key_color(shut ? LEVEL_RED_KEY : door->key), locked);
        p.strip_glow = props3_door_strip_glow(locked, !shut && keys3_has(w->player.keys, door->key), time);
        props3_door(d, &f, h, &p);
    }
}
```

## Pickups: health, ammo and keys
`systems/pickups3d.h` is a pool of things lying about. The game adds them with a kind and an amount of its own
(`pickups3_add`); each tick `pickups3_collect` tests a body's box and asks the game's callback whether that body wants
the thing (full health: no), so the pool knows no game rules; the callback is given the pickup's index too, for a game
that keeps a note of its own for each one (a dropped item the body still stands on). `pickups3_take` and
`pickups3_remove` act on one pickup by index, and the slot of a pickup gone for good is handed to the next one added, so
a pool of dropped and taken things never fills. Taken pickups come back as events.
<!-- from: halls/game/combat.c -->
```c
/* The pool asks: does the player take it? Yes when it does something. */
static bool want_pickup(void *user, int body, int pickup, int kind, int amount)
{
    World *w = user;
    Player *p = &w->player;
    (void)body;
    (void)pickup;   /* (a game that keeps a note for each pickup reads it here) */
    const int health_max = (int)((float)tune.player_health * ship_def(w->ship)->health);
    switch (kind) {
    case PICKUP_HEALTH:
        if (p->health >= health_max) return false;
        p->health = SDL_min(health_max, p->health + amount);
        break;
    case PICKUP_AMMO:
        if (p->ammo >= tune.ammo_max) return false;
        p->ammo = SDL_min(tune.ammo_max, p->ammo + amount);
        break;
    case PICKUP_KEY:
        p->keys = keys3_with(p->keys, amount);
        w->message = MSG_GOT_KEY;
        w->message_age = 0.0f;
        break;
    default: return false;
    }
    p->pickup_flash = 1.0f;
    return true;
}

void combat_pickups(World *w, float dt)
{
    pickups3_tick(&w->pickups, dt);
    const Player *p = &w->player;
    if (!p->alive) return;
    const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
    (void)pickups3_collect(&w->pickups, 0, c, h, want_pickup, w);
    const Events3Map map = engine_events(w);
    (void)events3_pickups(&map, &w->pickups);
}
```

They bob and spin as they are drawn:
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_pickups(Depth3 *d, const World *w, float time)
{
    const Props3Health health = props3_health_default();
    const Props3Ammo ammo = props3_ammo_default();
    const Props3Keycard card = props3_keycard_default();
    for (int i = 0; i < w->pickups.count; i++) {
        if (!pickups3_present(&w->pickups, i)) continue;
        const Pickup3 *p = &w->pickups.items[i];
        if (p->kind == PICKUP_KEY) {
            props3_keycard(d, p->pos, level_key_color(p->amount), time, &card);
            continue;
        }
        const Frame3 f = props3_pickup_frame(p->pos, pickups3_bob(&w->pickups, i, time), pickups3_spin(&w->pickups, i, time));
        if (p->kind == PICKUP_HEALTH) props3_health(d, &f, &health);
        else props3_ammo(d, &f, &ammo);
    }
}
```

## Explosive barrels
`systems/hazards3d.h` keeps barrels that are solid in traces (`hazards3_trace_box`), take damage (`hazards3_hurt`), burn a
fuse and blow up, setting off their neighbours in an order that does not depend on the pool's. The damage is the game's:
`hazards3_tick` calls back for each blast, and the game hurts what is in reach (`hazards3_damage_to_box`, sheltered by walls
through `hazards3_reaches`).
<!-- from: halls/game/combat.c -->
```c
/* A blast's damage: every walker and the player in reach, sheltered by walls. */
static void blast_cb(void *user, const Blast3 *b)
{
    World *w = user;
    const Hazards3World hw = { w, open_cb, NULL };
    const Walker3World ww = world_walker_world(w);
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&w->walkers.items[i])) continue;
        Vec3 lo, hi;
        walkers3_box(&w->walkers, &ww, i, &lo, &hi);
        const int amount = hazards3_damage_to_box(b, lo, hi);
        if (amount <= 0 || !hazards3_reaches(&hw, b->pos, lo, hi)) continue;
        const Vec3 away = vec3_normalise(vec3(lo.x + hi.x - 2.0f * b->pos.x, 0, lo.z + hi.z - 2.0f * b->pos.z), vec3(0, 0, 1));
        if (walkers3_hurt(&w->walkers, i, amount, away)) walker_killed(w, i);
    }
    Player *p = &w->player;
    if (!p->alive) return;
    const Vec3 c = pmove3_centre(&w->move, p->body.pos, p->body.crouched), h = pmove3_half(&w->move, p->body.crouched);
    const int amount = hazards3_damage_to_box(b, vec3_sub(c, h), vec3_add(c, h));
    if (amount <= 0 || !hazards3_reaches(&hw, b->pos, vec3_sub(c, h), vec3_add(c, h))) return;
    const Vec3 dir = vec3_normalise(vec3_add(vec3_sub(c, b->pos), vec3(0, 0.5f, 0)), vec3(0, 1, 0));
    p->body.vel = vec3_add(p->body.vel, vec3_scale(dir, tune.blast_push * (float)amount / SDL_max(b->damage, 1.0f)));
    combat_hurt_player(w, amount, b->pos);
}
```

The tick, and its events through the game's table (a blast's act, below, gives the light, the score and the shake):
<!-- from: halls/game/combat.c -->
```c
void combat_hazards(World *w, float dt)
{
    const Hazards3World hw = { w, open_cb, blast_cb };
    hazards3_tick(&w->hazards, &hw, dt);
    const Events3Map map = engine_events(w);
    (void)events3_hazards(&map, &w->hazards);
}
```

Drawn plain or hazard-striped, flickering while lit:
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_barrels(Depth3 *d, const World *w)
{
    for (int i = 0; i < w->hazards.count; i++) {
        const Barrel3 *b = &w->hazards.barrels[i];
        if (!b->active) continue;
        Props3Barrel look = props3_barrel_default(b->kind == 1);
        look.hurt = b->hurt_flash;
        if (b->lit) look.hurt = SDL_max(look.hurt, 0.5f + 0.5f * SDL_sinf(w->time * 40.0f));   /* a lit fuse flickers */
        const Frame3 f = frame3_yaw(b->pos, (float)i * 0.7f);
        props3_barrel(d, &f, &look);
    }
}
```

## Walkers: monsters that wander, chase and attack
`systems/walker3d.h` is a pool of walking monsters (idle, wander, chase, attack, hurt, dead), moved by `pmove3d.h` through
the game's trace and finding their way on the walking map. Each kind's numbers are a `Walker3Config`
(`walker3_config_default`, then the tuning file's). Each walker's randomness is its own, from the seed given at spawn.
A kind with `fire_range` above 0 is RANGED: its attack is a `WALKER3_EV_FIRE` (the muzzle and the aim; the game sends the shot) and, with
`keep_distance` and `retreat_speed`, it walks backwards from a target that is too near. A hit box longer than it is wide is `box_half_x`,
`box_half_z` and `box_offset_x`, `box_offset_z`; the box turns with the walker. `Walker3.walk` is the legs' phase, and runs back when the body does.
<!-- from: halls/game/world.c -->
```c
/* The walkers' numbers by kind, from the tuning file (0 a shambler, 1 a hound). */
static void walker_kinds(Walkers3 *ws)
{
    for (int k = 0; k < 2; k++) {
        Walker3Config c = walker3_config_default();
        c.health = tune.walker_health[k];
        c.speed = tune.walker_speed[k];
        c.damage = tune.walker_damage[k];
        c.reach = tune.walker_reach[k];
        c.windup = tune.walker_windup[k];
        c.sight_range = tune.walker_sight[k];
        c.eye_height = k == 0 ? 1.55f : 0.7f;
        ws->kinds[k] = c;
    }
}
```

The walkers see the world through a `Walker3World`: the trace, the bodies' numbers, the map and a line-of-sight callback.
The `user` pointer is handed back to the callbacks:
<!-- from: halls/game/world.c -->
```c
/* The callbacks the engine's systems ask through ('user' is the World). */
static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    world_trace(user, start, end, half, out);
}

static bool sees_cb(void *user, Vec3 eye, Vec3 target)
{
    return world_open_line(user, eye, target);
}

Walker3World world_walker_world(const World *w)
{
    /* The callbacks only read the World; the cast drops 'const' for the user pointer the engine hands back. */
    World *u = (World *)w;
    return (Walker3World){ .move = { trace_cb, u }, .tuning = &w->move, .nav = &u->nav, .user = u, .sees = sees_cb };
}
```

Each tick they think and walk, are kept apart, and report their blows:
<!-- from: halls/game/combat.c -->
```c
void combat_walkers(World *w, float dt)
{
    const Walker3World ww = world_walker_world(w);
    nav3d_budget(&w->nav, tune.nav_budget);
    walkers3_tick(&w->walkers, &ww, w->player.body.pos, w->player.alive, dt);
    walkers3_separate(&w->walkers, &ww, w->player.alive ? &w->player.body : NULL);
    const Events3Map map = engine_events(w);
    (void)events3_walkers(&map, &w->walkers);
}
```

## The engine's events as the game's
Each system of the world toolset hands back a list of what happened this tick; `systems/events3d.h` turns those lists into the
game's own events (`game/events.def`) through a table, one row an engine event: the system, its kind, a type to match
(`EVENTS3_ANY` for all), the game's event (`EVENTS3_NONE`: none), where its value comes from, and an optional act, the
game's rule for it, run first. Every matching row is used, in the table's order. A game calls `events3_doors`,
`events3_pickups`, `events3_hazards` or `events3_walkers` once right after that system's tick.
<!-- from: halls/game/combat.c -->
```c
/* engine event -> game event (the value of a pickup's is its kind). */
static const Events3Row ENGINE_EVENTS[] = {
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     EVENTS3_ANY,   EVENTS3_NONE,       EVENTS3_VALUE_ZERO,   act_score_pickup },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_KEY,    EVT_KEY_TAKEN,      EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_HEALTH, EVT_PICKUP_TAKEN,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_PICKUPS, PICKUP3_EV_TAKEN,     PICKUP_AMMO,   EVT_PICKUP_TAKEN,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_DOORS,   DOOR3_EV_OPENED,      EVENTS3_ANY,   EVT_DOOR_OPENED,    EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_DOORS,   DOOR3_EV_LOCKED_BUMP, EVENTS3_ANY,   EVT_DOOR_LOCKED,    EVENTS3_VALUE_TYPE,   act_locked },
    { EVENTS3_WALKERS, WALKER3_EV_HIT,       EVENTS3_ANY,   EVENTS3_NONE,       EVENTS3_VALUE_AMOUNT, act_blow },
    { EVENTS3_WALKERS, WALKER3_EV_SPOTTED,   EVENTS3_ANY,   EVT_WALKER_SPOTTED, EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_WALKERS, WALKER3_EV_SWING,     EVENTS3_ANY,   EVT_WALKER_SWING,   EVENTS3_VALUE_TYPE,   NULL },
    { EVENTS3_HAZARDS, HAZARD3_EV_BLAST,     EVENTS3_ANY,   EVT_BARREL_BLAST,   EVENTS3_VALUE_ZERO,   act_blast },
};
```

An act is a plain function; it returns the value to emit (a blast's is its distance from the player):
<!-- from: halls/game/combat.c -->
```c
/* A blast: its light, the score and the shake; the game event's value is its distance in metres. */
static int act_blast(void *user, const Events3Event *ev, int value)
{
    World *w = user;
    const Blast3 *b = &ev->hazard->blast;   /* borrowed: points into the hazards' event list */
    (void)value;
    w->flashes[w->next_flash] = (BlastFlash){ true, b->pos, b->radius, 0.0f };
    w->next_flash = (w->next_flash + 1) % FLASH_MAX;
    combat_add_score(w, tune.score_barrel, b->pos);
    const float dist = vec3_length(vec3_sub(b->pos, w->player.body.pos));
    shake_add(&w->shake, tune.trauma_blast * SDL_clamp(1.0f - dist / 25.0f, 0.0f, 1.0f), 1.0f);
    return (int)dist;
}
```

The map is a small value made where it is used, naming the table, the game's emit and the World:
<!-- from: halls/game/combat.c -->
```c
static void emit_cb(void *user, int event, int value, Vec3 at) { world_emit(user, (EventType)event, value, at); }

static Events3Map engine_events(World *w)
{
    return (Events3Map){ ENGINE_EVENTS, (int)SDL_arraysize(ENGINE_EVENTS), emit_cb, w };
}
```

## Walking figures and their poses
The rigs `props3_humanoid` and `props3_quadruped` are posed by the walker's state: `props3_pose_walk`,
`props3_pose_attack`, `props3_pose_hurt`, `props3_pose_dead` (they mix); the hound's `Props3QuadPose` has the same makers,
`props3_quad_pose_walk`, `_attack`, `_hurt`, `_dead` and `_mix`, or is filled directly as halls does here. The stride
follows the body's speed, so the feet do not slide. The colours are the game's.
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_walker(Depth3 *d, const World *w, const Walker3 *m, float alpha)
{
    const Walker3Config *c = &w->walkers.kinds[SDL_clamp(m->kind, 0, WALKERS3_KINDS - 1)];
    const Vec3 pos = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
    const float yaw = m->body.prev_yaw + angle_delta(m->body.prev_yaw, m->body.yaw) * alpha;
    const float phase = m->prev_walk + (m->walk - m->prev_walk) * alpha;
    const float stride = SDL_clamp(pmove3_ground_speed(&m->body) / SDL_max(c->speed, 0.1f), 0.0f, 1.0f);
    const float t = m->state_time + alpha * GAME_TICK_DT;
    const Frame3 root = frame3_yaw(pos, yaw);
    const float attack_len = SDL_max(c->windup + c->recover, 0.01f);
    if (m->kind == 1) {
        Props3Quadruped q = props3_quadruped_default();
        q.body = (Paint){ { 0.30f, 0.26f, 0.30f, 1 }, 0 };
        q.eyes = (Paint){ { 1.0f, 0.3f, 0.2f, 1 }, 3.0f };
        q.hurt = m->hurt_flash;
        Props3QuadPose p = { .phase = phase, .stride = stride };
        if (m->state == WALKER3_ATTACK) p.lunge = SDL_sinf(SDL_PI_F * SDL_clamp(t / attack_len, 0.0f, 1.0f));
        if (m->state == WALKER3_DEAD) p.fall = SDL_clamp(t / 0.5f, 0.0f, 1.0f);
        props3_quadruped(d, &root, &q, &p);
        return;
    }
    Props3Humanoid h = props3_humanoid_default();   /* a shambler: grey-green, stooped, its arms out ahead */
    h.skin = (Paint){ { 0.46f, 0.56f, 0.44f, 1 }, 0 };
    h.shirt = (Paint){ { 0.22f, 0.20f, 0.24f, 1 }, 0 };
    h.eyes = (Paint){ { 1.0f, 0.85f, 0.35f, 1 }, 2.5f };
    h.hunch = 0.35f;
    h.reach = m->state == WALKER3_DEAD ? 0.0f : -1.2f;
    h.glow = 0.12f;
    h.hurt = m->hurt_flash;
    Props3Pose p;
    switch (m->state) {
    case WALKER3_ATTACK: p = props3_pose_attack(phase, t / attack_len, c->windup / attack_len); break;
    case WALKER3_HURT:   p = props3_pose_hurt(phase, t / SDL_max(c->hurt_time, 0.01f)); break;
    case WALKER3_DEAD:   p = props3_pose_dead(phase, t / 1.0f); break;
    case WALKER3_IDLE:   p = props3_pose_walk(w->time * 2.0f + (float)m->kind, 0.0f); break;
    case WALKER3_WANDER:
    case WALKER3_CHASE:
    default:             p = props3_pose_walk(phase, stride); break;
    }
    Props3Limbs limbs;                               /* every part's frame, to hang the torch on */
    props3_humanoid_limbs(d, &root, &h, &p, &limbs);
    const Frame3 *hand = &limbs.f[PROPS3_LIMB_HAND_R];
    draw_torch(d, hand, 0.5f + 0.5f * SDL_sinf(w->time * 23.0f + (float)m->kind));
}
```

The shambler's torch is drawn in its right hand's frame, which `props3_humanoid_limbs` handed back with the rest of
the rig's (`Props3Limbs`), so it swings, strikes and falls with the arm:
<!-- from: halls/game/scene_draw.c -->
```c
static void draw_torch(Depth3 *d, const Frame3 *hand, float flicker)
{
    const Frame3 grip = frame3_move(*hand, vec3(0, -0.06f, 0));   /* the middle of the fist */
    shape_box_in(d, &grip, vec3(0, 0, 0.05f), vec3(0.016f, 0.016f, 0.17f), (Paint){ { 0.30f, 0.20f, 0.12f, 1 }, 0.05f });
    shape_box_in(d, &grip, vec3(0, 0, 0.25f), vec3(0.04f, 0.04f, 0.05f), (Paint){ { 1.0f, 0.55f, 0.15f, 1 }, 2.0f + flicker });
    shape_box_in(d, &grip, vec3(0, 0, 0.31f), vec3(0.022f, 0.022f, 0.04f), (Paint){ { 1.0f, 0.85f, 0.4f, 1 }, 3.0f + flicker });
}
```

## The walking map
`systems/nav3d.h` builds, from the level, a map of where a box-shaped body can stand and step. The game answers its
questions through callbacks (`Nav3dWorld`: a trace, the floors under a point, the barriers such as locked doors) and gives
it the area and the body's size (`Nav3dConfig`). Build it with the level; each tick `nav3d_budget` limits the search work.
<!-- from: halls/game/world.c -->
```c
    Nav3dConfig nc = nav3d_config_default();
    nc.lo_x = -17.0f;
    nc.lo_z = -29.0f;
    nc.hi_x = 17.0f;
    nc.hi_z = 29.0f;
    nc.half = pmove3_half(&w->move, false);
    nc.step_height = w->move.step_height;
    const Nav3dWorld nw = world_nav_world(w);
    nav3d_build(&w->nav, &nc, &nw);
```

The callbacks answer from the level's brushes alone:
<!-- from: halls/game/world.c -->
```c
/* The walking map's questions, answered from the level's brushes and the lifts at every stop (doors open;
 * a locked door, and a lift's stop it is away from, are barriers). */
static void nav_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    const World *w = user;
    Trace3 t;
    brush3_trace_begin(&t);
    level_trace_brushes(&w->level, start, end, half, &t);
    lifts3_trace_stops(&w->lifts, &t, HIT_LIFTS, start, end, half);   /* every stop's top is a floor of the map */
    brush3_trace_finish(&t, start, end);
    *out = (Nav3dTrace){ t.fraction, t.start_solid, t.end, t.normal };
}

static int nav_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    const World *w = user;
    const int n = level_floors(&w->level, x, z, min_normal_y, tops, max);
    return n + lifts3_floors(&w->lifts, x, z, tops + n, max - n);   /* a lift's top at every stop: a node at each */
}

static bool nav_barrier(void *user, int i, Vec3 *lo, Vec3 *hi)
{
    const World *w = user;
    if (i < w->doors.count) return doors3_barrier(&w->doors, i, lo, hi);
    return lifts3_barrier(&w->lifts, i - w->doors.count, lo, hi);   /* a lift's stop it is away from */
}
```

## Starting a level: the pools filled from a list of things
The level is a list of things (a type, a place, a kind, a seed); starting it turns each into an entry in the right pool.
<!-- from: halls/game/world.c -->
```c
/* The halls fresh: the level, its doors, pickups, barrels, walkers and map. */
static void start_level(World *w)
{
    level_build(&w->level, &w->doors);
    char error[256];   /* a level mistake's message (systems/level3d_text.h: LEVEL3_ERROR_SIZE) */
    if (!level_text_load(w, error, sizeof error)) SDL_Log("halls: %s", error);   /* the halls' tests catch it */
    w->doors.cfg = (Doors3Config){ tune.door_speed, tune.door_hold_time, tune.door_trigger_range, tune.door_lock_range };
    Pickups3Config pc = pickups3_config_default();
    pc.radius = tune.pickup_radius;
    pickups3_init(&w->pickups, &pc);
    Hazards3Config hc = hazards3_config_default();
    hc.health = tune.barrel_health;
    hc.blast_radius = tune.blast_radius;
    hc.blast_damage = tune.blast_damage;
    hc.chain_delay = tune.chain_delay;
    hazards3_init(&w->hazards, &hc);
    walkers3_init(&w->walkers, NULL);
    walker_kinds(&w->walkers);
    for (int i = 0; i < w->level.thing_count; i++) {
        const LevelThing *t = &w->level.things[i];
        switch (t->type) {
        case THING_HEALTH: (void)pickups3_add(&w->pickups, PICKUP_HEALTH, tune.health_pickup, t->pos, 0.0f); break;
        case THING_AMMO:   (void)pickups3_add(&w->pickups, PICKUP_AMMO, tune.ammo_pickup, t->pos, 0.0f); break;
        case THING_KEY:    (void)pickups3_add(&w->pickups, PICKUP_KEY, t->kind, t->pos, 0.0f); break;
        case THING_BARREL: (void)hazards3_add(&w->hazards, t->pos, t->kind); break;
        case THING_WALKER:
            (void)walkers3_spawn(&w->walkers, t->kind, t->pos, t->yaw, w->seed ^ ((Uint64)t->seed * 7919u), &w->move);
            break;
        default: break;
        }
    }
```

## A hitscan gun
A shot is a line from the eye along the view: the trace stops at the first wall, door or barrel, and `ray3_aabb`
(`physics/collide3d.h`) finds the nearest walker closer than that.
<!-- from: halls/game/combat.c -->
```c
/* The nearest walker the shot's line a -> a + dir * len meets: its index and distance, -1 none. */
static int walker_on_line(const World *w, Vec3 a, Vec3 dir, float len, float *dist)
{
    const Walker3World ww = world_walker_world(w);
    int best = -1;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        if (!walker3_alive(&w->walkers.items[i])) continue;
        Aabb3 box;
        walkers3_box(&w->walkers, &ww, i, &box.min, &box.max);
        if (w->walkers.items[i].kind == 1) box.max.y = box.min.y + 0.9f;   /* a hound is low */
        Hit3 hit;
        if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t >= 0.0f && hit.t < len) {
            len = hit.t;
            best = i;
        }
    }
    *dist = len;
    return best;
}
```

## A gun in hand, tracers and fireballs
`render3d/shape3d.h` draws posed solids: `frame3_axes` builds a frame from the view's axes (`basis3_from_yaw_pitch_roll`), and
`shape_box_in` puts boxes in it. A `Paint` is a colour and a glow. `shape_streak` draws a tracer facing the eye,
`shape_veil` a soft fireball.
<!-- from: halls/game/scene_draw.c -->
```c
void scene_draw_gun(Depth3 *d, const World *w, Vec3 eye, float yaw, float pitch)
{
    if (!w->player.alive) return;
    const Basis3 view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   /* the gun stays where the camera looks */
    const Vec3 fwd = view.forward, right = view.right, up = view.up;
    const float kick = w->shot_age < 0.1f ? (0.1f - w->shot_age) * 0.6f : 0.0f;
    const Vec3 at = vec3_add(eye, vec3_add(vec3_scale(right, 0.16f), vec3_add(vec3_scale(up, -0.15f), vec3_scale(fwd, 0.42f - kick))));
    const Frame3 f = frame3_axes(at, right, up, fwd);
    shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.018f, 0.024f, 0.13f), (Paint){ { 0.16f, 0.17f, 0.19f, 1 }, 0.05f });
    shape_box_in(d, &f, vec3(0, -0.04f, -0.06f), vec3(0.012f, 0.035f, 0.016f), (Paint){ { 0.12f, 0.12f, 0.13f, 1 }, 0 });
    shape_box_in(d, &f, vec3(0, 0.026f, 0.01f), vec3(0.006f, 0.004f, 0.1f), (Paint){ { 0.3f, 0.9f, 1.0f, 1 }, 0.9f });
}
```

## The HUD over the lit pass
The HUD is drawn after `depth3_end`, through the 2D batch, in the screen's 1920 x 1080 units. `hud_size` gives the text
size, grown when the player chose the large HUD (`ui/hud.h`).
<!-- from: halls/game/hud_draw.c -->
```c
void hud_draw(const World *w, Renderer *r)
{
    const float size = hud_size(r, tune.hud_text_size, tune.hud_large_scale);
    if (w->player.hurt_flash > 0.0f) {   /* a red veil over the edges after a hit */
        const float a = 0.35f * w->player.hurt_flash;
        const float t = 70.0f;
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, t * 0.5f), (float)GAME_WIDTH, t, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT - t * 0.5f), (float)GAME_WIDTH, t, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2(t * 0.5f, (float)GAME_HEIGHT * 0.5f), t, (float)GAME_HEIGHT, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2((float)GAME_WIDTH - t * 0.5f, (float)GAME_HEIGHT * 0.5f), t, (float)GAME_HEIGHT, (Color){ 0.8f, 0.05f, 0.02f, a });
    }
    if (w->player.alive && w->phase == PHASE_PLAYING) crosshair(r);
    top_strip(w, r, size);
    vitals(w, r, size);
    messages(w, r, size);
}
```

## A demo bot in first person
The bot fills an `Input` as a player would: it turns with `mouse_dx` (so the rules cannot tell it from a mouse), walks
with the move axis and fires when it is on target. It keeps no state of its own: everything comes from the World, so the
same World always gets the same input and a demo replays.
<!-- from: halls/game/demo_bot.c -->
```c
void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)
{
    (void)player;   /* one player */
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->was_down[a] = in->down[a];
        in->down[a] = false;
    }
    in->mouse_dx = in->mouse_dy = 0.0f;
    for (int a = 0; a <= AXIS_COUNT; a++) in->axis[a] = 0.0f;
    if (w->phase == PHASE_GAME_OVER) {
        in->down[ACTION_FIRE] = (tick % 30) == 0;
    } else if (w->player.alive && w->phase == PHASE_PLAYING) {
        const PmoveBody *b = &w->player.body;
        const Vec3 eye = vec3_add(b->pos, vec3(0, b->eye, 0));
        Vec3 target;
        const bool fight = pick_target(w, eye, &target);
        const Vec3 goal = fight ? target : next_point(w);
        const float want_yaw = SDL_atan2f(goal.x - eye.x, goal.z - eye.z);
        const float err = angle_delta(b->yaw, want_yaw);
        const float want_pitch = fight ? -SDL_atan2f(target.y - eye.y, flat_dist(target, eye)) : 0.0f;
        /* It turns as a mouse would: up to TURN_STEP radians a tick, towards where it wants to look. */
        in->mouse_dx = clampf(err, -TURN_STEP, TURN_STEP) / SDL_max(tune.mouse_turn, 1e-5f);
        in->mouse_dy = clampf(want_pitch - b->pitch, -TURN_STEP, TURN_STEP) / SDL_max(tune.mouse_turn, 1e-5f);
        const bool close_fight = fight && flat_dist(target, eye) < 5.0f;
        if (!close_fight && SDL_fabsf(err) < 0.7f) in->axis[AXIS_MOVE_Y] = -1.0f;   /* forward */
        if (close_fight) in->axis[AXIS_MOVE_Y] = 0.6f;                              /* back off a little */
        in->down[ACTION_FIRE] = fight && SDL_fabsf(err) < AIM_OK && SDL_fabsf(want_pitch - b->pitch) < 0.12f;
        /* Hardly moving while it wants to: a hop, now and then, gets it over a lip or round a body. */
        if (in->axis[AXIS_MOVE_Y] < 0.0f && pmove3_ground_speed(b) < 0.5f && (tick % 90) < 3) in->down[ACTION_JUMP] = true;
    }
    in->move_x = in->axis[AXIS_MOVE_X];
    in->move_y = in->axis[AXIS_MOVE_Y];
    for (int a = 0; a < ACTION_COUNT; a++) in->pressed[a] = in->down[a] && !in->was_down[a];
}
```
