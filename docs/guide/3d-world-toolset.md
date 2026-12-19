# The 3D world toolset: props, doors, pickups, barrels and walkers

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game (its props can be drawn by any game that uses the lit pass). The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md); [3D recipes](07-3d-recipes.md) is the projected kind's chapter and holds the 3D pieces both kinds share.

Ready-made common things for a 3D
game, so a new first-person game has a world to walk through on its first day: what they look like (vector shapes
drawn into the lit pass, [a lit, depth-buffered 3D pass](3d-lit-pass.md)) and how they behave (pure rules, headless,
deterministic). Each game still chooses its own look: every shape reads a small params struct whose colours and sizes
are the game's. The worked example is **PerDia Halls** (`halls/` in this repository): a short walk through brush rooms
and a courtyard with a locked door and its keycard, pickups, explosive barrels, walkers and trees.

The pieces:

| Header | What it gives |
|---|---|
| `render3d/props3d.h` | Shapes: trees (broadleaf, pine, palm, dead), bush, grass, mushroom, rock, crate, barrel (plain and hazard-striped), wall panel, pillar, arch, door slab, keycard, health and ammo boxes, lamp post (it returns its light); rigs: a humanoid and a quadruped with poses |
| `render3d/props3d_fittings.h` | More built things, each with a skin and a solid: console, pipe run, vent, locker, tank, ceiling light (it returns its light), railing, girder and truss, rubble, hull fragment |
| `render3d/props3d_hulls.h` | The props' HULLS: `props3_<thing>_hulls` gives a prop's tight convex shapes (`Brush3`, as the traces take) from the same params it is drawn from, for shots and sight to stop at |
| `render3d/mech3d.h` | Rigs of rigid parts for machines: a walker, a crawler, a turret, a drone, a strider; poses, feet planted by IK, an aim at a point, eye and muzzle points, a hit box (and the turret's base alone as a solid), parts that fly apart and come to rest on the floor a callback gives, a WEAR amount (a second surface and tint on some of the parts), a surface that is not loaded left out; `shape_wear` and `shape_bare` (`render3d/shape3d.h`) lay a surface's pictures in a frame of your own |
| `render3d/viewmodel3d.h` | Where a first-person weapon sits in the view: sway, bob, kick and raise from a few numbers; the shape stays the game's |
| `render3d/depth3d_space.h` | A pattern space for streamed faces: surfaces and patterns that ride with a thing (what a prop's `Props3Skin` uses) |
| `systems/doors3d.h` | Doors as movers that open for whoever may pass, keys by colour, never closing on a body; events |
| `systems/pickups3d.h` | A pool of pickups: kind, amount, respawn, a collect test against a box (the game's callback is given the pickup's index), take and remove by index, slots of pickups gone for good reused; events |
| `systems/hazards3d.h` | Explosive barrels: health, fuses, blasts with falloff, chain reactions in a fixed order; events and a damage callback |
| `systems/projectiles3d.h` | Shots that fly: a pool of points, each stepped as a line through the game's trace and body callbacks; kinds with speed, life, size; events for a body hit, a wall burst, a spent life |
| `systems/walker3d.h` | A ground unit with a state machine (idle, wander, chase, attack, hurt, dead) that follows the walking map; events |
| `systems/units3d.h` | A turret (stands, turns, fires bursts) and a drone (hovers, keeps a stand-off, fires single shots) as a pool of the walkers' shape; events with the muzzle and the aim |
| `systems/targets3d.h` | Walkers and units under one numbering: alive, kind, box, aim point, the nearest on a line, hurt |
| `systems/events3d.h` | The five systems' events turned into the game's own through a table (engine event -> game event, value, act) |

**Props: draw a thing.** Fill its params from the engine's default and change what your game wants, then call its
builder between `depth3_begin` and `depth3_end`:
```c
Props3View view = props3_view_default();          /* the wind, the clock, the detail */
view.time = w->time;
Props3Tree tree = props3_tree_default(PROPS3_TREE_PINE);
tree.height = 11.0f;
tree.leaf = (Paint){ { 0.10f, 0.30f, 0.20f, 1 }, 0.0f };   /* your colours */
props3_tree(d, &view, base, &tree, seed);          /* the same seed: the same tree, every frame */
```
Everything a shape varies by comes from its **seed** (`props3_hash01`), never from randomness at draw time, so nothing is
stored. Plants and rocks stand at a base point; built things (crates, barrels, panels, pillars, arches, doors,
pickups) stand on a `Frame3` (`frame3_yaw(pos, yaw)`, render3d/shape3d.h). A far thing gets fewer faces with
`view.low = true`. A shape is drawing only: what should block bodies is a solid of your own (a clip brush round a
trunk: `props3_tree_trunk_radius`); for a shot, a projectile or a line of sight, `props3_<thing>_hulls(&params, base, yaw, out, max)`
(render3d/props3d_hulls.h) gives the prop's tight shapes as brushes (a pillar's narrow shaft, a tank between its cradles, a console's sloping deck)
from the numbers the drawing uses, so a game keeps no copy of them: add them to the game's brushes for its shots, `props3_*_solid` stays
the coarse box for bodies. A lamp post returns a `Depth3Light`: add it to the frame's `Depth3Scene.lights`.
Halls: `halls/game/scene_draw.c`.

**Rigs: a walking figure.** Make a pose from what the creature does and draw the rig in it:
`props3_pose_walk(phase, stride)` (stride 0 is an idle sway), `props3_pose_attack(phase, t, windup)`,
`props3_pose_hurt(phase, t)`, `props3_pose_dead(phase, t)`, and `props3_pose_mix(a, b, k)` to flow from one to the
next; then `props3_humanoid(d, &root, &look, &pose)` with the root at the feet facing its way. A `Props3Humanoid`'s
`hunch` and `reach` give a shambler's stoop and outstretched arms; `hurt` flashes it. The quadruped takes a
`Props3QuadPose` (phase, stride, lunge, fall, head pitch). Halls: `draw_walker` in `halls/game/scene_draw.c`, from a
walker's state, state time and walk cycle.

**Something in a figure's hand.** Draw the rig with `props3_humanoid_limbs(d, &root, &look, &pose, &limbs)` instead
of `props3_humanoid`: it draws the same and fills a `Props3Limbs` (yours, on the stack) with every part's frame,
indexed by `Props3Limb` (`PROPS3_LIMB_HAND_R`, `PROPS3_LIMB_HEAD`, ...). Draw your thing in that frame with
`shape_box_in` and the rest of `render3d/shape3d.h`: it swings with the arm, rises with the blow and falls with the
body. A limb's origin is its joint and its y runs back up the limb (a hand's fingers hang down its -y, the fist's
middle at about `(0, -0.06, 0)`). Pass `NULL` for the Depth3 to get the frames without drawing (a head-shot box, a
footstep's place). The quadruped's are `props3_quadruped_limbs` and `Props3QuadLimb` (legs, shins, head, jaw, tail).
Halls: `draw_torch` in `halls/game/scene_draw.c`, a torch in the shambler's right hand.

**Doors and keys.** `doors3_init`, then `doors3_add(ds, mins, maxs, slide, key, material)` for each doorway (key 0: a
plain door). Each tick hand `doors3_tick` the bodies near the doors as boxes (`Door3Body`): the player with its keys
(`Keys3`, `keys3_with`) and `DOOR3_BODY_OPENS | DOOR3_BODY_TOLD`, walkers with `DOOR3_BODY_OPENS`, a corpse with no
flags (it only holds a door open). Read `ds->events` (opened, closed, locked-bump, blocked) for your sounds and words.
Add the doors to your level's trace with `doors3_trace(ds, &t, first_hit, ...)`, and answer the walking map's
`barrier` question with `doors3_barrier` (a keyed door is a wall to walkers). Draw a slab with `props3_door` at
`props3_door_frame(mins, maxs, offset, &half)`, its glow from `props3_door_strip_glow`. Halls: `combat_doors` in
`halls/game/combat.c`.

**Pickups.** `pickups3_add(ps, kind, amount, pos, respawn_time)` for each (kind and amount are your own: health,
ammo, a key). Each tick: `pickups3_tick`, then `pickups3_collect(ps, body, centre, half, want, user)` with a
callback that says whether that body takes it and applies it (a full body leaves a medkit). The events say what was
taken. For drawing, `pickups3_bob` and `pickups3_spin` turn your clock into a lift and a yaw for
`props3_pickup_frame`. Halls: `combat_pickups`.

**Explosive barrels.** `hazards3_add(h, foot, kind)` for each; `hazards3_hurt` when one is shot (at no health its
fuse is lit), `hazards3_blast` for a blast of your own (a rocket). Each tick `hazards3_tick(h, &world, dt)` with a
`Hazards3World`: an `open_line` callback (walls shelter) and a `damage` callback called once a blast, where you hurt
your bodies by `hazards3_damage_to_box` (falloff to the nearest point of a box) when `hazards3_reaches` them. Barrels
whose fuses run out in one tick are all taken off before any goes off, and a fuse is only ever shortened, so the
outcome never depends on the pool's order. `hazards3_trace_box` makes the barrels solid in your traces;
`hazards3_ray` finds the one a shot meets. Halls: `combat_hazards`.

**Walkers.** `walkers3_init(ws, &cfg)` gives every kind the numbers of a `Walker3Config` (start from
`walker3_config_default`; set `ws->kinds[k]` for each of your kinds), then `walkers3_spawn(ws, kind, feet, yaw, seed,
&tuning)`. Each tick `walkers3_tick(ws, &world, target, target_alive, dt)` with a `Walker3World`: the trace the
bodies move by (`PmoveWorld`, physics/pmove3d.h), the bodies' `PmoveTuning`, the walking map (`Nav3d`, may be
NULL) and a line-of-sight callback. Read the events: `WALKER3_EV_HIT` carries the blow's damage for you to apply;
spotted, swing, hurt and died are for sounds and score. `walkers3_hurt(ws, i, amount, dir)` when you hit one;
`walkers3_separate` keeps bodies apart. A kind of your own with a special move reads `state` and `state_time` and
adds it on top. Halls: `combat_walkers`.

**The engine's events as the game's (`systems/events3d.h`).** Instead of a loop over each system's event list, write one
table, a row an engine event the game hears:
`{ EVENTS3_DOORS, DOOR3_EV_LOCKED_BUMP, EVENTS3_ANY, EVT_DOOR_LOCKED, EVENTS3_VALUE_TYPE, act_locked }`: the system,
its event kind, a type to match (a pickup's kind, a walker's kind, a barrel's kind, a door's key; `EVENTS3_ANY` for
all), the game's event (`EVENTS3_NONE` for none), where the event's value comes from (`_ZERO`, `_TYPE`, `_AMOUNT`,
`_INDEX`), and an act: NULL, or your rule for it (a score, a HUD message, damage), `int act(void *user, const
Events3Event *ev, int value)`, which returns the value to emit. Every row that matches is used, in the table's order,
act first. Make an `Events3Map` (the table, your emit function, the World) where you tick, and after each system's tick
call `events3_doors`, `events3_pickups`, `events3_hazards`, `events3_walkers` or `events3_units` with it, once. An `Events3Event` has
the same fields whatever its system (index, type, amount, body, position) and a pointer to the system's own event (a
blast's radius). Halls: `ENGINE_EVENTS` in `game/combat.c`; the engine's test:
`tests/test_events3d.c`.

**Levels that respond: links, switches, lifts, lamps and areas.** Beside the doors and walkers: `systems/switches3d.h` (a
lever used with the USE action, drawn by `render3d/props3d_controls.h`), `lifts3d.h` (a platform with up to 4 stops, called,
ridden or looping, that carries bodies), `lamps3d.h` (lamps with a state and a pattern, fed to the lit pass with
`lamps3_feed`) and `areas3d.h` (boxes that report who entered and left), tied together by `links3d.h`: a table of links, a
source (a switch used, an area entered, a door opened, walkers killed, a start, a timer) driving a target (a door, a lift, a
lamp, walkers, another link, the game's own), once, repeating or toggling, after a delay. Tick them in the order the LINKS
lab does (lifts, the player's move, switches, pickups, doors, walkers, areas, lamps, then the links that read their events).
A level text writes them as `link`, `light`, `switch`, `lift` and `area` lines ([the format](../level_format.md), "Things that
respond"). Lab: LINKS; the example: halls, which reads its own from `halls/data/halls.level`.

**Time of day and spawning (`systems/dayclock.h`, `daylight.h`, `spawn3d.h`).** A `DayClock` is World state: a day and a
tick (whole numbers) at a length of day the game sets, paused, set, or run fast by an integer rate, and exact after any
number of ticks. Named hours (dawn, noon, dusk, a game's own) are raised once each per step, however large the step; a jump
raises nothing. `day_light` turns the clock into the sun, the sky and the daylight on open ground, and `day3_apply` writes it
into a scene (the guide's "The sky by the hour"). A `Spawn3` spawner takes rules as data (hours, daylight and light ranges, a
distance band round each player, out of view, caps, group sizes, a bounded number of attempts a tick) and the game's callbacks
(stand on the ground, light, make, remove), passed to each call and never stored. It despawns what stays far away or burns in
the daylight, draws its random numbers from the World's seed, and notes why for every spawn and refusal. The clock and the
spawner's choices are the same on every machine; the daylight's colours may differ in the last bit. Labs: DAY and SPAWNER.

**Testing.** All four behaviours are pure and headless: build a tiny world of boxes, tick it, check the states and
events (the engine's own tests: `tests/test_doors3d.c`, `test_pickups3d.c`, `test_hazards3d.c`, `test_walker3d.c`, `test_units3d.c`, `test_events3d.c`;
the shapes in a collecting Depth3: `tests/test_props3d.c`). PerDia Halls' `halls/tests/test_halls.c` plays the whole
level with its demo bot, opens the red door with its key, sets off the barrel row and lets a walker reach the player.
