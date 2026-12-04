# 3D recipes: views, meshes, collisions and lands

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For the 3D pieces a lit game shares with a **projected** one (views, meshes, the painter, clipping,
lands, sky, a chase camera, a radar, collisions, orientation, homing, fog); the projected kind itself lives on in PerDia Arcade Engine. The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md).

[The 3D quick start](3d-quick-start.md) is the short route to a first-person game; these are the parts. How many
vertices a frame holds is in `render/renderer.h` (`renderer_stats`), and screen shake for a 3D eye in `render3d/shake3d.h`.

**A world in 3D perspective** (`render3d/`). The renderer is 2D with no depth buffer, so a 3D scene is projected by the game
and drawn far to near (as PerDia Arcade Engine's orbit example does):
1. Each frame, make a `View3` with `view3_init` (where the eye is, its yaw and pitch, the field of view). Work the eye out
   from the interpolated place of what it follows, so motion stays smooth.
2. Put everything that might show in a `Painter3` (keep it `static`: it is big): `painter3_add(&p, view3_depth(&v, where),
   KIND, index)` for each, skipping what `view3_sphere_visible` rules out. Give a thing that stands on something a slightly
   smaller depth than what it stands on, so it is drawn after it.
3. `painter3_sort`, then draw the items in order: project points with `view3_project` and draw with `renderer_triangle` and
   `renderer_line`; for objects, describe them once as a `Mesh3` (`static const` tables of points, lines and faces) and
   `mesh3_draw` them with a `Mesh3Style` (a palette, a line width, a brightness for fog, a light).

**Pictures in a 3D world** (deprecated for 3D games (engine 0.32): draw vector shapes and meshes; a better 3D picture path may come later. Sprites and pictures are for 2D games; nothing is removed, so a 3D game that
uses them keeps working). Put the scene's pictures in ONE atlas image (a grid of cells, one of them pure white) listed in
`game/art.def`. Before drawing the sorted scene, `renderer_set_atlas(r, atlas, white_u, white_v)` (the middle of the white
cell); then a surface is `renderer_textured_triangle` with the cell's texture coordinates, a tree or a post is
`billboard3_draw`, and the neon lines and fills drawn between them share the same draw run. `renderer_set_atlas(r, NULL,
0, 0)` before the HUD. Keep the vector drawing for when `art_get` returns NULL (no file, or GRAPHICS set to VECTOR).

**A GPU pass of your own: a depth buffer, your own shaders** (engine 0.26). The renderer draws 2D triangles in order;
a game that needs more (a depth buffer for rooms seen from inside, lighting per pixel) can record its OWN passes on the
frame's command buffer. In `world_draw`, between the engine's begin and end of the frame, `r->cmd` is open and no render
pass is running: begin a copy pass and a render pass of your own on it, into a texture of your own in `POSTFX_HDR_FORMAT`
(sized from `r->scene_width`), then hand that texture to the batch with `renderer_sprite` over the whole 1920 x 1080: the
bloom and tone mapping apply to it, and the HUD drawn after lies on top. Skip it when `r->collecting` (the drawing tests
have no GPU). List your GLSL files in `game.cmake`, `set(PERDIA_GAME_SHADERS game/shaders/mine.vert game/shaders/mine.frag)`:
they are compiled into the game's `shaders/` folder beside the engine's, so `shader_load(gpu, "mine.vert.spv", ...)` finds
them (a name of the engine's own is refused). Make your GPU objects on the first frame and release them in a function
named by `#define GAME_GPU_SHUTDOWN my_gpu_shutdown` in `game/game_info.h` (`void my_gpu_shutdown(struct SDL_GPUDevice *gpu)`):
the engine calls it at shutdown once the GPU is idle, before it destroys the device. The engine's own lit pass
(`src/render3d/depth3d.c`) is built this way: a depth-buffered, lit 3D pass.

**Things that reach past the camera (first-person views).** `view3_project` refuses a point nearer than the near plane,
and `mesh3_draw` then draws nothing. For long walls, floors and anything the camera can stand inside, include
`render3d/clip3d.h`: draw world lines with `view3_line(r, &view, a, b, width, colour)`, fills with
`view3_triangle(r, &view, a, b, c, colour)`, pictures with `view3_textured_triangle(r, &view, &tex, a, b, c, ta, tb, tc,
tint)`, and swap `mesh3_draw` for `mesh3_draw_clipped` (the same arguments). Each of the three `view3_` calls returns
false when nothing was in front. For your own drawing, `view3_clip_triangle(&view, corners, uvs, out)` returns 0, 3 or 4
corners described from the camera; put each on the screen with `view3_project_camera`, and draw four corners as
`out[0] out[1] out[2]` and `out[0] out[2] out[3]`. Sort by the depth of the unclipped shape, as before. Keep `near` well
above zero (a point on the plane is magnified by `focal / near`).

**A thing that banks, loops or tumbles** (`render3d/orient3d.h`, `render3d/mesh3d_oriented.h`).
1. Keep a `Quat` in the thing's state, starting from `quat_identity()` or `quat_from_yaw_pitch_roll(yaw, pitch, roll)`
   (yaw 0 north, a quarter turn east; pitch positive nose down; roll positive banking right).
2. In the tick, turn it about its own axes by multiplying on the right, then normalise:
   `q = quat_normalise(quat_mul(q, quat_from_axis_angle(vec3(0, 0, 1), -roll_rate * dt)));` (about its own +z a negative
   angle banks right; about +x a positive angle drops the nose; about +y a positive angle turns right). To ease towards
   a target use `quat_nlerp(q, target, k)`.
3. To draw: `const Basis3 b = quat_to_basis(q);` then `mesh3_draw_oriented(r, &view, &MESH, pos, scale, &b, &style)` with
   a `Mesh3OrientedStyle style = { .base = { .palette = ..., .line_width = ..., .brightness = 1.0f } }`. `b.forward` is
   also the direction to thrust or fire along.
4. For a closed shape, list every face's corners clockwise as seen from outside and set `.cull_back = true`: the far
   side is not drawn. `.light_one_side = true` then leaves faces turned from the light at the ambient level.
5. A camera that rolls with the craft: each frame `view3r_init(&cam, eye, &b, fov, screen, centre, near)` (or
   `view3r_init_angles`), project with `view3r_project`, draw meshes with `mesh3_draw_oriented_roll`, and pass
   `&cam.base` where a `View3` is asked for (the painter's depths and the particles sort correctly). Draw upright pictures with
   `billboard3_draw_roll(r, &cam, tex, base, width, height, uv0, uv1, tint)` (`render3d/billboard.h`): they stand upright
   in the world and lean with the horizon; `billboard3_draw` through `&cam.base` would stand them where the un-rolled
   camera sees them. Through it, draw the walls of anything the camera flies into with `view3r_line` and
   `view3r_triangle` (`render3d/clip3d.h`: the part in front of the near plane is kept) and each particle with
   `particle3_draw_roll` (engine 0.16). PerDia Arcade Engine's `orbit/game/scene_draw.c` does all of it: the station's panels, the dock's
   walls, the foes, the rocks and the effects in one far-to-near list through a camera that banks with the fighter.

**Things that collide in 3D.** Include `physics/collide3d.h`; shapes are values built on the spot and results go into
a local `Hit3` or `Vec3`.
- *Walking into walls and trees (slide):* move, then push out of everything near.
  ```c
  Sphere3 me = { pos, 0.5f };
  me.center = vec3_add(me.center, vec3_scale(vel, dt));
  Vec3 push;
  if (sphere3_resolve_aabb(me, wall, &push)) me.center = vec3_add(me.center, push);
  if (sphere3_resolve_cylinder(me, (Cylinder3){ tree_foot, 0.4f, 6.0f }, &push)) me.center = vec3_add(me.center, push);
  ```
- *Fast things that must not tunnel (shots):* sweep instead of step.
  ```c
  Hit3 hit;
  Vec3 move = vec3_scale(vel, dt);
  if (sweep3_sphere_aabb(shot, move, wall, &hit)) {
      shot.center = vec3_add(shot.center, vec3_scale(move, hit.t));   /* stop at the wall */
      /* bounce: vel -= 2 (vel . n) n;  or slide: collide3_slide(vec3_scale(move, 1 - hit.t), hit.normal) */
  }
  ```
- *Aiming and line of sight:* `ray3_sphere`, `ray3_aabb`, `ray3_triangle`, `ray3_ground((Ray3){ eye, dir }, 0.0f, &hit)`;
  with a `dir` of length 1, `hit.t` is the distance, and the nearest of several hits is the smallest `t`.
- A sweep that starts already touching reports `t = 0`: resolve first, then sweep.

Keep the camera's yaw in the World if the controls depend on it (a chase camera with controls relative to the view): then
the rules stay deterministic and the tests can check it.

**Effects in a 3D world** (`render3d/particle3d.h`). Keep a `Particles3` in the World (its own seed, so effects never
change the rules), call `particles3_update` every tick (with a ground function, sparks die on the land and smoke rests
on it), and spawn with `particles3_explosion / exhaust / motes` or `particle3_spawn`. When drawing, add them to the
same Painter3 as the scene (`particles3_add_to_painter(&ps, &painter, &view, DRAW_FX, 0, alpha)`) and draw each in turn
with `particle3_draw`, passing your fog.

**Falling shots that hit** (`physics/aim3d.h`). Give `aim3_solution` where the shot leaves, the shooter's velocity,
the target's place and velocity and an `Aim3Shot` (speed, gravity, life): it returns the way to point. For a target
lock, keep an `Aim3Lock` in the World (`aim3_lock_clear`), fill an array of `Aim3Candidate` each tick (in a world
that wraps, each at its copy nearest the shooter) and call `aim3_lock_update` with the guns' direction, a cone, a range
and the seconds a lock takes; fire along `aim3_fire_direction(&lock, gun, assist)`. Draw the sight with `ui/reticle.h`:
project `lock.at` through your camera, pick the brackets' half size from `reticle_progress(&lock, need)` (the orbit
example: `lerpf(70, 30, k)`), `reticle_brackets(r, s, half, lock.locked, &style)`, and where
`reticle_lead_point(from, lock.at, lock.aim)` lands, `reticle_lead(r, lead, &style)`. The `ReticleStyle` holds the
colours, the arm share, plain or neon lines, the word under a locked target and the ring. PerDia Arcade Engine's `orbit/game/hud_draw.c`
(`draw_aim`) is the worked example.

**A land of hills, sea and landing pads that wraps round** (`physics/heightmap.h`). Keep a `HeightMap` in the World (256
KB: never on the stack) and fill a `HeightMapShape` from your tuning values (the grid's size, a power of two up to 256;
the tile's width; octaves, base period, roughness and shape power of the noise; the highest height and the sea's share;
the pads' radius, ramp and height; how many outposts and how far apart). `heightmap_generate(&w->land, seed, &shape)` at
the start of a game; ask `heightmap_height_at(&land, x, z)` for the ground under a point, `heightmap_tile_is_sea`,
`heightmap_pad_at` (0 the home pad in the middle, then the outposts) and `heightmap_near_pad`; `heightmap_world_size`
is the width to wrap with (`physics/wrap.h`). Keep what is your game's beside it (which world it is, its colours).
To draw it (`render3d/landdraw.h`): `landdraw_queue(&painter, &land, &view, tiles_ahead, DRAW_TILE)` with the rest of the
scene, then for each DRAW_TILE item `landdraw_tile(r, &land, &view, item->index, my_tile_look, &my_ctx)`. Your
`LandTileStyle` gets the projected `LandTile` (unwrapped i, j; heights; screen corners; depth) and fills a
`LandTileLook` (flat fill or a picture with its uv, an outline), or returns false for a tile lost in the fog;
`landdraw_slope_light` lights it by its slope. `landdraw_ground_quad` lays a shadow on the ground under a craft and
`landdraw_ground_marker` a square and a cross where the shots would land.

**Fog in a 3D scene** (`render3d/fog3d.h`). Write one function of the depth that passes your numbers, and use it for the
scene's brightness and as particle3d's fog: `static float scene_fog(float d) { return fog3_linear(d, tune.fog_start,
tune.fog_end, tune.fog_floor); }` (PerDia Arcade Engine's orbit example), or `fog3_linear_reach(d, reach, start_share, end_share)` with
the land's `landdraw_reach`.

**Trees, rocks or ruins scattered over the land** (`physics/scatter.h`). Fill a `ScatterRules` (four salts of your own,
the density noise's period and edge, the density, the jitter, the steepest slope, the tiles kept clear round pads, an
optional `avoid` callback) and `scatter_plant(spots, MAX, &land, seed, &rules)` into a fixed array of `ScatterSpot` in the
World; hash each spot's tile (`hash_lattice01(seed, salt, spot.i, spot.j)`) for its kind, size and turn. For hits,
`scatter_grid_build(&grid, spots, count, &land, 4, widest_radius)` once, then `scatter_grid_hit(&grid, spots, p, my_solid,
ctx)`: your `ScatterSolid` says whether spot n counts now and gives its cylinder's radius and top. The answer is the
lowest-numbered spot hit, the same as checking every one (`scatter_hit_scan`).

**A map of the whole world, and a radar** (`ui/minimap.h`, `ui/radar.h`, both showing `HudBlip`s: a world place, a colour,
a size). Map: `Minimap m = minimap_place(right, top, size, land.size, world)`, then `minimap_back`, `minimap_cells(&m, r,
64, my_cell_query, ctx)` (true and a colour for a block that shows something), your own marks at `minimap_corner` or
`minimap_world`, `minimap_blips` and `minimap_frame`. Radar, for a craft that turns every way: a `RadarStyle` (radius,
range, colours, ring segments, stalks, the arrowhead), `radar_begin(&rd, r, centre, craft_pos, &basis, &style)`,
`radar_segment` for lines of the world, `radar_blips` (beyond the range on the rim; a stalk for the height) and
`radar_marker`. PerDia Arcade Engine's `orbit/game/hud_draw.c` (`draw_radar`) is the worked example.

**Homing: turning towards a target.** In 3D (`render3d/math3d.h`): `vec3_turn_towards(now, want, rate, dt, fallback)`
turns a direction a share `min(1, rate dt)` of the way (a chasing ship's heading); `vec3_steer_keep_speed(vel, to_target,
rate, dt)` steers a velocity and keeps its speed (the orbit example's seekers, in PerDia Arcade Engine); `vec3_steer_set_speed(vel, to_target, rate,
dt, speed, no_way)` sets one speed. In 2D (`core/math.h`): `vec2_turn_towards(vel, to, rate * dt)` turns
by at most an angle, keeping the speed (a homing missile). Moving a game's own formula to one of these? Each gives exactly
what its own code gave: pick the one written the same way (`tests/test_parts.c` shows each next to the formula it replaced).

**A sky round a 3D view** (`render3d/sky3d.h`). `Sky3Stars stars = sky3_stars_default(distance)` (or your own count,
colours and glow) and `sky3_draw_stars(r, &view, &stars, strength, time)` first thing in the frame; for speed, the dust:
`Sky3Dust dust = sky3_dust_default(box, streak)` and `sky3_draw_dust(r, &view, &dust, camera_velocity)`. Nothing is stored.
Suns are yours, drawn the same way from the eye (PerDia Arcade Engine's `orbit/game/sky.c`); planets: `render3d/sphere3d.h` (below).

**A camera that chases a craft** (`render3d/chase3d.h`). Keep a `Chase3` in the World. At a spawn,
`chase3_place(&cam, craft_q, craft_pos, offset)` with a `Chase3Offset` (`.up`, `.forward` negative for behind, `.right`);
each tick after the craft moved, `chase3_begin_tick(&cam)` then `chase3_follow(&cam, craft_q, craft_pos, offset, rate,
rigid, dt)` (`rigid` for a cockpit). Draw from `chase3_eye_at(&cam, alpha)` and `chase3_basis_at(&cam, alpha)` into a
`View3R` (`view3r_init`). PerDia Arcade Engine's orbit example has one, `flight_camera`.

**Camera rigs: first person, third person, orbit and top, switched with a blend** (`render3d/rig3d.h`). A rig is
the rule that puts a camera somewhere because of a SUBJECT (a craft, a walker, a planet's centre) and what the
player does with the look controls. One `Rig3` in the World holds four rules: `RIG3_FIRST` (the eye rides the
subject at an offset in its own frame, the look turning and nodding from its facing), `RIG3_THIRD` (a chase camera on
a boom behind and above, swung round by the look, its length changed by the wheel; the boom's swing lags as a
critically damped spring, while the subject's own travel is followed at once), `RIG3_ORBIT` (round a target at a
distance, the look changing the eye's longitude and latitude, always looking at the target) and `RIG3_TOP` (straight
down from a height, a map: north up, or the subject's heading with `p.top_heading_up`). `rig3_init(&rig, kind)` gives
the default numbers, which suit a walker: a 12 m boom would end inside a 50 m hull and be lost in the sky over a
planet. `rig3_fit(&rig, radius)` SIZES THE RIG FOR ITS SUBJECT: from the radius of the ball the subject fits in,
measured from its `pos`, in the world's units, it sets every number that is a length: the third person's boom 5.5
radii long (within 2 to 60) with its pivot 0.3 up, the orbit 9 radii from the middle (within 2 to 1000, a wheel
notch a share of the height above the hull) and the top view from 17 radii up. So no view can be brought inside the
subject and each starts with the whole of it in the picture. The looks' angles and limits, the lag's rate, the
wheel's step and the first person's eye are not changed, and a radius of 0 or less changes nothing. Call it after
`rig3_init` and before `rig3_place`; a rig already placed moves to its new distance as if the wheel had been turned.
```c
    rig3_init(&s->rig, RIG3_THIRD);
    rig3_fit(&s->rig, CRAFT_RADIUS);   /* the distances and their limits, sized for the craft */
```
Then change what is still needed in `rig.p` (the eye's offset, the boom's pivot and stiffness, each kind's limits)
and `rig3_set_look`. Each tick, fill a `Rig3Subject` (its place in doubles, its right / up /
forward, and the level frame of the place: `rig3_subject(pos, &basis)` for a flat world) and a `Rig3Input` (radians
of yaw and pitch to turn by this tick, wheel notches) and call `rig3_update`. `rig3_set_kind(&rig, kind, seconds)`
changes the rule: the camera moves from the pose it has to the new rig's over that time, eased at both ends, its
turn going the short way round. Each kind keeps its own look, so coming back to a rig finds it as it was left.
`rig3_place` puts the camera at once (a spawn, a cut).
```c
    if (input_pressed(in, ACTION_FIRE)) {
        rig3_set_kind(&s->rig, (Rig3Kind)((s->rig.kind + 1) % RIG3_KINDS), BLEND_TIME);
        ...
    }
    ...
    const Rig3Input look = {
        .yaw = clampf(in->move_x + in->axis[AXIS_LOOK_X], -1.0f, 1.0f) * SWING_RATE * t->dt,
        .pitch = clampf(in->move_y + in->axis[AXIS_LOOK_Y], -1.0f, 1.0f) * SWING_RATE * t->dt,
        .zoom = in->wheel,
    };
    const Rig3Subject craft = craft_at(s->clock);
    rig3_update(&s->rig, &craft, &look, t->dt);
```
When drawing, `rig3_eye_at(&rig, alpha)` (in doubles) and `rig3_basis_at(&rig, alpha)` are the camera between the last
two ticks. They drop into a projected view (`view3r_init(&v, dvec3_to_vec3(eye), &basis, fov, screen, centre, near)`;
`rig3_yaw_pitch` gives a basis's yaw and pitch for a `View3`, which cannot roll) and into the lit pass drawn relative
to the eye (`scene.eye = vec3(0, 0, 0); scene.view = basis;`, every thing at `dvec3_relative(its place, eye)`). The
rules are deterministic and a `Rig3` has no padding, so it may be part of a World that is replayed; the lag is worked
out exactly for the tick's length, so 60 and 120 ticks a second feel the same. The rig traces nothing itself: a game
that finds a wall between the pivot and the eye shortens the boom with `rig3_set_boom_clear`, every tick. Angles are
the engine's: a positive pitch looks down, so for the boom and the orbit it raises the eye. `chase3d.h` above stays
for a craft with a full orientation that the camera rolls with. A view is switched from the HUD like anything else: a
`ui_choice` (or a `ui_list`) of the kinds, through an `int`, and `rig3_set_kind` on the tick it changes ([screens
and HUD](05-screens-and-hud.md)). The
RIG 3D lab (PerDia Arcade Engine's `labs/game/lab_rig3d.c`) flies a craft on a figure of eight; FIRE steps through the four rigs.

**A world bigger than a float holds** (`render3d/dvec3.h`). A float keeps about 7 digits: a billion metres out, the
nearest floats are 64 m apart, and a scene there drawn through a `View3` snaps and shakes. Keep every PLACE in the World
as a `DVec3` (doubles: the rules, the saves, the tests). Draw with small numbers: subtract a point near the camera in
doubles first, then make the difference a float. Either from the camera itself each frame (`dvec3_relative(p, camera)`;
the view's eye is then `(0, 0, 0)`), or from a `DVec3Origin` kept in the World: `dvec3_origin_init(&o, start, reach)`,
`dvec3_origin_follow(&o, camera, &shift)` each tick after the camera moved (past `reach` it jumps to the camera and
returns true; subtract `shift` from anything the game keeps in floats relative to the origin, such as particles), and
`dvec3_origin_local(&o, p)` for the eye and every point handed to `view3_*`, `view3r_*` or a `Painter3`. Blend between
ticks in doubles (`dvec3_lerp`), then make it relative. Directions and velocities can stay floats. The DVEC3 lab
drew one scene 1e9 m out both ways (plain floats against the origin); the lab is gone and the header's example shows the same calls.

**Orbits from the clock, and gravity wells** (`render3d/kepler.h`). A body on an orbit is never moved tick by tick:
keep its `KeplerOrbit` (`.radius` the semi-major axis, `.ecc` 0 for a circle up to below 1, `.incline`, `.node`,
`.periapsis` in radians, `.period` in seconds, `.phase` 0..1) in a table or the World and ask
`kepler_position(&orbit, t)` (and `kepler_velocity`) for its place relative to its parent at the clock's time; a moon
adds its planet's place. Nothing is added up, so nothing drifts, a test can ask where anything is at any time, and the
time can run many times fast. `kepler_period_for(radius, mu)` gives a period from the parent's pull (Kepler's third
law), so moons, planets and anything the game steps itself obey the same gravity. Places are doubles (`DVec3`):
make them relative to the camera, then narrow. Draw an orbit with `kepler_draw_orbit(r, &view, &orbit,
parent_centre, segments, width, color)` (`kepler_draw_orbit_r` through a `View3R`): a ring of `view3_line` pieces cut
at the near plane, so a ring that passes the camera is drawn up to it. For points of your own (a dashed ring, a map),
`kepler_points` or `kepler_point_at_angle`. A gravity well is a `KeplerWell` (centre, radius, the body's surface, mu):
`kepler_well_pull(&well, p, &pull)` is true inside it and gives mu / d^2 towards the centre (none outside), and
`kepler_well_find(wells, count, p)` names the innermost well that holds a point (a moon's before its planet's). The
KEPLER lab (PerDia Arcade Engine's `labs/game/lab_kepler.c`) is the worked example: a star, planets, moons and a comet, and a probe stepped
through the wells.

**Orbits flown by hand: a body stepped under a planet's gravity** (`render3d/orbit3d.h`, engine 0.48). `kepler.h`
places a body from the clock and steps nothing; this is the other half, a body that is MOVED, by the planet's pull
and a push of its own, so a craft is flown on an orbit. The planet sits at the origin of the caller's frame; places
and velocities are `DVec3`, units any length and seconds. `orbit_step(&pos, &vel, push, mu, dt)` is one tick of
velocity Verlet (half the pull, the drift, half the pull at the new place; `push` a thruster's acceleration held
through the tick): an orbit's energy does not creep over thousands of orbits. An `OrbitBody` keeps last tick's
place too (`orbit_body_at`, `orbit_body_step`, `orbit_body_pos_at(&b, alpha)` for drawing between ticks). The laws are
`kepler.h`'s, shared by both: `kepler_mu_for_period(radius, period)`, `kepler_circular_speed(radius, mu)` and
`kepler_pull`. A body goes from the clock to the integrator with `orbit_body_from_kepler(&orbit, t)` and back with
`orbit_kepler_from_state(pos, vel, mu, t)` (the orbit it is on now, to draw its ring and read its period).
`orbit_locked_basis(pos, vel)` is the frame of a craft whose nose always points away from the planet, and
`orbit_frame_at(pos, vel, mu, at)` the velocity and acceleration of a point fixed in that turning frame: what a
flight assist holds a second craft to, so it stays put beside the first. `orbit_sunlight(at, sun_dir, radius,
sun_radius)` is how much of the sun reaches a point, 0 to 1, behind the planet's shadow with its soft edge.
```c
    orbit_step(&s->craft.pos, &s->craft.vel, push, s->mu, dt);
```
The ORBIT 3D lab (PerDia Arcade Engine's `labs/game/lab_orbit3d.c`) steps a body beside its clock ghost, lets FIRE and ALT push a craft
prograde and retrograde, and draws the shadow.

**Planets: lit spheres and their rings** (`render3d/sphere3d.h`), any number, drawn through the 2D batch. Fill a
`Sphere3Style` from `sphere3_style_default()` (night and day fills, `steps` of light and the terminator's `softness`, the
outline, `bands` of latitude that may wave, an `atmosphere` rim, `glow` for a world as bright at night, its `pole` and
`turn`) and call `sphere3_draw_lit(r, &view, centre, radius, towards_light, &style, &proj)` each frame: it draws a dot
far off, a 2D disc in view (exact for a sphere at any size), and the ground, a grid and the horizon in 3D once the sphere
reaches the near plane or would cover several screens, so a camera can come down to the surface. For rings, a
`Sphere3Rings` (`sphere3_rings_default()`, its `pole` the planet's) drawn in two halves round the sphere:
`sphere3_draw_rings_back`, then the sphere, then `sphere3_draw_rings_front`. Sort the planets far to near and draw each so.
A look of your own (craters, coasts, cracks) is a chain of surface normals drawn with `sphere3_surface_line(r, &view,
&proj, n0, n1, width, color, towards_light, glow)` over the sphere, with the `Sphere3Proj` the draw filled.
`sphere3_project` alone says how a sphere is seen (`SPHERE3_UNSEEN`, `_DISC`, `_NEAR`, `_INSIDE`) and where. The lab
SPHERES (PerDia Arcade Engine's `labs/game/lab_sphere3d.c`) is the worked example.

**A tilted map, and picking with the pointer** (`render3d/view3d.h`, `render3d/pick3d.h`). For a model table, a strategy
board or a map seen at a tilt, make the camera ORTHOGRAPHIC: `view3_init` as usual, then `view3_set_ortho(&v,
half_height)` (world units from the view's middle to the top of the screen; `&view.base` for a `View3R`). Nothing shrinks
with distance; every drawing path (clipping, meshes, particles, billboards) works unchanged, depths still sort the painter
and fade the fog. Stand the eye well back from the scene: the near plane still applies. `view3_set_ortho(&v, 0)` is
perspective again; a game's own sizing uses `view3_scale(&v, depth)` rather than `focal / depth`, so it works in both, and
leaves `Mesh3Style.line_ref_depth` at 0 in an orthographic view. To pick: `view3_screen_ray(&v, pointer)` (or
`view3r_screen_ray`) is the ray of the world under the pointer, in either projection, for `ray3_ground`, `ray3_sphere`,
`ray3_aabb` (`physics/collide3d.h`); `view3_screen_ground(&v, pointer, h, &at)` is where it meets level ground; and
`view3_pick_nearest(&v, points, count, pointer, max_px)` is the index of the point projected nearest the pointer within a
radius (-1: none), forgiving for small or far things. The ORTHO PICK lab (PerDia Arcade Engine's `labs/game/lab_ortho_pick.c`) does all three.

**Traffic on routes: far movers by time, near ones steered** (`systems/route.h`, part core: a 2D game uses it with
y = 0). Fill a `Route` once with `route_init(&rt, points, count, loop)` (up to `ROUTE_MAX_POINTS` waypoints; a loop, or
one-way to its last point) and `route_set_wait(&rt, i, seconds)` for a stop; keep a `RouteFollower` in each mover
(`route_follower_start(&rt, &f, segment, along)`, or `route_far_advance(&rt, &f, dist)` to spread a pool along it).
Each tick, put every mover's distance from the player into `route_lod_update(&lod, dist, near, count)` (a `RouteLod`
from `route_lod_make(near_dist, far_dist, budget)`: near inside `near_dist`, far again past `far_dist`, at most
`budget` near, the nearest first); hand over a mover whose mode changed with `route_to_near` (the body starts at the
far place, moving along the path) or `route_to_far` (the follower snaps to the nearest point round its segment); then a
far mover takes `route_far_update(&rt, &f, speed, dt)` and `route_follower_pos` / `route_follower_vel` (exact: an hour
in ticks lands where one call for the hour does, so a far mover can also be moved every few ticks with the time added
up), and a near one `route_near_update(&rt, &f, &steer, &pos, &vel, dt)` (a `RouteSteer`: speed, turn rate, a
look-ahead point along the route, slowing into stops). The example in `systems/route.h` is the whole loop.

**Speed: a wider view and a jump tunnel** (`render3d/speedfx3d.h`). A wider view at speed: keep a `SpeedFx3Fov` in the
World, `speedfx3_fov_place(&fov, base)` at the start, and each tick `speedfx3_fov_follow(&fov, speedfx3_fov(base, speed,
top_speed, extra), rate, dt)` (`speedfx3_fov_log(base, speed, from, to, extra)` when the speeds span powers of ten); draw
with `speedfx3_fov_at(&fov, alpha)` as the `View3R`'s field of view. A jump: `SpeedFx3Tunnel look =
speedfx3_tunnel_default(seed)`, then `speedfx3_draw_spool(r, &view, &look, amount, time)` while the drive fills (0..1)
and `speedfx3_draw_jump(r, &view, &look, progress, time)` during the trip (0..1: it fades in, rushes, and drops out);
`speedfx3_jump_travel(progress)` moves the craft gently at both ends, `speedfx3_jump_fade` dims the world behind the
tunnel. `speedfx3_draw_tunnel(r, &view, &look, intensity, flow, time)` is the tunnel alone, driven your own way. Speed
streaks are the sky's dust (`sky3_draw_dust` above), fixed in space. The lab `speedfx` shows all three.

**Planets and moons at the scale of a solar system** (`render3d/farscale3d.h`). Keep every place relative to the eye
(the eye at the origin of the view), so a ship a few units ahead stays exact. For each far body,
`FarScale3Body b = farscale3_body(&far, eye, centre, radius)` with a `FarScale3 far = { knee, cap }`: draw the body at
`b.centre` with `b.radius` (a mesh scaled by `b.scale`); it lands on the same place of the screen with the same size,
from numbers no larger than `cap`. Sort by distance instead of depth: `painter3_add(&p, b.key, ...)` for a sphere (the
distance to its outline, from its true place), `farscale3_point_key(eye, where)` for everything else in the same
painter. Then a ship in front of a planet's near side is drawn after it, a moon behind its edge before it, and flying low
over a planet whose centre is below the camera no longer draws the planet over the ship. Split anything that wraps a
sphere (rings) into the part farther than its key and the part nearer. `farscale3_sphere_hides` is the exact test, for a
check of your own. The FAR BODIES lab shows both with and without (PerDia Arcade Engine's `labs/game/lab_far_bodies.c`).

**A cockpit round the eye: a canopy frame and dash gauges** (`ui/cockpit.h`). With a rigid cockpit eye (above), draw the
frame over the world, in screen units: `CockpitStyle style = cockpit_style_default()` (the struts from the dash up to the
top corners, the bow across the top, the dash line and its hump; widths, curves, colours, the glass's tint; where the
gauges sit), then each frame, after the world, `cockpit_draw_frame(r, &style, &pose)` and `cockpit_draw_gauges(r, &style,
&pose, &readings)` (a speed tape, a throttle bar, an attitude ball from the pitch and roll). The `CockpitPose` (a small
`roll` about `style.pivot` and an `offset`) makes the frame sway against the world: keep a lean in the World that eases
after the craft's roll rate (a head that lags), blend it with `alpha`, and add a rumble or a hit's shake to the offset.
A width or a colour's alpha of 0 leaves a piece out; each gauge can be drawn alone (`cockpit_speed_tape`,
`cockpit_throttle`, `cockpit_attitude`), and `cockpit_point` places a game's own instruments so they sway along. The
COCKPIT lab (PerDia Arcade Engine's `labs/game/lab_cockpit.c`) is the worked example.
