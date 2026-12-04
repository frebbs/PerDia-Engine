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
- **Barriers** (a locked door): no link crosses one.
- **Edges**: a node that cannot walk level to all 8 round it (the foot of a wall, the rim of a pit). A step from an
  edge costs `1 + edge_cost` times its length, so paths keep to the middle of a bridge and clear of corners.
- **Flow fields**: Dijkstra's search run backwards from a target node gives every node the length of the shortest walk
  to it. A walker steps to its neighbour with the shortest walk (`nav3d_downhill`). Six fields are kept at once, each
  searched only as far as it is needed (`nav3d_reach`) and resumed later, with a budget of nodes per tick
  (`nav3d_budget`), so a big map never stalls a tick.
- `nav3d_line`: whether a straight walk between two points stays on linked nodes (to cut corners off the flow's
  zigzag, or walk straight at a player in the open).

The map is plain data: fixed arrays, no pointers, no malloc, about 4.3 MB. Keep it in a static `World` (or make it
`static`), never on the stack. Building it is pure: the same answers give the same map, node for node.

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

## Notes
- The body is one box for the whole map: a big monster that needs wider gaps needs a map of its own.
- `nav3d_nearest_reachable(n, from, to)` gives the node nearest `to` that `from` can walk to: a walker with no way
  to its target can still go as near as it can.
- `nav3d_link_target`, `nav3d_step_cost`, `nav3d_dir_x` / `_z` and `nav3d_opposite` are public (inline), so a game
  can run a search of its own over the same map (bridges, detours round barrels).
- Tested headless by `<id>.nav3d` (`tests/test_nav3d.c`): a tiny world of boxes through the callbacks.
