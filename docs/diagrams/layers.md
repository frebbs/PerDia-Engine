# The layers

The engine's code is in `src/`, one folder a layer. A layer includes only the layers drawn below it here (ARCHITECTURE.md,
"The engine's layers"), plus the game's contract headers (`game/...`), which every layer may read. `core` is two things,
drawn apart: its **base** (`math.h`, `rng`, `hash.h`, `noise`, `config.h`, `paths`, `tuning`, `events`, `startup`,
`words.h`) is included by every layer and includes none above it, and **the App** (`app`, `app_dev.c`, `bench`, `snap`)
holds everything (the renderer, the input, the audio, the save, the scores, the screen stack), so it includes nearly
every layer, and the screens include it in turn. Two written exceptions, the dotted arrows: `render3d/landdraw.h` reads
`physics/heightmap.h` (the land it draws), and `core/tuning.c` reads its file with `systems/kvfile.h`.
`src/defaults/game/` holds the lists a game may leave out.

```mermaid
flowchart TD
    app["core, the App: app.h, app.c, app_dev.c, bench, snap (holds the renderer, input, audio, save, scores and the screen stack)"]
    states["states: the screens (title, launch, play, pause, settings, scores...)"]
    systems["systems: save, scores, achievements, stats, rack, run rules, nav3d, doors3d, pickups3d, hazards3d, walker3d"]
    ui["ui: menus, toasts, theme, HUD anchors, inventory, speech, radar, minimap, reticle"]
    audio["audio: mixer, synth, music, event to sound"]
    physics["physics: 2D ground, tilemap, flow..., 3D collide3d, brushes, pmove3d, heightmap... (from render3d: math3d.h only)"]
    input["input: keys, pad, mouse, actions, rebinding"]
    render3d["render3d: views, painter, meshes, clipping, depth3d, shape3d, props3d"]
    render["render: renderer, post effects, font, neon lines, sprites, particles, camera"]
    base["core, the base: math, rng, hash, noise, config, paths, tuning, events, startup, words"]
    game[("game/ lists: game_info.h, events.def, tuning_list.h, actions.def...")]
    app <--> states
    states --> systems --> ui --> audio --> physics --> input --> render3d --> render --> base
    render3d -. "landdraw.h reads heightmap.h" .-> physics
    base -. "tuning.c reads with kvfile.h" .-> systems
    base --- game
    render --- game
    states --- game
```

The arrows point from a layer to the next one it may include; a layer may include any layer further down the chain too
(`app <--> states`: the App and the screens include each other). The source lists by part are in
[the parts](parts.md); a test of the layers is a later step of the restructure plan
([RESTRUCTURE_PLAN.md](../RESTRUCTURE_PLAN.md)).
