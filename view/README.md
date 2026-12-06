# perdia_view: a window onto a generated world

`perdia_view` shows what the generators make, live, in a window: today the planet `perdia_gen` writes to a file, drawn
by the lit pass, refining round the camera as it comes down. It is the first **host** of PLAN.md with a window that is
not a game: it links the engine's library `perdia` (the files that depend on no game) and nothing else, and runs on
the host runtime (`src/core/host.h`: the window, the GPU, the 2D batch, a fixed-step loop and raw input). No menus,
saves, scores or game lists. The planet's ground is the library's (`render3d/planet_surface3d.h`); its export is `gen/`'s (`gen_planet.c`),
compiled into both hosts.

```sh
cmake --build build --target perdia_view
./build/view/perdia_view --seed 1977
```

```
perdia_view [planet] [--seed N] [--radius R] [--relief H] [--height M] [--frames N] [--snap FILE.bmp]
          [--tour NAME] [--lat D] [--lon D] [--heading D] [--sun D] [--capture WORD]
          [--rec PREFIX] [--rec-start F] [--rec-frames N] [--rec-fps 30]
```

| Option | Meaning | Default |
|---|---|---|
| `planet` | what to view (the only subject so far) | `planet` |
| `--seed N` | the planet's seed: the same seed is the same planet as `perdia_gen planet --seed N` | 1977 |
| `--radius R` | metres from the centre to the sea, 10 to 1,000,000 | 1000 |
| `--relief H` | metres from the sea to the highest ground, less than half the radius | 60 |
| `--height M` | the camera's first height above the highest ground, metres | twice the radius |
| `--frames N` | draw N frames and quit: an unattended run (no input read, the window never takes the keyboard) | run until Esc |
| `--snap FILE` | with `--frames`: save the last frame as a 1920 x 1080 `.bmp` | none |
| `--tour NAME` | a scripted camera, no keys but Esc and F: `orbit`, `descent` or `skim` (below) | the keys |
| `--lat D`, `--lon D` | where the tour (or the camera) starts: latitude and longitude in degrees (longitude round from +z towards +x) | the tour's |
| `--heading D` | the tour's way along the ground: degrees from north towards east | the tour's |
| `--sun D` | the sun, degrees round the planet's axis from the starting point: 0 is noon there, 90 sets in the east | the tour's |
| `--capture W` | what a saved frame (`--snap`, `--rec`) takes besides the world: `none`, `ui` (the panels as on screen), `show`, `all` | `none`: the world alone |
| `--rec PREFIX` | record frames as `PREFIX_00000.bmp`, `PREFIX_00001.bmp` ... (1920 x 1080, about 8 MB each); the run ends after the last | none |
| `--rec-start F` | the first frame recorded, counted from 0 | 0 |
| `--rec-frames N` | how many frames are recorded | 1 |
| `--rec-fps N` | frames a second of the fixed clock | 30 |

## The keys

| Key | What it does |
|---|---|
| left mouse drag | orbit: the ground follows the pointer |
| W / S, A / D | orbit ahead and back, left and right (slower the lower the camera) |
| Q / E | turn the heading |
| mouse wheel | height, in steps of 15 % of it: from four radii out to 3 m above the highest ground, never inside |
| N / P | next / previous seed |
| R | a random seed (from the clock: the viewer is a tool, not a deterministic world) |
| [ / ] | relief down / up by 10 % |
| X | export the planet as shown (seed, radius, relief) at level 4 to `planet-<seed>.glb` in the current folder |
| T | (hold) the sun goes round the planet |
| F | fullscreen on and off |
| Esc | quit |

N, P, R, [ and ] make the planet again: the old one is released first (its waiting jobs are taken out of the queue
and its running ones waited for, so no worker reads the old numbers), then a new one is made on the same queue of 4
workers. The export blocks: a "Writing" line is drawn first, the window stands still for the second or so it takes,
then a line gives the file's name and size.

The camera looks straight at the planet from high up and tips towards the horizon as it comes down; the lit pass's
near plane and the planet's choice of detail (eye, view, cone, the real picture's pixels) follow it. Over the picture
are two panels made of the engine's interface pieces (`src/ui/ui.h`, its clean style; `view_hud.c`): a readout at the
bottom left (the seed, the radius, the relief, the height above the ground below, the planet's patches, triangles,
deepest level, jobs building and pool, the frame's time, and the last export's line) and the keys at the bottom
right. A press or a turn of the wheel with the pointer over a panel is the interface's: it does not move the camera.

## Tours and recording

A tour is a camera that plays by itself: a pure function of its time (seconds since it began) and the planet's
numbers, so the same command shows the same pictures. Its time starts once the planet has settled for the first shot
(every patch that shot asks for built).

| Tour | What it shows | Its place by default |
|---|---|---|
| `orbit` | the whole planet from 3 radii, going round it at 20 degrees of longitude a second; the sun keeps its angle to the camera, so the terminator and the lit relief on the limb stay in the picture | lat 20, lon 0, sun 60 |
| `descent` | from 2 radii above a point down to 60 m above its ground in 6 seconds, in even steps of the logarithm of the height (fast high, slow low), eased at both ends; the view tips from the centre to just under the horizon on the way down, so the detail is seen refining | lat 45, lon 60, sun 60 |
| `skim` | a low flight along the great circle from the point at 75 m/s: 50 m over the ground's mean along the way and never less than 38 m over the ground near the camera (both smooth), looking ahead just under the horizon | lat 20, lon 30, heading 90, sun -45 |

Every tour eases in (its speed grows from 0 over 1.5 seconds). On a planet of 1 km the horizon lies far below the
level (19 degrees from 60 m up), so "towards the horizon" is measured from the horizon itself, not the level.

`--rec` records through the host's recorder (`src/core/host.h`): the clock is FIXED, every frame moves the world on by
exactly 1 / `--rec-fps` seconds whatever it took to draw and write, so a slow machine records as smoothly as a fast
one. While the clock is fixed, every frame waits until the planet has the detail its shot asks for, on a pool of 4096
patches instead of 2048 (a frame may take much longer than 1/30 s: nothing hurries). A low flight can ask for more
patches than even that pool holds; the most needed are kept, and which of the rest are may differ a little from run
to run with the worker threads' timing. A tour run with `--frames` alone runs on the same clock, so
`--frames 76 --snap x.bmp` is exactly frame 75 of a recording. A frame that cannot be written stops the run, logged,
with exit code 1.

A saved frame (`--snap`, `--rec`) shows the world alone: the two panels are drawn in the interface's layer, over the
finished picture, and are left out of it while the window goes on showing them. `--capture ui` puts them in as on
screen; `show` takes the layer made for showing, in which the viewer draws nothing yet, and `all` both
(`src/render/layer.h`; the host says it once in `HostDesc.capture_layers`).

```sh
./build/view/perdia_view --seed 1977 --tour orbit --rec out/f --rec-frames 150     # out/f_00000.bmp ... f_00149.bmp
```

## Adding something to view

A subject is a row of `VIEW_SUBJECTS` in `main.c` (a `ViewSubject`, `view.h`: its name and its make, update, draw,
release, ground, stats and export functions) and a file of its own, as `view_planet.c` is for the planet.
