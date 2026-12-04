# PerDia Halls

`halls/`: a first-person walk on foot, and the engine's example of its 3D world toolset. It draws in the lit,
depth-buffered pass, the look of the engine's lit 3D games.

<p align="center">
  <img src="../docs/media/halls-courtyard.webp" alt="PerDia Halls: through the red door into the courtyard, past trees and an arch, shooting walkers on the way to the green exit pad" width="800"><br>
  <sub>Through the red door into the courtyard: the trees, lamp posts and arch are the engine's props, the walkers its walkers.</sub>
</p>

A short first-person walk through a few rooms and a courtyard: find the red key in the store room's alcove, get past
the walkers and the explosive barrels, and reach the way out under the sky. The engine's example of its 3D world toolset:
props, doors and keys, pickups, barrels and walkers, lit by the engine's own depth-buffered pass.

**Controls:** the mouse looks and the left button fires; W A S D walk; Space jumps; Ctrl or C crouches; the arrows
look without a mouse. A gamepad: the sticks, the right trigger fires.

Walkers wander until they see you, then find their way round the walls; a row of hazard barrels goes off one after
another when one is shot; health and ammo lie about. Reach the green pad to get out.

Run it from a build with `./build/halls/perdia_halls`. In a Debug build `PERDIA_HALLS_VIEW=store|door|courtyard|alcove` opens
straight onto a room; its pictures and clips are listed in [docs/media/shots-halls.cfg](../docs/media/shots-halls.cfg).
`PERDIA_HALLS_DEPTH_DEMO=stream|gpu` (any build; off by default) draws a proving ground instead of the halls: rolling
ground and 700 rocks, built on the CPU every frame or kept on the GPU, to see and measure the two ways
(`game/depth_demo.c`; `PERDIA_HALLS_DEPTH_DEMO_RINGS=n` sets the ground's rings, `PERDIA_HALLS_DEPTH_DEMO_ROCKS=n` stands up to 8000
rocks (a stress test for the culling); with `gpu`,
`PERDIA_HALLS_DEPTH_DEMO_PULSE=1` sends a 32 x 32 patch of the ground again every frame, a soak run's test of upload churn:
`PERDIA_BENCH=1 PERDIA_BENCH_SOAK=3` says STABLE when a steady frame makes no GPU object).
`PERDIA_HALLS_LIGHTS=n` (any build; off
by default) draws the halls by night, lit by n moving coloured lights (up to 4096), every sixth a sweeping spot, each
with a glowing marker (`game/lights_demo.c`; `PERDIA_HALLS_LIGHTS_FADE=metres`, default 80, `PERDIA_HALLS_LIGHTS_MARKERS=0`).
`PERDIA_HALLS_WATER_DEMO=1` (or `PERDIA_HALLS_DEPTH_DEMO=water`; any build, off by default) draws a beach running into a
sea by day, a boat bobbing on the waves with its wake, buoys and drifting crates riding them, and a splash now and then, from a fixed eye on the beach;
`PERDIA_HALLS_WATER_SEA=calm|rough|storm|none` and `PERDIA_HALLS_WATER_LIGHT=day|dusk|storm|night` choose the weather
(`game/water_demo.c`).

## What it uses

Every row is an engine part a game gets by including a header; the right-hand column is where PerDia Halls uses it.

| In the game | Engine part | In `halls/game/` |
|---|---|---|
| Rooms seen from inside, lit, with shadows | The lit, depth-buffered pass (`render3d/depth3d.h`) | `world_draw.c` |
| Walls, floors and ceilings | Convex brushes and their faces and traces (`physics/brush3d.h`) | `level.c`, `scene_draw.c` |
| Walking, running, jumping, steps | Quake's movement (`physics/pmove3d.h`) | `world.c` |
| Trees, bushes, grass, mushrooms, rocks, crates, pillars, panels, an arch, lamp posts | The world toolset's props (`render3d/props3d.h`) | `scene_draw.c` |
| The doors, the red key | Doors as movers with keys (`systems/doors3d.h`), the door slab and keycard props | `combat.c`, `scene_draw.c` |
| Health and ammo | A pickup pool (`systems/pickups3d.h`) and the pickup boxes | `combat.c`, `scene_draw.c` |
| A row of barrels going off one by one | Explosive barrels and chain blasts (`systems/hazards3d.h`) | `combat.c` |
| The proving ground's rocks and ground (off by default) | Retained meshes (`render3d/depth3d_mesh.h`) and ground kept on the GPU (`render3d/depth3d_terrain.h`) | `depth_demo.c` |
| The night proving ground's many lights and their glowing markers (off by default) | Many point and spot lights (`render3d/depth3d_lights.h`), an instance's glow colour and see-through (`render3d/depth3d_mesh.h`) | `lights_demo.c` |
| The proving ground's sea and its boat (off by default) | Water with waves the rules share (`render3d/depth3d_water.h`) | `water_demo.c` |
| Walkers that wander, chase round walls and strike | Walkers (`systems/walker3d.h`) on a walking map (`systems/nav3d.h`), drawn as posed rigs | `combat.c`, `scene_draw.c` |

The recipes are [the lit pass](../docs/guide/3d-lit-pass.md), [solids and movement](../docs/guide/3d-solids-and-movement.md),
[walkers and the walking map](../docs/guide/3d-walkers-nav.md) and [the world toolset](../docs/guide/3d-world-toolset.md).
