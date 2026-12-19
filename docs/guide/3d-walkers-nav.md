# Walkers in a 3D world: the walking map (systems/nav3d.h)

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game. The 3D chapters, in reading order for a depth game: [the quick start](3d-quick-start.md), [the lit pass](3d-lit-pass.md), [solids and movement](3d-solids-and-movement.md), [walkers and their way](3d-walkers-nav.md), [the world toolset](3d-world-toolset.md); [3D recipes](07-3d-recipes.md) is the projected kind's chapter and holds the 3D pieces both kinds share.

Monsters that walk to the player in a 3D world, round walls, up stairs and ramps, off ledges and never into lava,
need a map of where a body can stand and step. `systems/nav3d.h` builds that map from any world, through a few
questions the game answers, and finds the way across it for any number of walkers at once. The halls example's walkers
are the worked example (`halls/game/world.c` builds the map, `halls/game/combat.c` moves them).

## What it is
- A **grid of columns** over an area seen from above (0.5 m a side by default), each holding up to four **nodes**:
  the heights where the walking body (a box) can stand there: a floor, a gallery above it, the top of a crate.
- **Links** from a node to a node in each of the 8 columns round it, made only where the box can be swept from one to
  the other: a step up of at most `step_height`, a drop of at most `max_drop` (one way).
- **Forbidden spots** (lava): no node where the body would touch one, so nothing that follows the map walks into one.
- **Barriers** (a locked door): no link crosses one. When one comes or goes (the door is unlocked, or shuts for good),
  `nav3d_relink_box(n, &world, lo, hi)` makes the links round its box again, not the whole map (below).
- **Edges**: a node that cannot walk level to all 8 round it (the foot of a wall, the rim of a pit). A step from an
  edge costs `1 + edge_cost` times its length, so paths keep to the middle of a bridge and clear of corners.
- **Flow fields**: Dijkstra's search run backwards from a target node gives every node the length of the shortest walk
  to it. A walker steps to its neighbour with the shortest walk (`nav3d_downhill`). Four fields are kept at once, each
  searched only as far as it is needed (`nav3d_reach`) and resumed later, with a budget of nodes per tick
  (`nav3d_budget`), so a big map never stalls a tick.
- **A followed target** (a player who moves): `nav3d_follow(n, node)` once a tick keeps two fields of its own, one read
  while the other is searched towards the target's newer node; `nav3d_select_followed(n, here)` makes the newest one a
  walker on `here` can use the current field. Every chaser shares that one search, however the target moves.
- `nav3d_line`: whether a straight walk between two points stays on linked nodes (to cut corners off the flow's
  zigzag, or walk straight at a player in the open).

The map is plain data: fixed arrays, no pointers, no malloc, about 4.3 MB. Keep it in a static `World` (or make it
`static`), never on the stack. Building it is pure: the same answers give the same map, node for node.

**The map and the search state.** A `Nav3d` is two parts: the map (the grid, nodes and links, about 1.2 MB), which a
game builds again from the level, and the search state (`Nav3d.search`: the flow fields, their queues, the kept and
followed targets, about 3.1 MB at most but 48 bytes a node in use), which is how far the walkers' searches have got. A
mid-level save keeps the search state alone: `nav3d_search_add(&w->nav, &set, "nav")` adds it to a snapshot set
(`systems/snapshot.h`) with only the rows of the map's nodes live, and stamps it with the map (`nav3d_map_key`).
After `snap_decode`, build the map again for the world as loaded with `nav3d_build_map` (as `nav3d_build`, but it
keeps the search state just decoded; `nav3d_build_map_begin` and `nav3d_build_step` spread it), or keep the map if it
is the same, then call `nav3d_search_restored(&w->nav)`: true when the state was saved with this very map, so the walkers go on exactly as
they would have; otherwise it empties the state and the walkers search again. `nav3d_search_reset` empties it,
`nav3d_search_copy` copies it between two maps that are the same. The rest of the `Nav3d` stays out of the snapshot.

## How a game uses it
1. **Answer the questions** (`Nav3dWorld`): `trace` sweeps a box through the world (fraction, start inside, end,
   normal); `floors` lists the heights of the walkable tops straight under a point. Optional: `forbidden` (a box
   touches lava), `region` (the area the next block of columns asks about, so a world of many solids can gather the
   few near it), `barrier` and `barrier_count` (boxes no link may cross). A `user` pointer is handed back to every
   call; the map keeps no pointer to it after the call.
2. **Give the numbers** (`Nav3dConfig`): start from `nav3d_config_default()`; set the area (`lo_x` .. `hi_z`), the
   body's half size, `step_height`, `max_drop`, `edge_cost`, `max_slope_degrees`. A game's designer numbers come
   from its tuning; the map copies the config when it is built.
3. **Build**: `nav3d_build` in one go, or `nav3d_build_begin` at a level's start and `nav3d_build_step(n, &world,
   blocks)` each tick until it returns true (the same map; until then it answers as an empty one).
4. **Walk**: each tick set a budget, find the walker's node and the target's, select the target's field, search as
   far as the walker, and step downhill.

```c
#include "systems/nav3d.h"

static void my_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Nav3dTrace *out)
{
    const MyLevel *l = user;
    MyHit h = my_level_sweep_box(l, start, end, half);   /* the game's own collision */
    *out = (Nav3dTrace){ .fraction = h.fraction, .start_solid = h.started_inside, .end = h.end, .normal = h.normal };
}

static int my_floors(void *user, float x, float z, float min_normal_y, float *tops, int max)
{
    return my_level_tops_under(user, x, z, min_normal_y, tops, max);   /* walkable tops, any order (a level of brushes: brushgrid3_floors) */
}

void level_start(World *w)
{
    Nav3dConfig c = nav3d_config_default();
    c.lo_x = -40; c.lo_z = -40; c.hi_x = 40; c.hi_z = 40;
    c.half = vec3(0.3f, 0.9f, 0.3f);
    c.step_height = tune.step_height;
    nav3d_build_begin(&w->nav, &c);   /* then nav3d_build_step each tick */
}

void walker_tick(World *w, Walker *m, Vec3 player_feet)
{
    const Nav3dWorld answers = { .user = &w->level, .trace = my_trace, .floors = my_floors };
    if (!nav3d_build_step(&w->nav, &answers, 6)) return;   /* still building: wait */
    nav3d_budget(&w->nav, 3000);                            /* once a tick, in the rules */
    const int here = nav3d_find(&w->nav, m->feet, 1.0f), goal = nav3d_find(&w->nav, player_feet, 1.0f);
    if (here < 0 || goal < 0) return;
    nav3d_select(&w->nav, goal);
    nav3d_reach(&w->nav, here);
    const int next = nav3d_downhill(&w->nav, here);
    if (next >= 0) m->aim = nav3d_pos(&w->nav, next);
}
```

**A door that opens or shuts at runtime.** Answer `barrier` the new way first (barrier i is one now, or not), then
relink round its box: `nav3d_relink_box(&w->nav, &answers, lo, hi)`. Only the links of the columns round the box (two
columns of margin, as the build's own cuts use) are made again, with the build's rules and in its order, and the
edge flags beside them: the map is the one a whole build would give, byte for byte (`<id>.nav3d` checks it over
seeded worlds, doors opening and shutting, overlapping doors and doors at the grid's border). The cost is the box's
columns, not the map's. Measured on a 254 x 254 column map (63,000 nodes, 1,650 solids gathered through `region`,
40 doors of 2 m): a whole build took 52 ms optimised and 1.2 s in a Debug build with ASan; a relink round one door
took 0.04 ms on average (0.15 ms at most) optimised, and 0.8 ms (3 ms at most) in the Debug build.
- The **nodes stay**: what may change in the box is what stands between columns (a barrier, a door's thin slab if the
  game traces it), not the floors or where a body can stand. A lift, or a floor that comes or goes, needs a build.
- Every barrier that changed must lie in the boxes relinked: relink each door that changed, each in turn.
- **The flow fields** stay true: a field whose search had met the relinked columns is made new (a kept one is searched
  again when next selected, under the limit of new searches a tick; the followed target's begin again at once), and
  every other field is kept, still right (a search that never met the columns used none of the links that changed).
- An unbuilt map, or one whose spread build is under way, is left alone: the build reads the barriers when it ends.
- A wanderer of `systems/walker3d.h` whose next step was chosen over a link a relink has since cut chooses again.

## Notes
- The body is one box for the whole map: a big monster that needs wider gaps needs a map of its own.
- **Walker kinds of other sizes.** A `Walker3Config` gives its kind a body of its own (`body_half_width`,
  `body_height`; 0: the bodies' tuning's): the walker moves, collides and is pushed apart (`walkers3_separate`) as that
  box, and its hit box defaults to it. A map built for the biggest body is safe for a smaller one but never shows it a
  way only it fits through (a vent): build a second `Nav3d` with `Nav3dConfig.half` the small body's and name it in
  `Walker3World.kind_nav[kind]`; each map keeps its own followed target, and the game sets each map's budget.
- **A pounce.** A kind with `leap_max` above 0 that chases and sees the target between `leap_min` and `leap_max`
  crouches (`WALKER3_EV_CROUCH`), springs in an arc `leap_height` high (`WALKER3_EV_LEAP`), bites once within
  `leap_reach` (`WALKER3_EV_BITE`, with `leap_damage`: hurt the target as for a HIT) and lands (`WALKER3_EV_LAND`).
  In the air it is an ordinary body, so a wall stops it. The state is `WALKER3_LEAP`, its part `Walker3.leap_phase`.
- **Held walkers.** `walkers3_hold(ws, i, true)` sets a walker aside (in a vent not yet burst): it stays in the pool,
  but the tick, the separation and `targets3_on_line` pass it by. `walkers3_hold(ws, i, false)` lets it go on as it
  was; `walkers3_wake(ws, i)` lets it go and sends it chasing at once.
- **Wandering costs the map no search.** A walker of `systems/walker3d.h` that wanders on the map walks its
  **links** a node at a time, a few metres ahead of it: straight on, a wall it meets kept on its right, round the
  corner, down the corridor and through the doorway on its right, never farther than `wander_radius` from its home
  (as the crow flies). One heading goes on from wander to wander, so it explores the level rather than pacing one
  room. A wanderer's cost a tick is a node lookup and at most two short `nav3d_line` checks; the flow fields are left
  to the chasers, so a crowd of wanderers never holds the chasers' search up. A pace slower than the body's friction
  lets it keep (`stop_speed * friction / ground_accelerate`) is raised a little above it.
- `nav3d_nearest_reachable(n, from, to)` gives the node nearest `to` that `from` can walk to: a walker with no way
  to its target can still go as near as it can.
- `nav3d_link_target`, `nav3d_step_cost`, `nav3d_dir_x` / `_z` and `nav3d_opposite` are public (inline), so a game
  can run a search of its own over the same map (bridges, detours round barrels).
- Tested headless by `<id>.nav3d` (`tests/test_nav3d.c`): a tiny world of boxes through the callbacks; the kinds'
  bodies, the pounce and the hold by `<id>.walker3d_kinds` (`tests/test_walker3d_kinds.c`).
