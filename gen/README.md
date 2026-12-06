# perdia_gen: the headless host

`perdia_gen` makes a world's pieces from a seed with no window and no GPU, and writes them to a file another program
opens. It is the first **host** of PLAN.md that is not a game: it uses the engine's generators and none of its
runtime (it starts SDL with no subsystem: no video, no audio, no input).

Today it has one command, `planet`. A second generator is one more file here and one more row in the table of
commands in `main.c`. The planet's export (`gen_planet_export`, `gen_planet.c`) is kept apart from its command line
(`gen_planet_cli.c`), so another host calls it: the viewer (`view/`) writes the planet it shows. `perdia_gen` links the
engine's library `perdia` and no game (`perdia_add_host` in CMakeLists.txt).

## The planet

```sh
cmake --build build --target perdia_gen
./build/gen/perdia_gen planet --seed 1977 --out planet-1977.glb
# perdia_gen planet: seed 1977, level 4, 1536 patches, 1672704 vertices, 3145728 triangles, 84585388 bytes, 2.10 s -> planet-1977.glb
```

```
perdia_gen planet --seed N --out FILE.glb [--level L] [--radius R] [--relief H] [--workers W] [--no-color]
```

| Option | Meaning | Default |
|---|---|---|
| `--seed N` | any whole number 0 to 2^64 - 1: the same seed gives the same file, byte for byte, on every machine | (needed) |
| `--out FILE` | the file to write: replaced whole, or left as it was if the run fails | (needed) |
| `--level L` | 0 to 6: 6 x 4^L patches of 32 x 32 quads, all of one size | 4 |
| `--radius R` | metres from the centre to the sea | 1000 |
| `--relief H` | metres from the sea to the highest ground (less than half the radius) | 60 |
| `--workers W` | 0 to 8 threads building patches; the file is the same whatever the number | 4 |
| `--no-color` | no vertex colours: 24 bytes a vertex instead of 28 | colours on |

The defaults make a small planet with exaggerated relief, so its shape reads at a glance in a viewer.

Sizes, with colours (`perdia_gen planet --help` prints the same table; the seconds are a Debug build on the
development Mac, 4 workers):

| Level | Patches | Triangles | Bytes | Seconds |
|---|---|---|---|---|
| 0 | 6 | 12,288 | 331,328 (0.3 MB) | 0.01 |
| 1 | 24 | 49,152 | 1,322,556 (1.3 MB) | 0.03 |
| 2 | 96 | 196,608 | 5,287,460 (5 MB) | 0.12 |
| 3 | 384 | 786,432 | 21,147,048 (20 MB) | 0.5 |
| 4 | 1,536 | 3,145,728 | 84,585,388 (81 MB) | 2.1 |
| 5 | 6,144 | 12,582,912 | 338,338,736 (323 MB) | about 8 |
| 6 | 24,576 | 50,331,648 | 1,353,352,116 (1.3 GB) | about 35 |
| 7 | 98,304 | 201,326,592 | refused: a glTF binary file holds at most 4 GiB | |

Exit codes: 0 done (one summary line printed), 1 the file could not be written, 2 bad arguments (the reason printed).

### What is in the file

A glTF 2.0 binary file (`systems/gltf_write.h`): one scene, one node, one mesh of one primitive, with POSITION
(floats), NORMAL (floats, length 1) and COLOR_0 (four bytes a vertex, read as 0..1), and the triangles as 32-bit
vertex numbers. Positions are in metres in the planet's own frame: its centre at the origin, +y through its north
pole (a glTF viewer's up).

- **One level everywhere.** Every patch of the cube sphere (render3d/planet3d.h) at the same level, so their edges
  meet with no gap and the planet's skirts are left out.
- **Duplicate vertices on the seams.** Each patch keeps its own copy of its edge's vertices, so the edge's points
  appear twice (four times at a corner). The shape is closed, but a tool that counts connected pieces sees one a
  patch. Welding them into one vertex is a later step.
- **The same bytes for the same seed.** Patches are built as jobs on the job queue (core/jobs.h) in rounds, and
  written in a fixed order (cube face, then column, then row), never in the order the threads finish: `--workers 0`
  and `--workers 8` write the same file (the `engine.gen_planet_same` test checks).

The ground (the library's `render3d/planet_surface3d.h`, which a game can use too) is noise in doubles (core/noise3d.h): continents of fBm noise, ridged mountains
inland, a flat sea at the radius, and colours by height and slope (deep and shallow sea, a sandy shore, green
lowland, brown highland, bare rock where it is steep, snow on high ground, lower towards the poles). The seed also
chooses the continents' size and how much is land.

### Opening it in Blender

File > Import > glTF 2.0 (.glb/.gltf), and pick the file. Blender turns glTF's +y up into its own +z up. The planet
is a kilometre across: press numpad `.` (View Selected) to find it, and raise the viewport's Clip End (the N panel,
View) if its far side is cut off.

The vertex colours do not show in every shading mode:

- **Solid** mode: in the Viewport Shading popover, set Color to **Attribute**.
- **Material Preview** and **Rendered**: only through a material that reads the colour attribute (a Color Attribute
  node into the Base Color of the Principled BSDF). The file has no material, and Blender 4.5's importer then gives
  the mesh a "DefaultMaterial" that does this; a material without that node shows the planet plain grey.

## Building and tests

`perdia_gen` is built in the engine's own build (CMakeLists.txt, "The hosts"; not when a game includes the engine),
output at `<build>/gen/perdia_gen`. It links the library `perdia`, the engine files that depend on no game, and no
game's library.

- `engine.gen_planet`: a level-2 planet written, then read back by `tests/check_glb.py` (the file's structure and
  padding, its counts against the summary line, POSITION's min and max, every position within radius +- relief,
  unit normals, triangles facing out), and bad arguments refused.
- `engine.gen_planet_same`: one seed with 0 and 4 workers gives the same bytes; another seed other bytes.
- `<game>.planet3d` tests the patch function alone; `<game>.gltf_write` the writer alone.

`tests/check_glb.py check FILE --radius 1000 --relief 60` checks any planet file by hand.
