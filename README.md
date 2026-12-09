<h1 align="center">P E R D I A &nbsp; E N G I N E</h1>

<p align="center"><b>An engine for lit 3D worlds and games, written in C.</b><br>
First-person games, worlds from a seed, planets, stations and skies, drawn live in one lit, depth-buffered pass.</p>

<p align="center">
  <img src="docs/media/engine-hero.webp" alt="Four stretches of footage: first person in a sandy courtyard with trees, an arch and walkers, a dark hall lit by coloured lamps, a generated planet coming closer until its snow-capped mountains and a lake fill the view, and a black hole bending the stars behind it" width="800"><br>
  <sub>Four stretches of one engine, all drawn live: the courtyard and the lit halls of its example, a generated planet from the planet viewer, and a black hole in the labs.</sub>
</p>

<p align="center"><sub>C17 &middot; SDL3 &middot; SDL_GPU on Vulkan &middot; Linux &middot; no editor, no scripting language &middot; engine 0.131</sub></p>

<p align="center"><sub>Published from a private working repository in my own GitLab, which keeps the full history from the very first commit. This public copy is squashed at each release, so <a href="CHANGELOG.md">CHANGELOG.md</a> is the history here.</sub></p>

---

PerDia Engine is an engine for building lit 3D worlds and games in code. A game is a folder of C files and a few lists;
the engine owns the window, the renderer, sound, menus, settings, saves, controls and the test runner. It draws
everything in one lit, depth-buffered pass (sun shadows, thousands of lights, fog, sky, water, textured and shiny
surfaces, smoke and fire) and brings what a first-person game is made of: levels written as text, Quake-style movement,
doors, pickups, machines and walkers that fight back, a pack, save slots, an interface toolkit. Generators make
planets and terrain from a seed. It is for first-person games and games on foot, in a ship or on a station in lit 3D,
and for tools that show or export generated worlds.

The engine also drives simulations and tools on the GPU (compute shaders, Fourier transforms, neighbour grids, a million points drawn from GPU buffers, volumes and height fields) and hosts that teach (graphs, typeset maths, guided tours, narration).

Its sibling, **[PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine)**, is the engine for 2D and projected-3D arcade and space games (side views,
top-down rooms, shooters, flight in a projected 3D); this one is the engine for lit 3D with a depth buffer. A game
picks the engine whose kind it is.

## ▸ See it

Everything below is drawn by the engine's own programs: its example `halls/`, the planet viewer and the labs.

<table>
  <tr>
    <td width="50%"><img src="docs/media/halls-courtyard.webp" alt="First person through a red door into a courtyard of sand with trees, lamp posts, an arch and walkers, then to a glowing exit"><br><sub><b>The courtyard:</b> brush rooms, doors, walkers, sun shadows (the example, halls)</sub></td>
    <td width="50%"><img src="docs/media/halls-lights.webp" alt="A walk through dark halls lit by hundreds of small coloured lamps"><br><sub><b>Many lights:</b> hundreds of lamps shaded in one pass (halls)</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td width="33%"><img src="docs/media/view-orbit.jpg" alt="A small generated planet against stars and the Milky Way: blue seas, green lowland, brown highland and white snowy peaks, lit from one side"><br><sub><b>A planet from orbit:</b> made from a seed and a few numbers</sub></td>
    <td width="33%"><img src="docs/media/view-coast.jpg" alt="The same kind of planet from a few tens of metres up: snow-capped mountains above green slopes and a blue lake with a sandy shore, the readout of the viewer at the bottom left"><br><sub><b>The same planet, 60 m up:</b> eight levels finer below the camera; the readout is the viewer</sub></td>
    <td width="33%"><img src="docs/media/labs-wormhole.jpg" alt="A sphere in a starry sky showing the sky of another galaxy through it, with a thin bright ring and stars bent round its edge"><br><sub><b>A wormhole:</b> another sky seen through a sphere (the labs)</sub></td>
  </tr>
</table>

<table>
  <tr>
    <td width="33%"><img src="docs/media/labs-neighbours.jpg" alt="A glass box full of soft spheres coloured blue where a sphere is alone and red where it is crowded, a splash of them thrown up one side"><br><sub><b>A neighbour grid:</b> 262,144 spheres found by their neighbours on the GPU (the labs)</sub></td>
    <td width="33%"><img src="docs/media/labs-field.jpg" alt="A square tank of rippling water on legs over a lined screen, bright caustic rings spread on the screen below it"><br><sub><b>Water in a tank:</b> refraction and caustics from one GPU buffer (the labs)</sub></td>
    <td width="33%"><img src="docs/media/labs-graph.jpg" alt="A panel with a graph of a damped spring's position and velocity over time and, under it, its phase portrait as a fading spiral"><br><sub><b>A graph:</b> a spring in time and in phase, in the interface (the labs)</sub></td>
  </tr>
</table>

## ▸ What it can do

Each part below names the headers that do it and where to learn it. The labs (under "In the box") hold a small
world for each feature, so any of them can be seen and played alone.

### A first-person game

What a first-person game is made of is here: levels kept as text files, walkers that fire from range, units that stand or
hover, projectiles, a pack, save slots, snapshots and checkpoints, and the pieces of a HUD.

How to use it: [the first-person quick start](docs/guide/3d-quick-start.md) and [the depth cookbook](docs/guide/cookbook-depth.md),
then the example of the engine, `halls/`.

### One lit pass: lights, shadows, fog and sky

<p align="center">
  <img src="docs/media/halls-lights.webp" alt="A dark room in first person lit by hundreds of small coloured moving lights, a magenta spotlight sweeping across a wall" width="800"><br>
  <sub>Four hundred moving point and spot lights in the halls example, clustered over the screen.</sub>
</p>

`render3d/depth3d.h` draws the world in a depth-buffered pass with sun shadows in two cascades, 4x multisampling where the GPU has it,
fog, a space or planet sky with clouds, and an HDR target that the bloom and tone mapping of the engine then take.
`render3d/depth3d_lights.h` adds points and spots, clustered over the screen: up to 4,096 a frame, the 1,024 that matter most
shaded; only the sun casts shadows. Meshes kept on the GPU are drawn by instancing (`render3d/depth3d_mesh.h`), and anything
outside the camera or a shadow map is culled first (`render3d/depth3d_cull.h`).
How to use it: [the lit pass](docs/guide/3d-lit-pass.md) and [the depth cookbook](docs/guide/cookbook-depth.md), "Point lights"; the halls example, `PERDIA_HALLS_LIGHTS=400 ./build/halls/perdia_halls`.

The picture's look is the choice of a game or a host (`PostLook`, `renderer_set_look`): the bloom spreads a share of each bright pixel's light and makes none, with a ceiling so that one highlight or a heap of points glows no wider than a lamp, and a neutral tone map (`POST_TONE_NEUTRAL`) shows colours as they are and keeps the hue of bright ones. `Depth3Scene.highlight_max` caps a mirror's highlight, `Depth3Scene.reflect_studio` gives shiny faces a studio to mirror under a black sky, and `Depth3Scene.ambient_occlusion` shades corners and the ground under things.
How to use it: [the lit pass](docs/guide/3d-lit-pass.md); labs `LOOK`, `AMBIENT OCCLUSION` and `REFLECTIONS`.

### Textured surfaces with relief, shine and glow

<p align="center">
  <img src="docs/media/labs-surface.jpg" alt="A brick wall, a concrete ramp and a tiled floor in the lit pass, with sunlight raking across the bricks so that every mortar line catches the light" width="800"><br>
  <sub>Brick, tile and concrete laid by world position, lit by the sun.</sub>
</p>

A level made of brushes has no unwrapped meshes, so a surface (`render3d/depth3d_surface.h`) is found from the world:
colour, relief, shine and glow pictures are read by position on the face and blended on slanted ones, so neighbouring
brushes continue the bricks of each other with no seam. All surfaces are layers of two array textures, so every surface is one
draw. Pictures are decoded on worker threads and show when ready. Textured models (`render3d/depth3d_model.h`) read the same kinds of picture from their
own coordinates.
How to use it: [the lit pass](docs/guide/3d-lit-pass.md), "Textured surfaces"; labs `SURFACE` and `MODEL`.

### Shiny surfaces and reflections

<p align="center">
  <img src="docs/media/labs-reflect.jpg" alt="Five faceted spheres in a row on a dark floor under a starry sky, from a plain matte one on the left to a mirror on the right that shows the sky in each facet" width="800"><br>
  <sub>Five finishes from plain to mirror: the sky is mirrored in the shiny faces.</sub>
</p>

A surface or a vertex may shine (`depth3_material_shine`, `depth3_set_shine`). The pass draws the sky into a mipmapped cube map whenever
the sky changes and shiny faces mirror it, with highlights from the sun and the lamps; highlights are widened where a normal
changes within a pixel, so they do not shimmer. The work is in `render3d/depth3d_reflect.c`, switched by `Depth3Scene.sky_cube`.
How to use it: [the lit pass](docs/guide/3d-lit-pass.md); lab `REFLECTIONS`.

### Smoke, fire, beams and glass

<p align="center">
  <img src="docs/media/labs-blend.webp" alt="A walled yard with a small fire and a column of dark smoke rising behind a crate, a sweeping beam of light, and a pane of glass with the beam seen through it" width="800"><br>
  <sub>A fire and smoke, the beam of a lamp and a pane of glass, blended in the lit pass.</sub>
</p>

Blended quads (`render3d/depth3d_blend.h`) are drawn in a second sub-pass on the same targets: sorted far to near, depth-tested,
fogged and faded where they meet a solid, so smoke does not cut hard edges into walls. Fire, muzzle flashes and gas are made this way.
How to use it: [the lit pass](docs/guide/3d-lit-pass.md), "Blended things"; lab `BLEND`.

### Water and ground

<p align="center">
  <img src="docs/media/halls-water.webp" alt="A beach at dusk with a bright low sun glittering on a rough sea; red buoys, crates and a boat ride the waves" width="800"><br>
  <sub>A rough sea at dusk in the halls example: the sun glitters in it, and the boat and buoys ride the waves.</sub>
</p>

`render3d/depth3d_water.h` draws a sea to the horizon with waves made on the GPU from a few numbers, shore foam, shallows seen over the sand,
the sky and sun in it; the same waves are worked out on the CPU (`depth3_water_height_at`, `depth3_water_normal_at`), so a
boat bobs on the height the player sees. Ground is a height field kept on the GPU and drawn in nested rings round the eye
(`render3d/depth3d_terrain.h`).
How to use it: [the lit pass](docs/guide/3d-lit-pass.md), "Water"; the depth cookbook's "A sea with a boat bobbing on it";
`PERDIA_HALLS_WATER_DEMO=1 PERDIA_HALLS_WATER_SEA=rough PERDIA_HALLS_WATER_LIGHT=dusk ./build/halls/perdia_halls`.

### Planets and terrain from a seed

<p align="center">
  <img src="docs/media/view-descent.webp" alt="A generated planet with blue seas and white mountains seen from far away, then coming closer until a lake with a sandy shore and snow-capped mountains fill the view" width="800"><br>
  <sub>Down from two radii above a generated planet to a bay, in the planet viewer: the detail refines under the camera.</sub>
</p>

A whole planet is a cube sphere of patches in a quadtree (`render3d/planet3d.h`), refined round the eye and built as jobs on worker
threads (`core/jobs.h`) from a surface function of 3D noise in doubles (`core/noise3d.h`), placed in doubles so the same code draws
it from orbit and from a few metres up. The surface is the same on every machine. `perdia_view` shows a planet live with a free
camera and scripted tours; `perdia_gen` writes the same planet to a glTF file with no window and no GPU (`systems/gltf_write.h`).
```sh
./build/view/perdia_view --seed 42                                 # drag: orbit   wheel: height   N / P / R: seed
./build/gen/perdia_gen planet --seed 1977 --out planet-1977.glb    # no window, no GPU
```
Near the ground it goes on: the air from orbit to the street with night lights (`render3d/depth3d_air.h`, in any unit of length), a cloud deck (`depth3d_clouds.h`), a sea down to the beach (`depth3d_sea.h`), ground detail per pixel (`depth3d_ground.h`), forests, fields and hedges (`render3d/flora3d.h`) and a map-style camera (`render3d/planet_cam3d.h`). A town is made from a seed too: its plan (`systems/cityplan.h`), buildings from a lot and a use (`render3d/building3d.h`), the whole town with levels of detail (`render3d/town3d.h`), traffic on its roads (`render3d/traffic3d.h`) and skinned people and animals on its streets (`render3d/skin3d.h`).
How to use it: [view/README.md](view/README.md), [gen/README.md](gen/README.md); labs `PLANET 3D`, `PLANET AIR`, `CLOUDS`, `PLANET SEA`, `GROUND DETAIL`, `FOREST`, `CITY PLAN`, `BUILDINGS`, `TOWN`, `STREETS`, `PEOPLE`; [the lit pass](docs/guide/3d-lit-pass.md), "A whole planet".

### Black holes and wormholes

<p align="center">
  <img src="docs/media/labs-black-hole.webp" alt="A black hole with a bright accretion disc bent over its top and under its bottom against a starfield, then the same black hole against a daytime sky and a night sky" width="800"><br>
  <sub>A black hole in three skies: bent light, a boosted disc, stars bent round it.</sub>
</p>

A black hole in the sky (`Depth3Scene.hole`) has its rays traced through the orbit equation of Schwarzschild in the shader of the sky: the shadow, the photon
ring, the disc bent over the top and under the bottom, the approaching side brighter and bluer. `render3d/blackhole3d.h` holds the same physics in C
for the tests. A wormhole (`Depth3Scene.wormhole`, `render3d/wormhole3d.h`) shows the sky of another galaxy through a sphere, its rays traced on the CPU into a table the shader reads.
How to use it: [the depth cookbook](docs/guide/cookbook-depth.md), "A black hole in the sky"; labs `BLACK HOLE` and `WORMHOLE`.

### GPU compute for simulations

<table>
  <tr>
    <td width="50%"><img src="docs/media/labs-fft.jpg" alt="Three squares side by side: a turning square, its spectrum as a bright cross with a hot centre, and the potential of four masses drawn as nested contour lines with deep wells"><br><sub><b>The Fourier transform:</b> a field, its spectrum and the potential of four masses, on the GPU (FFT)</sub></td>
    <td width="50%"><img src="docs/media/labs-gpu-written.jpg" alt="A disc of twenty thousand small crates laid in spiral rows on a dark green sea, all of it written by compute shaders"><br><sub><b>Written on the GPU:</b> a sea and its crates, from compute shaders (GPU WRITTEN)</sub></td>
  </tr>
</table>

`render/gpu_compute.h` runs compute shaders on the frame's command buffer, with 2D and 3D textures and storage buffers that they write and any shader reads; a host may bring its own shaders. Built on it: a Fourier transform in 1D, 2D and 3D (`render/gpu_fft.h`: 2.8 ms for 256^3 there and back on an RX 7900 XT) with a periodic Poisson solver for gravity (`render/gpu_poisson.h`); a neighbour grid rebuilt every frame (`render/gpu_neighbours.h`, `render/gpu_scan.h`, `assets/shaders/engine_neighbours.glsl`: about 0.2 ms to build and 0.8 ms to search a million particles on an RX 7900 XT); and meshes and instances that a compute shader writes and the lit pass draws without the CPU (`render3d/depth3d_gpu_run.h`). `render/gpu_budget.h` weighs every GPU buffer and texture before SDL is asked, and refuses what would pass the budget of the program or leave the card too little memory.
How to use it: labs `COMPUTE`, `FFT`, `NEIGHBOURS`, `GPU WRITTEN` and `GPU BUDGET`; [engine work](docs/guide/09-engine-work.md).

### Drawn straight from GPU buffers

<table>
  <tr>
    <td width="33%"><img src="docs/media/labs-points.jpg" alt="A spiral galaxy of four hundred thousand stars in pink, white and gold, with a dark cube in front of it, under a starry sky"><br><sub><b>Point sets:</b> 400,000 stars, one draw call (POINTS)</sub></td>
    <td width="33%"><img src="docs/media/labs-volume.jpg" alt="A glowing blue and orange cloud rising from a tiled floor beside a grey post, under stars"><br><sub><b>A volume:</b> a cloud ray-marched in the lit pass (VOLUME)</sub></td>
    <td width="33%"><img src="docs/media/labs-isosurface.jpg" alt="A blue shiny drop above and below an orange ring on a grey tiled floor, lit as a solid"><br><sub><b>An isosurface:</b> the skin of a field at one level (ISOSURFACE)</sub></td>
  </tr>
</table>

What a compute shader writes is drawn from where it lies. A point set (`render3d/depth3d_points.h`) is a storage buffer of soft round spots, read by the vertex shader by number: a million points are one draw call, where a retained mesh stops at 32,768 copies. A volume (`render3d/depth3d_volume.h`) is a box filled by a 3D texture and ray-marched, and may be drawn as a lit surface at one level of its field. A height field (`render3d/depth3d_field.h`) is a grid of values drawn as water in a tank, with refraction to a lined floor, caustics by the lens law, a tint, reflection of the sky and glints, and the water may stand on a glass floor over a screen that it focuses; or as a coloured map.
How to use it: labs `POINTS`, `VOLUME`, `ISOSURFACE` and `FIELD`.

### Vast ranges of scale

<p align="center">
  <img src="docs/media/labs-vast-scale.jpg" alt="A faint cube of blue dots round a glowing orange point in black space, a scale bar of 200 thousand light years at the lower right" width="800"><br>
  <sub>A box of 10^23 m with a camera that zooms to a planet; the scale bar is in light years.</sub>
</p>

`render3d/vast3d.h` gives a host a camera that zooms from hundreds of megaparsecs to a planet: places in two levels (an anchor and an offset in doubles), a zoom at the same pace at every scale, a fly-to path, scale layers cross-faded and a scale bar in AU, parsecs or light years. `render3d/depth3d_vast.h` draws relative to the eye, and a point set may be split into chunks so that a galaxy stays steady seen from any of its stars. `render3d/orient3d.h` gives a mirrored camera basis for a world that is right-handed.
How to use it: lab `VAST SCALE`.

### Interfaces that teach

<table>
  <tr>
    <td width="50%"><img src="docs/media/labs-formula.jpg" alt="A page of typeset equations in three columns, with a large fraction in the middle whose denominator is lit in blue"><br><sub><b>Typeset maths:</b> fractions, roots, sums and integrals laid out as a textbook does, parts lit by name (FORMULA)</sub></td>
    <td width="50%"><img src="docs/media/labs-ui-teach.jpg" alt="A small panel of controls, a readout with a lit frame and a blue arrow pointing at it from a coach card that says step 4 of 6"><br><sub><b>A guided tour:</b> a lit piece and an arrow from the card (UI TEACH)</sub></td>
  </tr>
</table>

The interface learned to explain itself. Graphs (`ui/ui_graph.h`) draw series against time and one against another as a phase portrait, and never print "nan". Panels can be moved and folded by a person, and the interface has its own size (`ui_set_scale`); a panel taller than its room scrolls (`ui/ui_scroll.h`); every slider and stepper number can be scrubbed, typed and held (`ui/ui_number.h`). `ui/ui_teach.h` has hover tips, sections that open, a spotlight and a coach card for a guided tour with an arrow to what it lights, and the arrow may point at a place the caller gives. `render/formula.h` and `ui/ui_formula.h` lay out and draw maths written as TeX-like markup, with named parts that are lit and hovered; `ui/ui_drag.h` has cards dragged into slots and into order.
How to use it: [screens and HUD](docs/guide/05-screens-and-hud.md); labs `GRAPH`, `UI PANELS`, `UI SCROLL`, `UI NUMBERS`, `UI TEACH`, `FORMULA` and `UI DRAG`.

### Hosts: programs that are no game

A host is a program that uses the engine and is no game (`core/host.h`). It keeps its options like a game's: display, graphics and access pages with a saved `settings.cfg` (`core/host_settings.h`, `ui/ui_settings.h`), and a mixer (`audio/host_audio.h`) with a narrating voice, sounds, live sources pulled on the audio thread and a duck that lowers the rest while the voice speaks. `PERDIA_HIDDEN=1` runs it with no window on any screen, for recording and tests. A host's own shaders are compiled with it (`perdia_add_host ... SHADER_SOURCES`), and a project outside the engine can build hosts alone.
How to use it: [engine work](docs/guide/09-engine-work.md); labs `HOST SETTINGS` and `HOST AUDIO`.

### Built on it: PerDia Physics

<table>
  <tr>
    <td width="33%"><img src="docs/media/physics-hydrogen.jpg" alt="A hydrogen orbital as a faint glowing cloud of orange, pink and blue lobes meeting at a red nucleus among stars"><br><sub><b>Hydrogen:</b> an orbital cloud ray-marched by compute shaders</sub></td>
    <td width="33%"><img src="docs/media/physics-milky-way-earth.jpg" alt="The Earth seen from space with Australia and New Zealand in orange and green and the seas in deep blue"><br><sub><b>The Earth:</b> a world turning in the Milky Way world</sub></td>
    <td width="33%"><img src="docs/media/physics-kilonova.jpg" alt="A great blue cloud of debris thrown out round a bright point with a narrow white jet through it, among stars"><br><sub><b>A kilonova:</b> two neutron stars merging, drawn from GPU buffers</sub></td>
  </tr>
</table>

PerDia Physics is a program built on the engine: thirty-nine experiments in lit 3D, each showing one law of nature, with twenty-four spoken maths lessons, guided tours and narration. The heavy work is on the GPU: orbital clouds ray-marched by compute shaders, up to two million stars and dark matter drawn from GPU buffers. Most of versions 0.100 to 0.131 were built for it, and every such feature went into the engine with a lab of its own. It lives in a repository of its own.

### Shapes, props and fittings

<p align="center">
  <img src="docs/media/labs-props-skin.jpg" alt="Crates, rolling and hazard-striped barrels, a pillar, a wall panel, rocks, pickups and lamp posts standing in front of a brick wall on a tiled floor, some plain and some wearing textured skins" width="800"><br>
  <sub>Built props, plain and skinned: the pictures ride with each prop as it turns or tumbles.</sub>
</p>

Ready-made things come from a params struct with an engine default and your colours: trees, rocks, crates, barrels, wall panels, pillars, arches, doors, keycards, pickups,
lamp posts (`render3d/props3d.h`) and ten fittings: console, pipe run, vent, locker, tank, ceiling light, railing, girder, rubble and hull fragment (`render3d/props3d_fittings.h`).
Each may wear a skin and has its solid. Shapes from a few numbers come from `render3d/lathe3d.h` (a profile turned round an axis, a beam swept along a path, rows of windows)
and `render3d/facet3d.h` (panelled, chamfered, bent facets with a finish by colour); `render3d/habitat3d.h` bends a flat deck into a spinning ring.
How to use it: [the world toolset](docs/guide/3d-world-toolset.md); labs `PROPS SKIN`, `LATHE 3D`, `FACETED SHAPES`, `SPINNING HABITAT`.

### Machines from rigid parts

<p align="center">
  <img src="docs/media/labs-machines.webp" alt="A walker, a crawler, a turret, a drone and a strider on a grey plain: legs plant their feet, heads and guns turn to a target" width="800"><br>
  <sub>Walker, crawler, turret, drone and strider: feet plant, heads turn, parts can fly apart.</sub>
</p>

`render3d/mech3d.h` poses five machines as armour on joints: a walker, a crawler, a turret, a drone and a strider. Legs are solved to plant their feet (a gait steps them without sliding),
heads and guns turn to a target, armour wears surfaces and wear, and a machine that dies is thrown apart by `mech3_burst`, each part tumbling to rest on the floor.
A game reads the muzzle and eye points the rig works out, for its bolt and its sight.
How to use it: [the world toolset](docs/guide/3d-world-toolset.md); lab `MACHINES`.

### Walkers, turrets, drones and shots

<p align="center">
  <img src="docs/media/halls-store.jpg" alt="First person in a lit store room: a green-faced walker with glowing eyes stands close, a red door and a pillar behind it, a pistol at the lower right" width="640"><br>
  <sub>A walker in the halls example, which finds its way on the walking map.</sub>
</p>

`systems/nav3d.h` builds a walking map of any world from the questions of the game itself (a box trace, the floors under a point) and keeps flow fields over it;
`systems/walker3d.h` walkers wander, chase round walls and up stairs, strike from close or fire from range and keep their distance; `systems/units3d.h` adds units that stand and turn (a turret) and
hover (a drone); `systems/projectiles3d.h` are shots that fly through the trace of the game; `systems/targets3d.h` numbers all of them alike. Doors, keys, pickups and explosive barrels are in
`systems/doors3d.h`, `systems/pickups3d.h` and `systems/hazards3d.h`.
How to use it: [walkers and their way](docs/guide/3d-walkers-nav.md); labs `WALKERS`, `UNITS`, `PROJECTILES`.

### On foot: movement, brushes and the weapon in hand

The player moves as in Quake (`physics/pmove3d.h`) through the trace of the game over convex brushes (`physics/brush3d.h`), found fast through a grid (`physics/brushgrid3d.h`);
doors and lifts are brushes moved by an offset (`physics/mover3d.h`); a long repeating corridor builds its solids round each move (`physics/repeat3d.h`).
The weapon in hand sways, bobs, kicks and rises from a few numbers (`render3d/viewmodel3d.h`), and camera rigs switch between first person, third person, orbit and top (`render3d/rig3d.h`).
How to use it: [solids and movement](docs/guide/3d-solids-and-movement.md); labs `WEAPON VIEW`, `REPEATING TRACK`.

### Levels as text, read again when saved

<p align="center">
  <img src="docs/media/labs-level-text.jpg" alt="A level seen from above with its ceilings left out: a hall, a store and a yard of rooms with doorways, steps, a ramp, a glowing light with a yellow cell, crates and a spawn marker" width="800"><br>
  <sub>A level from a text file, seen from above in the LEVEL TEXT lab.</sub>
</p>

A level is a text file: rooms, walls, boxes, ramps, steps, repeated rows, lights, things at places, objectives and links, in the statements of the engine and the words of the game
(`systems/level3d_text.h`, [the format](docs/level_format.md)). The file is read again every time it is saved (`core/filewatch.h`); a mistake keeps the level before and shows the
line and the reason.
How to use it: [the format](docs/level_format.md); lab `LEVEL TEXT`; edit its `labs/data/lab_level.level` while it runs.

### The interface

<p align="center">
  <img src="docs/media/labs-ui-screen.jpg" alt="A settings panel with three tabs, a switch, a slider and a stepper in a neon style, over a dark world with labels pinned to circling bodies and arrows at the edge" width="640"><br>
  <sub>Pieces, pinned labels and an options screen over a live world, in a style read from text.</sub>
</p>

The interface (`ui/ui.h`) is made of pieces: panels, readouts, bars, buttons, switches, sliders, steppers, choices and lists, used with the pointer, the keys or a pad, in a style read from a text file
(`ui_style_parse`, `assets/styles/`), drawn after the post-effects in a layer of its own (`render/layer.h`) in a real font (Inter, baked into a distance-field atlas at build time: `render/sdffont.h`) or the vector font.
Labels can be pinned to things in the world and picked (`render/uiview.h`); the title, settings, pause and other screens are tables of parts that a game moves and restyles (`ui/screen_layout.h`);
dialogue, scripts and a journal are driven by text (`ui/dialogue.h`, `systems/script.h`, `systems/journal.h`).
How to use it: [screens and HUD](docs/guide/05-screens-and-hud.md); labs `UI`, `UI SCREEN`, `SDF FONT`, `TITLE LAYOUT`.

### Saving: slots, checkpoints, quick save

<p align="center">
  <img src="docs/media/labs-snapshot.jpg" alt="Three panels: a world of five bouncing dots, a checkpoint kept in memory as 193 bytes, and a save as 195 bytes of a world of 1156 bytes, each drawn as a grid of dots" width="640"><br>
  <sub>A running world kept as bytes: a checkpoint in memory and a save, each about a sixth of the world.</sub>
</p>

`systems/snapshot.h` keeps a running world as bytes for a checkpoint or a mid-level save: the game registers plain-data blocks, the empty places of a pool cost almost nothing, and a decode is all or nothing
(format, version, level key and every CRC are checked before a byte is written). Save slots (`systems/slots.h`) and their screen (`ui/slot_list.h`) keep the progress of a story; `ui/pack.h` is a pack of slots.
How to use it: [the rules, lists and numbers](docs/guide/03-rules-and-lists.md), "Snapshots" and "Save slots"; labs `SNAPSHOT`, `SLOT LIST`, `PACK`.

### What a game is made of: rules, tuning, events, screens

Rules live in a World that is a pure function of its seed and its inputs: no drawing, no sound, no clock. The tick runs 60 times a second; the rules push events, and the engine turns them into sounds,
stats and achievements through lists that the game supplies. Numbers that a designer tunes are in a tuning file baked in at build time (`core/tuning.h`; a Debug build reads it again on F7); sound effects are synthesised from a list (`audio/sfx.h`).
The title, settings, controls (rebindable), achievements and high-score screens come with the engine.
How to use it: [the files of a game and a tick](docs/guide/02-files-and-tick.md), [the rules, lists and numbers](docs/guide/03-rules-and-lists.md).

## ▸ In the box

### Examples and hosts

<table>
  <tr>
    <td width="50%"><img src="docs/media/halls-courtyard.webp" alt="First person through a red door into a courtyard of sand with trees, lamp posts, an arch and walkers, then to a glowing exit"><br><sub><b>PerDia Halls</b> (`halls/`): the example of the lit pass and the world toolset: brush rooms, a courtyard, walkers, a red key. Also the game the tests of the engine are built with.</sub></td>
    <td width="50%"><b>The starter</b> (`starter/`): a blank first-person walk through one lit room, which `tools/new_game.py` copies into the repository of a new game.<br><br><b>Hosts</b>, programs that are no game: `perdia_view` (`view/`), a planet live in a window, and `perdia_gen` (`gen/`), a planet written to a file with no window and no GPU. They link the library `perdia` and no game.</td>
  </tr>
</table>

### The labs: one small world for each feature

One program, `perdia_labs` (`labs/`), holds a lab for each engine feature, 78 of them, so a feature can be seen, played and tested on its own. Each is one file, `labs/game/lab_<name>.c`, in a group; a group is the
unit of testing (`ctest -R labs.<group>`). [labs/README.md](labs/README.md) says what each shows.

| Group | Labs |
|---|---|
| `lit`: the lit pass | AMBIENT OCCLUSION, ANCHORED, BLACK HOLE, BLEND, CLOUDS, COMPUTE, FACETED SHAPES, FFT, FIELD, GPU BUDGET, GPU WRITTEN, GROUND DETAIL, ISOSURFACE, LATHE 3D, LOOK, MESH REFILL, MODEL, NEIGHBOURS, NOISE 3D, PLANET 3D, PLANET AIR, PLANET CAMERA, PLANET SEA, PLANET SURFACE, POINTS, PROPS SKIN, REFLECTIONS, SPINNING HABITAT, SURFACE, VAST SCALE, VOLUME, WEAPON VIEW, WORMHOLE |
| `world`: things that live in a level | BUILDINGS, CITY PLAN, FOREST, LEVEL TEXT, MACHINES, PACK, PEOPLE, PROJECTILES, REPEATING TRACK, STREETS, TOWN, TOWN CAMERA, UNITS, WALKERS |
| `ui`: the interface | DIALOGUE, FORMULA, GRAPH, HOST SETTINGS, JOURNAL, LAYERS, SCREEN LAYOUT, SCRIPT, SDF FONT, STORY FRONT END, THEME FACE, TITLE LAYOUT, UI, UI DRAG, UI NUMBERS, UI PANELS, UI SCREEN, UI SCROLL, UI TEACH, VECFONT |
| `save` | SAVE SLOTS, SLOT LIST, SNAPSHOT |
| `controls`, `sound` | POINTER STICK, WANTS BACK; HOST AUDIO, SYNTH |
| `basics` | BAKE TEXT, EFFECTS, HELLO, JOBS |

<table>
  <tr>
    <td width="33%"><img src="docs/media/labs-model.jpg" alt="A textured sphere with brown and blue panels and a glowing cyan band beside a plain grey sphere on a tiled floor"><br><sub><b>Model:</b> detail from pictures, beside a plain mesh</sub></td>
    <td width="33%"><img src="docs/media/labs-facet.jpg" alt="A wall of raised silver panels, a lathed column with a glowing band and a curved parapet with a yellow rail under a starry sky"><br><sub><b>Faceted shapes:</b> panels, chamfers, a bent arc, a finish by colour</sub></td>
    <td width="33%"><img src="docs/media/labs-lathe3d.jpg" alt="A tank, a dome with lit windows, an upright blue ring and a tapering pylon on a tiled floor"><br><sub><b>Lathe 3D:</b> shapes from a profile and a path</sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-habitat.jpg" alt="The inside of a spinning ring habitat: the floor climbs up and over ahead and behind, with pillars and a wall of tiles"><br><sub><b>Spinning habitat:</b> walk a flat deck, the picture bends</sub></td>
    <td width="33%"><img src="docs/media/labs-pack.jpg" alt="Eight inventory slots, two holding diamond-shaped items, a cursor on one empty slot and counters below"><br><sub><b>Pack:</b> stacks, a key to a slot, a cursor</sub></td>
    <td width="33%"><img src="docs/media/labs-slot-list.jpg" alt="A NEW GAME screen with four save slots, one marked record damaged and one complete, in a neon style"><br><sub><b>Slot list:</b> new asks before it overwrites, load refuses what the game refuses</sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-sdffont.jpg" alt="The same words in two weights of a real font and in the vector font, at sizes from 12 to 96, with kerning pairs and tabular digits"><br><sub><b>SDF font:</b> Inter from a distance-field atlas, beside the vector face</sub></td>
    <td width="33%"><img src="docs/media/labs-weapon-view.jpg" alt="A white gun in first person over a floor of tiles with a cube beside it and a tracer flying away"><br><sub><b>Weapon view:</b> sway, bob, kick and raise from a few numbers</sub></td>
    <td width="33%"><img src="docs/media/labs-vast-scale.jpg" alt="A faint cube of blue dots round a glowing orange point in black space, a scale bar of 200 thousand light years at the lower right"><br><sub><b>Vast scale:</b> a camera from a box of 10^23 m down to a planet</sub></td>
  </tr>
  <tr>
    <td width="33%"><img src="docs/media/labs-volume.jpg" alt="A glowing blue and orange cloud rising from a tiled floor beside a grey post, under stars"><br><sub><b>Volume:</b> a cloud ray-marched in the lit pass</sub></td>
    <td width="33%"><img src="docs/media/labs-isosurface.jpg" alt="A blue shiny drop above and below an orange ring on a grey tiled floor, lit as a solid"><br><sub><b>Isosurface:</b> the skin of a field at one level, lit as a solid</sub></td>
    <td width="33%"><img src="docs/media/labs-ui-teach.jpg" alt="A small panel of controls, a readout with a lit frame and a blue arrow pointing at it from a coach card that says step 4 of 6"><br><sub><b>UI teach:</b> a lit piece and an arrow from the coach card</sub></td>
  </tr>
</table>

### Tools

| Tool | What it does |
|---|---|
| `tools/new_game.py` | Makes the repository of a new game from the starter, with its own CLAUDE.md and two helper agents |
| `tools/check.sh` | The quiet check: build, tests, only failures and one summary line (below) |
| `tools/check_games.sh` | The gate before a release: the engine, the examples and the starter as they are and as a generated game |
| `tools/capture_media.py` | Makes every picture and clip of this page from the shots files in `docs/media/`, on a fixed clock, with a throwaway profile; it also drives programs of other repositories (`exe:`) and the host programs (`args:`) |
| `tools/api_index.py` | Writes the reference pages in `docs/reference/` from the public headers; a test fails when a page differs |
| `tools/check_docs.py`, `tools/check_parts.py`, `tools/check_sizes.py`, `tools/check_words.py` | The tests of the documents, the include rules of the parts, the size limits and the game-free words of the engine |
| `tools/bake_font.c`, `tools/bake_tuning.py`, `tools/bake_text.cmake` | Build-time bakes: the real font, the tuning, a text file into the program |
| `tools/release/` | Packs a Linux release of a game with its own SDL 3 and a launcher that says what is missing |
| `tools/gen_sfx.py`, `tools/gen_music.py`, `tools/process_sprite.py` and others | Asset tools for games |

### Tests

| Tier | Command | What it runs |
|---|---|---|
| Quick | `tools/check.sh build quick` | Builds, then every test not labelled `slow` (144 of the 154 tests of the default build); for while a change is written |
| Full | `tools/check.sh build full` | Every test, once, when a change is finished |
| Gate | `tools/check_games.sh <build>` | The engine, halls, labs and the starter (as it is and as a generated game); before a release |
| By hand | `ctest -R labs.lit`, `cmake --build build --target tidy` | One lab group; clang-tidy |

Most of the engine is tested with no GPU: the renderers can record what they would draw (a collecting mode), so tests check vertices and runs. Every lab is started, played by its bot for ten seconds,
replayed from the same seed and compared byte for byte, and drawn into a collecting renderer. A Debug build adds AddressSanitizer and UBSan, and a ledger counts every GPU object and fails the run on a leak.

## ▸ Make a game

One command makes a new game in its own repository, which builds, runs and passes its tests before a line of its own:
```sh
tools/new_game.py "My Game"                     # a game in ../my-game, beside the engine
cd ../my-game && cmake --preset debug && cmake --build build && ./build/engine/my_game/my_game
```
<p align="center">
  <img src="docs/media/new-game-title.jpg" alt="The title screen of a game just made by new_game.py: the name MY GAME above the menu of the engine" width="640"><br>
  <sub>A game seconds old: its name on the title, its own save folder, ready to play.</sub>
</p>

It starts from the starter, a first-person walk through one lit room, with the menus of the engine round it; what the game becomes is settled in its DESIGN.md. [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md) is the guide:
[starting a game](docs/guide/01-start.md), [the files of a game and a tick](docs/guide/02-files-and-tick.md), [the cookbook for every game](docs/guide/cookbook-shared.md) and [for a lit 3D game](docs/guide/cookbook-depth.md),
the 3D chapters ([quick start](docs/guide/3d-quick-start.md), [the lit pass](docs/guide/3d-lit-pass.md), [solids](docs/guide/3d-solids-and-movement.md), [walkers](docs/guide/3d-walkers-nav.md), [the toolset](docs/guide/3d-world-toolset.md)),
[testing](docs/guide/08-testing.md), [engine work](docs/guide/09-engine-work.md) and [releases](docs/guide/10-releases.md); [the reference](docs/reference/README.md) has every public function.

What a game draws from the eye, in the code of the starter (`starter/game/world_draw.c`): every face of every brush into the lit pass.

<!-- from: starter/game/world_draw.c -->
```c
/* The faces of every visible brush: each face of a convex solid is a convex polygon. */
static void draw_brushes(Depth3 *d, const Level *l)
{
    static const Color COLORS[MAT_COUNT] = { { 0.30f, 0.31f, 0.34f, 1 }, { 0.42f, 0.44f, 0.48f, 1 }, { 0, 0, 0, 1 } };
    static const Depth3Pattern PATTERNS[MAT_COUNT] = { DEPTH3_PATTERN_GRATING, DEPTH3_PATTERN_PANELS, DEPTH3_PATTERN_PLAIN };
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        if (b->material == MAT_CLIP || b->material < 0 || b->material >= MAT_COUNT) continue;
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, COLORS[b->material], 0.0f, PATTERNS[b->material]);
        }
    }
}
```

A game names the engine version it needs; an older engine refuses to configure it, and every build records the commit of the engine. What a game builds that another could use is moved into the engine, with a test and a lab, so the next one starts with it.

## ▸ How it is organised

The engine is a library plus the games and hosts built on it. Its source (`src/`) is in layers (`core`, `render`, `render3d`, `physics`, `input`, `audio`, `ui`, `systems`, `states`) and in four **parts**, which a game takes by including their headers:

| Part | Holds | May include |
|---|---|---|
| `core` | The window and GPU, input, audio, the pieces of the interface, the fonts, saves, scores, tuning, the job queue | itself |
| `fps` | The lit pass, props, rigs, brushes and movement, the walking map, walkers, doors and pickups: what a first-person game uses | `3d`, `core` |
| `3d`, `2d` | The projected 3D (painter's order) and 2D renderers, physics and maps | `core` |

`tools/check_parts.py` (test `engine.parts`) checks every include against the part lists in `CMakeLists.txt` with no exceptions; `tools/check_words.py` keeps game words out of the engine. The `2d` and `3d` parts
are code of the arcade kind and remain in `src/` until they are cut out; the lit engine does not need the `2d` part.

**The contract.** A game supplies lists as headers that the engine includes (actions, events, sounds, stats, tuning, words) and a few functions: `world_update` (the rules, 60 times a second with a fixed step, pure: it never draws, plays or reads a file) and `world_draw` (a frame, from the World and the fraction of a tick).
The rules push events; the engine hands them to the sound, stats and achievements listeners. Because the World is a function of its seed and its inputs, tests run it headless, a bot and a demo replay it, and a recording takes frames on a fixed clock that are the same on every run.
Work that a frame cannot afford goes to a fixed job queue (`core/jobs.h`); nothing in the game loop allocates. Programs that are no game use `core/host.h` the same way.

Every file starts with a block saying its job, written for a reader with basic C; a file is at most 800 lines and a function 80 (a test enforces it); the engine is built and checked by people and AI coding agents working in parallel branches. [ARCHITECTURE.md](ARCHITECTURE.md) has the layers, the contract and the diagrams in [docs/diagrams/](docs/diagrams/README.md).

## ▸ Build and run

Linux with a Vulkan GPU. Needs CMake 3.26 or newer, Ninja, a C17 compiler (GCC or Clang), SDL3, Python 3 and `glslc` (or `glslangValidator`). On macOS (Metal) `tools/setup_macos.sh` installs what is needed ([docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md)); the Linux machine of [docs/HARDWARE.md](docs/HARDWARE.md) is where it is checked.
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug     # halls and labs; "-DPERDIA_GAMES=halls;labs;starter" adds the starter
cmake --build build
./build/halls/perdia_halls          # the example game
./build/labs/perdia_labs            # the labs: Tab next, L the list
./build/view/perdia_view            # the planet viewer
tools/check.sh build quick          # the quiet check: build, quick tier, failures and one summary line
```
In a Debug build `PERDIA_LAB=<name>` opens one lab and `PERDIA_LAB=group:lit` keeps the labs of a group; `PERDIA_SCENE=bot` plays a scene with the bot and `PERDIA_SNAP=<path> PERDIA_SNAP_AT=4,12` saves frames, so a picture can be taken with no keyboard.
A Debug build has the sanitizers (`-DPERDIA_SANITIZE=OFF` turns them off); a Release build is for measuring (F12 shows the performance overlay, `PERDIA_BENCH=1` runs the benchmark).
[DEVELOPERS.md](DEVELOPERS.md) has everything for building, testing and working on the engine. The pictures and clips on this page were recorded on a Ryzen 9 9950X with a Radeon RX 7900 XT under Linux (Vulkan, Mesa RADV).

## ▸ Status and roadmap

**Version 0.131.** Solid: the lit pass and everything under "What it can do" has a header, a reference page, a test and a lab; the default build passes its tests on the Linux machine.
Not solid, and said plainly: it is pre-1.0 and its contract may change (each [CHANGELOG.md](CHANGELOG.md) entry says what a game does); it has been checked on Linux with Vulkan only (the macOS and Metal path is documented, not part of the current checks);
the `2d` and `3d` parts of the arcade kind are still in `src/`, to be cut out piece by piece; options chosen in the overlay of a game are not saved between runs; gamepad input for hosts and a few other limits are open debts in [TECH_DEBT.md](TECH_DEBT.md).

Built since 0.79: a planet from orbit to the street (air and night lights, a cloud deck, a sea down to the beach, forests, fields and close-up ground; a map-style camera), a town from a seed (its plan, buildings from a lot and a use, levels of detail, traffic and people on its streets), skinned and animated people and animals. Since 0.100: GPU compute and its maths (a Fourier transform, a Poisson solver, a neighbour grid, a prefix sum, meshes written on the GPU, a memory budget); points, volumes, isosurfaces and height fields drawn straight from GPU buffers; the picture's look (a glow that spreads light, a neutral tone map, ambient occlusion, a studio to mirror); a camera across vast ranges of scale; interfaces that teach (graphs, scrolling panels, numbers scrubbed and typed, tips, guided tours, typeset maths, dragging); and hosts with settings, sound and hidden runs. Each has its lab; [CHANGELOG.md](CHANGELOG.md) has the details.

Still to be built here: a glow picture of a surface off a rig, particles in the lit pass, a game event with a 3D point, exposure and bloom set in the scene. Then levels that respond (links, lights that live, fire, lifts), sound and music,
a viewer for a world being built, and players and agents that share one kind of input (a person, a bot, a replay, a peer). [PLAN.md](PLAN.md) has the steps.

Its sibling, **[PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine)** (1.0), is the engine for 2D and projected-3D arcade and space games.

## ▸ Licence and credits

Code: MIT ([LICENSE](LICENSE)). Third-party code and the font: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) (Inter, in `assets/fonts/`, is under the SIL Open Font License 1.1). The engine ships vectors and code, not art: the pictures on this page are its own drawing, recorded by `tools/capture_media.py`.
