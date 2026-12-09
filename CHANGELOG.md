# Changelog: what each engine version changes for a game

For a game built on PerDia Engine (named Neon Kit up to 0.54; the entries before 0.55 keep the names of their time). The
engine's version is `VERSION` in `CMakeLists.txt`; a game names the version it needs as `PERDIA_GAME_NEEDS_ENGINE` in its
`game.cmake` (since 0.44 a newer one than the engine's stops the configure).

**The rule (decided 2026-11-30):** the contract may change, and no compatibility shim is kept. When a version changes what a
game supplies or calls, the entry below says exactly what to change ("Must"), the examples, the starter and the
outside game in the gate are changed in the same branch, and TECH_DEBT.md's migration notes say what an older game does.
Other games catch up when they are next worked on.

Newest first. "Must" = the game does not build or behaves differently until it is done. "May" = new and optional.
A branch writes its entry under `## Unreleased

## 0.131 (2026-12-09): air in any unit of length

- Depth3Air works in any unit of length: its floors are a share of its radius, not a metre (`test_depth3d_air`, any
  unit; a scaled-unit world's air was thousands of km thick).
- Migration: none.

## 0.130 (2026-12-09): water over a glass floor and a screen

- **May:** a height field's water can stand on a clear GLASS FLOOR over a SCREEN (`Depth3FieldWater.screen`,
  `screen_reach`, `frame`): the light goes on through the glass and is bent again out of the water; a lamp at H spreads
  the picture M times, so the screen is 1/M^2 as bright and the lens kd/M strong (light conserved). The eye sees the
  screen through the water; it is also drawn round the tank as one quad, with the frame's shadow and the lamp's own
  light past it. `depth3_field_screen_light` is the CPU sum, tested against the lens law; the FIELD lab's tank stands on
  legs over a screen.
- Migration: none (screen 0 is the old opaque floor).

## 0.129 (2026-12-09): meshes and instances written on the GPU

- **May:** meshes and instances written on the GPU: `depth3_mesh_init_gpu_written` (a mesh whose vertex buffer a
  compute shader writes), `depth3_instances_buffer_create`/`_upload`/`_release`, `depth3_gpu_instance` and
  `depth3_mesh_draw_gpu` (a run of copies from a shader-written buffer, one instanced draw a pass, shadows, culled by
  one sphere; at most 16 a frame). New `render3d/depth3d_gpu_run.h`; `Depth3Mesh.gpu_written`. Lab: GPU WRITTEN.
- Migration: none (added only).

## 0.128 (2026-12-09): height fields: water in a tank

- **May:** height fields in the lit pass (`render3d/depth3d_field.h`): a grid of values in a GPU buffer a compute shader
  may write, drawn by a vertex shader that reads it. Two looks: water in a tank (refraction to a lined floor, caustics
  by the lens law from a lamp or the sun, Beer-Lambert tint, Fresnel reflection of the sky cube and the studio, glints)
  and a coloured map. Pure CPU sums tested against the lens law (`tests/test_field3d.c`); the FIELD lab.
- Migration: none.

## 0.127 (2026-12-09): numbers scrubbed, typed and held

- **May:** every `ui_slider` and `ui_stepper` number can be SCRUBBED (press and move left or right: a range in 400
  units, faster with speed, Shift x0.1, Ctrl x10, on the step and in range, a left-right pointer; a click without
  movement is a click as before; touchpads too), TYPED (double click, or Enter on the focused number: a small field;
  Enter keeps, clamped and on the step; Esc cancels) and HELD (an arrow held repeats, accelerating to tens and
  hundreds where the range has room). `ui/ui_number.h`; the UI NUMBERS lab; `halls.ui_number`.
- `UiInput` gains fine, coarse, edit and text[]; `HostInput` and `Input` gain the typed keys (and Shift/Ctrl).
  The labs' demo may run longer (demo_seconds up to 3600; the labs use 1200).
- Migration: Enter on a focused stepper now opens its text field (a pad's confirm still adds one). A host that reads
  raw keys for its own shortcuts skips them while `ui_wants_keys()` is true.

## 0.126 (2026-12-09): mirrored camera bases

- **May:** `basis3_mirrored` and `basis3_is_mirrored` (`render3d/orient3d.h`) give a host whose world is right-handed
  (x right, y up, z towards the viewer) a camera that draws it as seen. The lit pass, the interface's views and vast
  views draw a mirrored `Depth3Scene.view` as given; camera-facing blended quads keep their pictures the right way
  round through one. No lab: two small helpers, tested in `test_render3d` and `test_depth3d_blend`.
- Migration: none (nothing changes for a game whose camera keeps right = up x forward).

## 0.125 (2026-12-09): graphs that never print "nan", clang quiet

- **May:** the top line of `ui_graph` and `ui_plot_xy` shows each series' newest FINITE value (for a plot, the newest
  pair with both values finite), and a dash "-" when there is none; it no longer prints "nan" after a bad sample. New:
  `ui_series_latest_finite` (the newest finite sample) and `ui_graph_format` (a value as the graphs write it: three
  significant figures, "-" for NaN or an infinity).
- Builds with zero warnings under clang 23: the `-Wenum-float-conversion` warnings in the traffic and flora3d files and
  the forest lab are gone (enum constants cast to the float type they already converted to; no change in behaviour).
  TD-050 resolved; TD-053 opened (other readouts that print with printf).
- Migration: none.

## 0.124 (2026-12-08): panels that scroll, text that fits, a quieter look

- **May:** PANELS THAT SCROLL (`ui/ui_scroll.h`; lab `UI SCROLL`, group ui; test `ui_scroll`). A panel whose rows are
  taller than the room the picture leaves it (its height less its margins; `ui_panel_max_height` gives it less) keeps
  the room's height and its rows scroll inside it, cut cleanly at its edges with a soft fade where there is more: the
  wheel or a touchpad over it (a slider or stepper under the pointer still takes the wheel first), a slim bar that is
  dragged or pressed, the keys and a pad (the focus walking to a piece out of sight scrolls to it; the bar is a focus
  stop of its own), eased, kept per panel. `ui_panel_footer` starts a foot that never scrolls (the coach card's
  buttons are one); `ui_scroll_to`, `ui_scroll_to_last` and `ui_last_panel` steer and read it. A spotlight or a lit
  formula part in such a panel is scrolled into view once. A piece out of sight is neither pointed at nor drawn. A
  panel that fits looks and draws exactly as before.
- **May:** CLIPS in the renderer (`render/layer.h`: `renderer_set_clip`, `renderer_put_clip`, `renderer_clip`,
  `renderer_run_clip`; `render/renderer_patch.h`: `renderer_rewrite_clip`): what is drawn while a clip is in force is
  cut to its box by a GPU scissor, with an optional fade at its top and bottom (ui.frag); a change of clip starts a run.
- **Must** (a game that used it): `UI_PARAGRAPH_LINES` is gone; `ui_paragraph` shows every line, however many (a long
  word breaks after a dash or a slash). `renderer_draw_runs` and `renderer_draw_overlay` take the target's size.
- Text that fits: card buttons (`ui_card_button`) show four lines of their words, then end at a word with "..." and
  carry the whole text as their tip; tips hold 20 lines, a coach task 8.
- The look (a game that keeps its own `UiStyle` is not changed): `UiStyle.text_title` (a panel's title: the top of a
  type scale, never below `text_heading`), `.title_bold` and `.shadow` (a soft shadow under a panel), also as
  `text_title`, `title_bold` and `shadow` in a style file. The clean and default (holo) looks have more padding and
  line height, round panels with a soft shadow, quieter rules and softly round buttons; the default's panels were
  square with a line round them. A game that built its `UiStyle` from zero gets no shadow and titles at the heading's
  size.

## 0.123 (2026-12-08): a GPU memory budget

- **May:** A GPU MEMORY BUDGET (`render/gpu_budget.h`; lab `GPU BUDGET`, group lit; test `perf`). Every buffer,
  texture and transfer buffer made through the ledger's wrappers (`gpu_create_buffer`, `_texture`, `_transfer`) is
  weighed BEFORE SDL is asked, and refused (NULL, SDL not called, nothing written as made) when the program's live GPU
  bytes would pass its budget (min(8 GB, 45 % of the card), `PERDIA_GPU_BUDGET_MB` overriding it) or the card would be
  left with less than 2.5 GB free (at most a quarter of the card; read from `/sys/class/drm/card*/device/mem_info_vram_*`
  at most every 100 ms, where amdgpu or xe writes them; elsewhere only the budget applies). The first refusal of each
  tag is logged with its numbers; all are counted: `GpuLedgerTotals.refused` and `.refused_bytes`,
  `GpuLedgerTag.refused`, `gpu_ledger_refused` (how many, and the latest tag, for a host to tell the person), the
  ledger's log line, and a third GPU line on the performance overlay when any were refused. The decision is pure
  (`gpu_budget_decide`, `gpu_budget_program_limit`, `gpu_budget_reserve`); `gpu_budget_set_program_limit` sets
  the budget from code.
- **Fixed:** a hidden run that captured (a snapshot, a recording, `--frames`) filled the card's memory in seconds,
  outside the GPU ledger: nothing held the CPU back, and every frame's download into the capture's transfer buffer,
  still in use by the GPU, made SDL add another buffer of the capture's size behind it (about 1 GB a second at
  1920 x 1080; SDL never gives them back). Each captured frame now waits for the one before it
  (`renderer_capture_download`), and an offscreen renderer that does not capture lets the GPU be at most two frames
  behind (`RENDERER_OFFSCREEN_IN_FLIGHT`). Measured with the kernel's per-process numbers: a hidden capture run of
  the labs stays at about 250 MB instead of passing 7 GB in six seconds.
- **Must** (a game or host that makes GPU objects through the wrappers): handle a NULL from every create (skip the
  pass, keep the CPU's answer, show nothing): a refusal by the budget returns NULL like a failure of the GPU.

## 0.122 (2026-12-08): hidden runs

- **May:** HIDDEN RUNS (`core/host.h`; test `hidden_run`): `PERDIA_HIDDEN=1` or `HostDesc.hidden` runs with no
  window on any screen and no way to take the focus: SDL's offscreen video driver, a hidden window never claimed by
  the GPU, every frame drawn into a texture (`renderer_init_offscreen`) that snapshots and recordings read; no
  waiting for the display, no input, no sound from a host, no startup dialog. The App runs every snapshot run hidden
  (`PERDIA_HIDDEN=0` shows it); `perdia_view` runs `--frames` and `--rec` hidden. Benchmarks and `--check` stay
  visible unless `PERDIA_HIDDEN=1` (a hidden benchmark does not time presenting).
- **Must** (a host calling `host_open_window_and_gpu` itself): it takes a `hidden` argument after `focusable`. A host
  sets `.hidden` in its `HostDesc` for its unattended runs, and must not start SDL's video itself before
  `host_init`.

## 0.121 (2026-12-08): a camera across vast ranges of scale

- **May:** A CAMERA AND DRAWING ACROSS VAST RANGES OF SCALE (`render3d/vast3d.h`, `render3d/depth3d_vast.h`; lab
  `VAST SCALE`, group lit; test `vast3d`), for a host that zooms from hundreds of megaparsecs to a planet. Places in
  two levels (an anchor and an offset in doubles: a point 1 m from the eye at 1e20 m drawn to a micrometre); a target
  camera keeping the logarithm of its distance (eased zoom at the same pace at every scale, zoom at a point, a fly-to
  on van Wijk and Nuij's zoom-out, pan, zoom-in path that can follow a moving goal, `vast3_camera_arrived`); the
  target rebased onto the nearest of a host's declared anchors (`vast3_camera_rebase_nearest`, `vast3_camera_rebase`);
  drawing relative to the eye in units of the view (`vast3_scene`, `vast3_points_frame`); scale layers cross-faded
  in log scale (`vast3_layer_weights`); a scale bar in AU, parsecs or light years (`vast3_scale_bar`,
  `vast3_format_length`). The lit pass is unchanged: its depth was already reversed with no far plane.
- **May:** POINT SETS IN CHUNKS (`Depth3Points.chunks`, `chunk_count`, `chunk_points`; `vast3_points_chunks`): a
  set split into runs of neighbouring points, each read with its own offset from a table worked out in doubles each
  frame, so a galaxy is steady seen from any of its stars (a neighbour off by 7 px in one frame, 0.12 px chunked, at
  4K). Sets without chunks are drawn as before.
- Migration: nothing to change for existing games; a host using the vast camera declares its anchors and calls
  `vast3_camera_rebase_nearest` after `vast3_camera_tick`.

## 0.120 (2026-12-08): a GPU neighbour grid and a GPU prefix sum

- **May:** A NEIGHBOUR GRID ON THE GPU (`render/gpu_neighbours.h`; lab `NEIGHBOURS`, group lit; test `neighbours`):
  particles counting-sorted into a uniform grid in a box or a hashed grid without bounds, rebuilt every frame (count
  with atomics, scan, scatter), leaving each cell's count and start, the particles' order and sorted positions; any
  compute shader searches the 27 cells round a point through `assets/shaders/engine_neighbours.glsl`
  (`NB_FOR_EACH_NEIGHBOUR`). A search's radius is at most `neighbour_grid_reach` (a hair under the cell; 3 % under
  for a hashed grid, whose particles stay within 65536 cells of its origin). About 0.2 ms to build and 0.8 ms to
  search a million particles on an RX 7900 XT. `gpu_neighbours_check` holds it to the CPU reference.
- **May:** `render/gpu_scan.h`: the exclusive prefix sum of a GPU buffer, up to 2^26 numbers. CPU references
  `core/neighbours.h` and `core/prefix_sum.h`; `gpu_compute_split_groups` for dispatches of more than 32768 groups.
- The engine's shader folder is now an include path of every shader (`perdia_add_shader`): a game's or host's shader
  may `#include "engine_neighbours.glsl"` and the other engine includes by name (a game's own `engine_*.glsl` would be
  taken first); a change to any of them recompiles every shader.
- Labs: the list of the labs' GPU releases (`lab_gpu_on_release`) grows instead of stopping at a fixed 16, so every
  lab the demo or NEXT LAB opens has its GPU objects freed at quit (a long demo ended with GPU LEAK lines);
  `LAB_GPU_MAX_RELEASES` is removed. Nothing a game supplies or calls changed.

Migration: nothing to change.

## 0.119 (2026-12-08): a Fourier transform and a Poisson solver on the GPU

- **May:** A FAST FOURIER TRANSFORM ON THE GPU (`render/gpu_fft.h`; lab `FFT`, group lit; test `fft`): complex to
  complex, 1D, 2D and 3D power-of-two grids (sides to 4096, at most 2^27 cells: 512^3 is 1 GiB), in place in a
  storage buffer of vec2 floats, forward and normalised inverse; one dispatch an axis, whole lines in shared memory,
  radix 4. `gpu_fft_run_real` reads every imaginary part as 0 on the first axis (real data). The 32 KB long-line
  shader (lines of 2048 and 4096) is optional: a GPU that refuses it keeps sides to 1024 (`gpu_fft_supports`).
  `gpu_fft_check` compares with the CPU, `gpu_fft_time` times it: about 2.8 ms for 256^3 there and back, 23 ms for
  512^3, on an RX 7900 XT. The test runs a C copy of the shader's index maths against the CPU transform on 14 shapes,
  and reads the shader files to keep its constants equal (`gpu_fft_uniforms`, `gpu_fft_twiddles`).
- **May:** A PERIODIC POISSON SOLVER ON THE GPU (`render/gpu_poisson.h`): phi_k = -4 pi G rho_k / k^2 with the
  mean's mode zeroed, the potential and optionally the pull (g_x, g_y, g_z), spectral or finite differences
  (`POISSON_SPECTRAL`, `POISSON_FINITE`); for a particle-mesh simulation. About 5 ms for 256^3 with the pull.
- **May:** the same in doubles on the CPU (`core/fft.h`, `core/poisson.h`), the reference the tests and checks use;
  `gpu_compute_submit_wait` and `gpu_compute_buffer_read` (`render/gpu_compute.h`) for checks that wait for the GPU.
- Nothing a game supplies or calls changed. A game built with `SHADERS` gets the new engine shaders beside it.

## 0.118 (2026-12-08): dragging pieces

- **May:** DRAGGING PIECES FOR THE INTERFACE (`ui/ui_drag.h`; lab `UI DRAG`, group ui; test `ui_drag`): cards that
  are picked up and slots that take them (in the layout with `ui_drag_card` / `ui_drag_slot`, or at a box the
  caller gives each pass with `ui_drag_slot_at`: a gap in a drawn formula, a place on a graph), and a row of cards
  put in order by dragging (`ui_drag_sort`). The caller owns which card lies where: `ui_drag_end` reports the drop,
  and the caller keeps it or calls `ui_drag_reject` (the card shakes and glides back); `UiDragAnswer` does the
  keeping for cards, slots and an answer key, with tries counted. Works with the pointer (held, or tap then tap), the
  keys and a gamepad; still with REDUCE FLASHING, and `UiDrag.still` takes the glides away. A card or a slot is lit
  by its name (`ui_spotlight`), so the coach card's arrow points at it. Nothing a game supplies or calls changed.

## 0.117 (2026-12-08): typeset maths

- **May:** TYPESET MATHS IN THE INTERFACE (lab `FORMULA`, group ui; tests `formula`, `ui_formula`).
  `render/formula.h`: a formula written as a line of TeX-like markup (fractions, powers and indices, roots, brackets
  that grow, Greek, dots, arrows, hats and bars over letters, sums, products and integrals with limits, the usual
  signs, words) is laid out as a textbook prints it into a caller-owned `Formula`, pure and without allocation
  (`formula_layout`), and drawn by `formula_draw`. `\part{name}{...}` names a part: lit by name, found by name or
  under a point. Too wide, a formula is made smaller, then broken at its outermost signs; malformed markup is shown as
  its plain text. `ui/ui_formula.h`: `ui_formula` (rows of a panel), `ui_formula_at` (a place and a size), a
  `UiFormula` of the boxes and the part under the pointer, `ui_formula_part` (a `UiRect`, as `ui_spotlight_at`
  takes), `ui_formula_tip` (a hover tip for one part). The real font now bakes Greek and the signs of mathematics
  Inter has (`SDFFONT_BAKED_EXTRA`, 74 more glyphs a face).
- **Must** (only code that reads the baked font tables itself): `SdfBakedKern.left` / `.right` are 16 bits, a pair's
  sort key is `left * 65536 + right`, `SDFFONT_BAKED_GLYPHS` is 265 (`SDFFONT_BAKED_BASIC` is the old 191).

## 0.116 (2026-12-08): an arrow from the coach card

- **May:** AN ARROW FROM THE COACH CARD, AND TARGETS THAT ARE NO PIECE (`ui/ui_teach.h`; lab `UI TEACH`, six steps;
  test `ui_teach`). `ui_coach` draws an arrow from the card to what is lit (the accent with a rim of the other
  lightness, nodding with the light, still with REDUCE FLASHING, over everything); `UiCoach.no_arrow` turns it off
  for a step. `ui_spotlight_at(ui, rect)` and `ui_point_at(ui, x, y, radius)` light a box or a point the caller
  gives each pass (a projected point of its world, a place on a graph), after its usual `ui_spotlight` call: lit and
  pointed at with no lag, the card standing still beside it while it moves. `ui_arrow_plan` is the arrow's geometry
  as a pure function, `ui_coach_arrow` the arrow of the pass. A target beyond the picture is pointed at up to the
  edge.
- **Must** (nothing to build; what is seen changes): a tour's card stands 88 units from its lit piece (was 26) with
  the arrow between; `.no_arrow = true` on a step keeps the old look. `UiCoach.spare` is two bytes (was three);
  `Ui.teach_spare` is gone.

## 0.115 (2026-12-08): sound for hosts

- **May:** SOUND FOR HOSTS (`audio/host_audio.h`; lab `HOST AUDIO`, group sound; tests `host_audio`,
  `host_settings`). `HostDesc.audio` opens a mixer into `Host.audio` (off, and every call a no-op, with no device
  and in unattended runs): a narrating VOICE (`host_audio_voice_play` / `_stop` / `_pause` / `_playing` /
  `_paused` / `_position` / `_length`: one Ogg Vorbis clip by path, decoded on a worker thread, replaced with a
  short fade that always completes; a clip counts as playing no longer than its length plus 2 s of real time, so a
  lost device cannot hold a host that waits for it), SOUNDS (`host_audio_sound_add` / `_load` / `_play`), LIVE
  SOURCES pulled on the audio thread (`host_audio_live_add` / `_set_gain` / `_remove`; samples that are not
  finite play as silence) and a DUCK that lowers the rest while an audible voice speaks (`host_audio_set_duck`,
  `audio/duck.h`). `HostSettings`: `volume_master`, `volume_voice`, `volume_sounds` (0..100) and `narration`,
  in `settings.cfg` (a file without them keeps 80, 100, 70 and on); `ui_settings_sound` and
  `ui_settings_sound_page`. `AUDIO_SAMPLE_RATE`, `AUDIO_CHANNELS` and `AUDIO_MIX_FRAMES` are now in
  `audio/audio_out.h` (`audio/audio.h` includes it); the game mixer's sound is unchanged.
- **Must** (only a host with a `UiSettingsWords` table of its own that shows the SOUND page): add `narration`,
  `volume_master`, `volume_voice`, `volume_sounds` and `sound_note`.

## 0.114 (2026-12-08): a volume drawn as a lit surface

- **May:** A VOLUME AS A LIT SURFACE (`render3d/depth3d_volume.h`, "A SURFACE"): `Depth3Volume.surface` (a level
  above 0), `surface_shine`, `surface_gloss`. The march stops where the texel's a times the density first reaches
  the level (the field's isosurface, refined by halving the last step five times); there the texel's rgb is the
  surface's colour, its normal is the field's gradient, and it is lit by the sun (with its own shadow on itself,
  from a short march towards the sun through the same field), the ambient light, a highlight and the scene's
  studio. For the skin of an orbital, a star or a drop from the texture a compute shader already fills. It is
  still drawn in the blended sub-pass and writes no depth. Lab `ISOSURFACE`.
- Migration: nothing to change.

## 0.113 (2026-12-08): ambient occlusion

- **May:** AMBIENT OCCLUSION in the lit pass: `Depth3Scene.ambient_occlusion` (its strength: 0 none, the default;
  1 as measured; up to 2) and `ambient_occlusion_radius` (metres a thing shades what is near it; 0.5). Corners,
  creases and the ground under a thing get less of the ambient light, so things stand on the floor instead of
  floating over it. Worked out from the opaque picture's depth at half size (`engine_ao3d.frag`: twelve samples
  on a turned spiral), blurred among pixels of like depth and multiplied into the opaque picture before the
  blended quads, volumes and point sets, whose light is not darkened; what glows is left alone. It rides on the
  blended sub-pass (a scene that asks for it runs that pass even with nothing blended). The LOW quality preset
  turns it off. Lab `AMBIENT OCCLUSION`.
- Migration: nothing to change.

## 0.112 (2026-12-08): the picture's look: a glow that spreads light, a neutral tone map, a studio to mirror

- **Behaves differently:** THE GLOW SPREADS LIGHT AND MAKES NONE. The bloom's levels were ADDED to each other, so a
  bright pixel came back up to six times over (once a level) and its glow drowned what was near it; they are now
  MIXED with weights that add up to 1 (`bloom_up.frag`), and `bloom_strength` is the share of a bright pixel's
  light laid round it as glow, whatever the number of levels. The glow also has a CEILING: a pixel counts for at
  most `bloom_ceiling` (12) in it, so a sharp highlight or a heap of additive points glows no wider than a lamp.
  A game whose look leaned on the old sum raises `bloom_strength` (below).
- **Behaves differently:** A HIGHLIGHT HAS A CEILING (`Depth3Scene.highlight_max`, 6 by `depth3_scene_default`; 0:
  none). A polished face's highlight was up to 65 times its light (a point of light in a mirror: a white flash);
  it is now cut off at the ceiling, as a light with a size is mirrored: a small even disc. Satin faces, whose peak
  is under it, are unchanged.
- **May:** `PostLook` (`render/postfx.h`) and `renderer_set_look` / `renderer_look` (`render/renderer.h`): the
  picture's look as a game's or a host's own choice: `bloom_strength`, `bloom_threshold`, `bloom_spread` (how much
  of the glow goes to the wider levels), `bloom_ceiling`, `exposure` and `tone`. `POST_TONE_FILM` is the curve as
  before; `POST_TONE_NEUTRAL` (the Khronos "PBR Neutral" curve) shows colours up to about 0.76 as they are and
  compresses brighter ones with their hue kept (a bright red stays red where the film curve turns it orange, then
  white): for a picture that must be read. Lab `LOOK`.
- **May:** `Depth3Scene.reflect_studio`: shiny faces mirror a photographer's studio (a dark floor, grey walls, a
  soft lamp overhead, a strip of light on one wall), a formula of the direction that needs no cube map: for a world
  under a black sky, where a mirror showed nothing but its highlights. Lab `REFLECTIONS` (FIRE: sky, studio, none).
- Migration: a game that read or wrote `PostFx.bloom_strength`, `bloom_threshold` or `exposure` uses
  `renderer_look` and `renderer_set_look`. For the old amount of glow, set `bloom_strength` to about 3.

## 0.111 (2026-12-08): point sets, drawn straight from a GPU buffer

- **May:** `render3d/depth3d_points.h`: POINT SETS in the lit pass. `depth3_points(d, &set)` draws `count` points of
  a storage buffer (`Depth3Point`, 32 bytes: place, radius, HDR light) as soft round spots facing the eye, their light
  added to the picture, depth-tested against the opaque scene and never written. The vertex shader reads each point
  from the buffer by its number, so the CPU lists nothing per point per frame and a set is one draw call: a million
  points where a retained mesh stops at 32,768 copies. The buffer is the caller's: `depth3_points_buffer_create` makes
  one a compute shader (`render/gpu_compute.h`) may write, `depth3_points_upload` fills one from the CPU. A point
  smaller than `min_pixels` is drawn at that size and dimmed so its light is kept; one larger than `max_pixels` is
  drawn at that size. Sets are drawn in the blended sub-pass, before the quads and the volumes or (`over`) after
  them; at most 16 a frame. A collecting pass keeps the frame's sets (`depth3_point_sets`). Lab `POINTS`: 400,000
  stars from one buffer.
- Decided 2026-12-08: the engine is GPU first (CLAUDE.md, "Working rules").
- Migration: nothing to change.

## 0.110 (2026-12-06): no line of the interface under a unit thick

- The interface's frames (a switch's box, the focus mark, the spotlight) and a panel's edge are never drawn thinner than one unit: a small interface (`ui_set_scale` 0.5 to 0.7) on a 1080p screen drew lines under a pixel wide, and the rasteriser kept some sides of a box and dropped others. No change for a game.

## 0.109 (2026-12-06): a titled panel's title row in ui_last_box

- `ui_last_box` just after a panel with a title opened gives its title row (it gave the thin rule under the title), so a caller can draw an icon in the title. No change for a game.

## 0.108 (2026-12-06): pieces that teach

- May: **pieces that teach** (`ui/ui_teach.h`; lab UI TEACH, group ui; test `ui_teach`): `ui_tip(ui, text)` gives the piece placed just before a hover tip (after `UI_TIP_DELAY` of the pointer resting on it, or while the keys' focus is on it; placed beside it, clear of the other panels; the words copied); `ui_more(ui, label)` is a row that opens and closes a section, kept open by the Ui (`ui_more_set`, `ui_more_is_open`); `ui_spotlight(ui, label)` lights up a piece, a readout or a panel by its label or title with a pulsing frame over everything (`ui_spotlight_box`); `ui_coach(ui, &card)` draws one step of a guided tour beside the lit-up piece (a step bar, a title, words, a task whose mark ticks when done, BACK / NEXT / END TOUR and an optional button of the caller's; the words in a `UiCoachWords` table) and returns what was pressed; `ui_card_button` is a tall button with a line of smaller words and a badge; `ui_last_box` gives the last piece's box. The `Ui` struct is larger (the state these keep). No change for a game.

## 0.107 (2026-12-06): panels a person moves and folds; the interface's size

- May: **panels a person arranges** (`ui/ui.h`; lab UI PANELS, group ui; test `ui_panel`): `ui_panel_begin_movable(ui, &place, anchor, mx, my, width, title)` opens a panel whose title row is a handle (dragged, the panel follows the pointer, kept inside the picture) with a fold mark at its right end (a click or confirm folds it to its title and opens it again); it returns false while folded, and the caller's `UiPanelPlace` (a move from the anchor, folded or not) is written only in a tick's pass. `ui_set_scale` / `ui_scale`: the interface's own size, 0.5 .. 2, times the large HUD's. No change for a game.

## 0.106 (2026-12-06): instances at speed in a Debug build

- A Debug build (`PERDIA_ENGINE_FAST_DEBUG`, on by default) compiles `render3d/depth3d_mesh.c` and `depth3d_cull.c` at -O2 too: a host drawing tens of thousands of instances a frame paid for each call at -O0 with the sanitizers (20,000 points: 32 ms a frame, now 24). No change for a game.

## 0.105 (2026-12-06): no clang warning from the graphs

- `ui/ui_graph.c` counts a grid's lines with a whole number (clang's -Wenum-float-conversion and a float loop counter). No change for a game.

## 0.104 (2026-12-06): host settings: an options screen like a game's

- May: **host settings** (`core/host_settings.h`; lab HOST SETTINGS, group ui; test `host_settings`). A host keeps a `HostSettings` (fullscreen, vsync on/off/mailbox, the monitor, the scene at most 1080p, bloom, a quality preset LOW..ULTRA, large text, reduced flashing) as `settings.cfg` in the program's own folder (`host_settings_load` / `_save`, the text through `host_settings_write` / `_parse`) and puts it into force with `host_settings_apply` (the window, the present mode, the renderer, the `Ui`); `host_settings_desc` opens the window on the saved monitor, fullscreen. `ui/ui_settings.h`: ready-made DISPLAY, GRAPHICS and ACCESS pages for a `UiScreen`, their words in a replaceable `UiSettingsWords` table. `depth3_scene_quality` turns the preset into the lit scene's shadow map, cube map and ground detail (HIGH is unchanged). `core/host.h`: `HostDesc.display`, `host_set_vsync`, `host_set_display`, `host_present_mode`, `host_display_id`. `render/renderer.h`: `renderer_set_bloom`, `renderer_set_cap_1080`. `systems/kvfile.c` is in the library `perdia`, with `kv_pref_path_in(org, app, ...)` for hosts.
- No warning in an optimised build from `ui/ui_graph.c` (a series' latest values zeroed first).
- Migration: Must, only for a caller of the window opener: `host_pick_display()` takes a monitor number (`host_pick_display(0)`: as before), and `host_open_window_and_gpu(title, w, h, focusable, out)` takes a monitor number before `out` (0: as before). A game changes nothing (`kv_pref_path` is unchanged, now in `systems/kvfile_pref.c`).

## 0.103 (2026-12-06): a host's shaders copied in order

- **A fresh build of a host in a project of its own no longer stops** with "No rule to make target .../shaders/shape.vert.spv"
  (Makefiles): `perdia_add_host ... SHADERS` copied the engine's compiled shaders without waiting for the target that
  compiles them (`perdia_shaders`, in the engine's folder). No change for a game.

## 0.102 (2026-12-06): GPU compute; a host's own shaders

- May: **GPU compute** (`render/gpu_compute.h`; lab COMPUTE, group lit; test `gpu_compute`): compute pipelines from a compiled .comp shader with the caller's counts of
  samplers, read-only/read-write storage textures and buffers, uniform buffers and its group size
  (`gpu_compute_load` / `_release`), one dispatch a compute pass on the frame's command buffer (`gpu_compute_dispatch`:
  false and nothing done with no GPU), 2D and 3D textures compute shaders write and any shader samples
  (`gpu_compute_texture_2d` / `_3d` / `_release`, `gpu_compute_texture_sprite` for the 2D batch), storage buffers
  (`gpu_compute_buffer`). The GPU ledger counts compute pipelines as a kind of their own (`GPU_KIND_COMPUTE`,
  `gpu_create_compute_pipeline` / `gpu_release_compute_pipeline`); its log line gains "N compute".
  `render/shader.h`: `shader_read`, the compiled file for another kind of GPU object.
- May: **a host's own shaders**: .comp shaders compile like the others (`perdia_add_shader`, compute stage on macOS); `perdia_add_host` takes
  `SHADER_SOURCES`, a host's own .vert/.frag/.comp compiled into `<build>/<FOLDER>/shaders/`; a project outside the engine
  builds hosts alone with `PERDIA_GAMES` empty (`tests/data/outside_host`, test `engine.outside_host`).
- Migration: nothing to change. A game that writes `GPU_KIND_COUNT`-sized tables, or parses the ledger's log line,
  sees one more kind ("compute pipeline") and ", N compute" after the pipelines; `GPU_LEDGER_LINE_LEN` is 288.

## 0.101 (2026-12-06): volumes in the lit pass

- May: **volumes in the lit pass** (`render3d/depth3d_volume.h`; lab VOLUME, group lit; test `depth3d_volume`). `depth3_volume(d, &v)` between depth3_begin and
  depth3_end draws a box (centre, Basis3 axes, half sizes) filled by a caller-owned 3D texture
  (`DEPTH3_VOLUME_FORMAT`, RGBA16F: rgb light per unit length, a extinction per unit length), scaled by
  brightness and density, ray-marched front to back (early stop, dithered start), cut off at the opaque
  depth, the eye outside or inside the box; up to `DEPTH3_MAX_VOLUMES` (8) a frame, drawn far to near with the
  blended quads, under bloom and tone mapping. `depth3_volume_texture_create` / `_release` / `_upload` make, free
  and fill such a texture (sampled; writable by a compute shader where the GPU allows). Volumes are their own light:
  not lit by the sun or lamps, no shadow.
  Migration: nothing to change (Depth3 gained the fields volume, volume_count and volume_dropped).

## 0.100 (2026-12-06): graphs in the interface

- May: **graphs in the interface** (`ui/ui_graph.h`; lab GRAPH, group ui; test `ui_graph`). `UiSeries` is a fixed ring buffer of the last 512 samples of a number
  (`ui_series_push` / `_clear` / `_at` / `_latest` / `_range`, no heap, no pointer); `ui_graph` draws one or more series against
  time in a panel row (the label, the latest values, faint grid lines at nice numbers with their values, the zero
  line), `ui_plot_xy` one series against another as a fading trail (a phase portrait), both auto-ranging when
  min >= max (`ui_graph_nice_step` / `ui_graph_nice_range`, pure). Reading pieces: called from both passes like the
  others. Migration: nothing to change; include "ui/ui_graph.h" to use them.

## 0.99 (2026-12-05): no skin through a skirt at the hips; the engine names no game

- **No skin shows through a skirt at the hips** (`render3d/skin3d_human.c`; test `skin3d`). Under the cloth the top of a thigh was drawn at its true width, as wide as the skirt there, and came through it as patches of skin when the leg swung. A skirt's wearer now has the top of each thigh drawn at 40 % of its width (nobody sees it), widening to its own width towards the hem. A walk showed 514 thigh points outside the cloth, now none (measured by the test, each point against the skirt's outline at its height). No change for a game.
- No change for a game: **the engine names no game built on it** (decided 2026-12-05). Which games run on an engine is each game's own business: a game says which engine version it needs (`PERDIA_GAME_NEEDS_ENGINE`), the engine says nothing of the games. The README shows the engine's own programs (halls, the labs, the hosts) and its hero clip is cut from them; the pictures and the shots file of an outside game are gone; this file, MIGRATION.md, HANDOVER.md and the comments say "a game" where they named one. The README is the one place that may show and name games (it is the showcase); it shows none for now.

## 0.98 (2026-12-05): a skirt follows the legs

- **A person's skirt follows the legs** (`render3d/skin3d_figure.h`, `skin3d_human.c`; test `skin3d`). Its hem followed each thigh by half, so a stride put the leg through the cloth. Now the cloth takes 30 % of a thigh's swing at the hips and 92 % at the hem, each side its own thigh's and a narrow middle strip shared by both, so it hangs between two striding legs. Walking, no leg point passes the hem at the two finer levels of detail (a new test measures it); running, a few at the longest stride. The same body gives the same vertices with other bone weights. No cloth simulation: the cloth has no lag or swing of its own. No change for a game.

## 0.97 (2026-12-05): no ring in the cloud deck seen from above

- **Looking down through or from inside the cloud deck, a pale ring round the picture's middle is gone** (`assets/shaders/engine_clouds3d_walk.glsl`). Where a ray's crossing of the deck grew long enough for a second look-up of the clouds (a fixed angle from straight down, so a circle on the picture), the second look took a whole octave less at once, and inside the deck the far haze began at once. Both now come in as the two looks part. No change for a game.

## 0.96 (2026-12-05): bare beaches of one width; the sea level right away from the world's top

- **A beach is a strip about 40 m across on any shore** (`render3d/planet_surface3d.h`, test `planet_surface3d`). Its top was 2 m above the sea, 8 m where the ground is flat, so a flat plain a few metres up was sand for kilometres inland. Now the top is the height the ground gains across 40 m (between 1.5 m, the waves' reach, and 4 m), and the sand fades into the land just above it. `planet_surface3_sand` (new) is the one answer to "is this sand?": the sample's colour and kind of ground use it (no grass blades drawn on sand-coloured ground), and so does `flora3_surface_rule`, which called everything under 2.5 % of the relief sandy: low plains now grow grass, hedges and woods, nothing stands on a beach, and palms stand behind it. The same seed gives different colours near the shore and different plants on low ground.
  May: a game's own rule or keep-out asks `planet_surface3_sand`.
- **The sea's near mesh curves about the world's top, not about the eye** (`render3d/depth3d_water.h`: `Depth3Water.curve_fixed`, `curve_x`, `curve_z`; `depth3_sea_near` sets them; test `depth3d_sea`). With the eye some kilometres from the top (a game that keeps the world turned below a town) the water was drawn too high by the eye's distance squared over twice the radius: 12 m at 6 km on a planet of 1,500 km, flooding the shore. The shaders' block `Water` has one more row (`curve_top`).
  Must (a game with its own pipeline on `engine_water3d.glsl`): none; the block is filled by the engine. May: a game's own curved water sets `curve_fixed`.

## 0.95 (2026-12-04): the cloud deck seen from above

- **The cloud deck seen from above** (`render3d/depth3d_clouds.h`, lab CLOUDS, test `depth3d_clouds`). A few kilometres above a scattered deck the picture was a flat, dithered grey; now white single clouds with clear gaps and their shadows on the ground. Coverage has two layers: the weather's share of cloud (`depth3_clouds_share`) and single clouds in it (`Depth3Clouds.cell`, 2 km), which far away blend into that share. The walk starts where the ray crosses the deck (`depth3_clouds_segment`), reads a few noise look-ups and takes many cheap steps between them, shades each cloud's far side, and swaps the 4x4 dither for interleaved gradient noise. Whiter tops; the default deck is 1.5 to 3.2 km, density 0.006. The coverage pattern differs for the same seed. Cost at 4K (rough, a shared GPU): about 1 ms from orbit, 0.5 ms on the ground, 2.4 to 3.4 ms 10 km above, 2.5 ms inside (was 4 to 5).
  May: set `clouds.cell` for larger or smaller single clouds; a game that pinned coverage values or relied on the old 4 km top updates them.

## 0.94 (2026-12-04): close-up detail on a planet's ground; beaches in metres

- **Close-up detail on a planet's ground, all procedural** (`render3d/depth3d_ground.h`, fps part, lab GROUND DETAIL, test `depth3d_ground`). A vertex names a kind of natural ground (sand, soil, grass, forest floor, rock, snow, blended in that order) in its `see_through` below 0 (`depth3_ground_code`; still solid, no vertex growth). The lit pass draws per pixel (`engine_ground3d.glsl`, the lit fragment shader's fourth block `Ground`): octaves of 3D noise with their gradients for colour and relief, a speckle of grains and blades, fields with crops, furrows and hedges, sand ripples, rock strata and cracks, and rock on steep faces, each faded by the pixel's footprint. It is anchored to the planet's frame (`depth3_ground_place`, called by `planet3_draw`) round a pattern origin snapped to 4,096 m. `Depth3Scene.ground` is the look (`depth3_ground_default`; strength 0: off). About 0.8 to 1.3 ms at 4K with the ground filling the screen. `Planet3Sample.ground` is new; `planet_surface3_sample` writes it and adds micro relief down to half a metre near the eye. Its beach is a band 2 to 8 m above the sea (flatter: wider), no longer 2.5 % of the relief, so low coastal plains are meadow, fields and wood. `DEPTH3_LIT_FRAGMENT_BLOCKS` is 4.
  May: a game's own `Planet3Surface` sets `out->ground` to give its ground detail; a game sets `scene.ground.strength = 0` to turn it off. Must (a game with its own pipeline on `engine_depth3d.frag`): take the shader from `depth3_load_lit_fragment`.

## 0.93 (2026-12-04): nature across a planet

- **Nature across a planet** (`render3d/flora3d.h`, fps part, lab FOREST, test `flora3d`). Forests, trees, bushes, rocks, grass, and fields with hedgerows round a town, all procedural and drawn thousands at a time by instancing. Cells by direction on a warped cube sphere, placement a pure function of the seed (a caller's rule, ground and per-kind keep-out; `flora3_surface_rule` for a `PlanetSurface3`: woods in clumps on gentle green ground, species by warmth and height, rocks on steep and high ground), levels NEAR, MID, FULL and THIN that fade into each other, cells built as jobs into fixed pools. `flora3_tint` colours a planet's ground to match. Cost and memory measured roughly on a busy machine: about 140 MB of GPU memory for the far pool by default (240 MB for forests to the horizon), frames of 6 to 16 ms at 4K with spikes; to be measured on a quiet machine.
  May: draw a planet's countryside with `flora3_init` / `flora3_update` / `flora3_draw` before `depth3_end_casters`, and call `flora3_tint` in its surface function.

## 0.92 (2026-12-04): fixed a lost GPU with skinned models

- **Fixed: a lost GPU (VK_ERROR_DEVICE_LOST) with skinned models since 0.90.** The lit pixel shader reads the sea's block (`render3d/depth3d_sea.h`) in every pixel, but the skinned models' pipeline (`render3d/skin3d.h`) still declared the shader's old two blocks: every skinned pixel read a descriptor never written, and the GPU was reset as soon as people or animals were in view, with or without a sea. Every pipeline now gets the shader from `depth3_load_lit_fragment` (its counts in `DEPTH3_LIT_FRAGMENT_*`, checked against the compiled shader by a test). Hard caps besides: the lights' lists on the GPU never loop past `LAMP_MAX` or their buffer; the sea's near mesh passes `depth3_sea_near_sane` or is refused (logged once, counted in `Depth3.sea_refused`, the sea then shaded alone), and an eye more than 100 km off the world's top gets none.
  May: read `Depth3.sea_refused` to see if a near sea mesh was ever refused. Must: nothing (a game that drew skinned models on 0.90 or 0.91 hung; it now works unchanged).

## 0.91 (2026-12-04): a planet's cloud deck

- **A planet's cloud deck** (`render3d/depth3d_clouds.h`, `Depth3Air.clouds`, lab CLOUDS, test `depth3d_clouds`). Clouds between two heights round a planet, drawn from orbit (weather systems lit through the air, red at the terminator, dark by night), from inside (a fog) and from below (darker bases, gold undersides at sunset), with their shadows on the ground. Coverage is 3D value noise in the planet's frame, sliding with a wind times the scene's time; `cover` runs from 0 (clear) to 1 (overcast). With the deck on, the ground's sky also gets the twilight's glow and stars by night, and its old flat cloud layer (`cloud_cover`) is off. CPU copies: `depth3_clouds_cover`, `_density`, `_cover_at`, `_sun`. The fragment uniform block grows by 8 rows (1920 bytes). Cost (measured roughly on a busy machine, at 4K): about 0.5 ms from orbit, 1.5 ms on the ground, 4 to 5 ms inside the deck.
  May: `depth3_clouds_default(&scene.air.clouds)` after `depth3_air_default`, `depth3_clouds_turn` with the planet's axes, then drive `cover` and `wind` over time.

## 0.90 (2026-12-04): a planet's sea from orbit to the beach

- **A planet's sea from orbit to the beach** (`render3d/depth3d_sea.h`, lab PLANET SEA, test `depth3d_sea`). `planet_surface3_set_seabed` gives a planet's sea a floor (a shelf along the coasts, then a slope down to the depth asked, within the relief; land heights, colours and sites unchanged; `planet_surface3_water_depth`). A `Depth3Sea` drawn with `depth3_sea_draw` shades every lit pixel below sea level as seen through the water (seabed dimmed by depth, turquoise shallows to deep blue, shore foam, wet sand, no seam at the coast) and adds the surface (sky reflection, a sun glint widened by the waves too small to see, none at night) beyond a near water mesh: the water's rings drawn surface only (`Depth3Water.surface_only`, `fade_from`, `fade_to`: new fields, zero keeps the old water). The lit pixel shader has a third uniform block (Sea, slot 2), pushed by `depth3_bind_lit`.
  May: a planet game turns on a seabed and draws a `Depth3Sea` (`depth3_sea_init` once, `depth3_sea_draw` each frame) in place of a flat painted sea.

## 0.89 (2026-12-04): skinned, animated people and animals

- **Skinned, animated people and animals in the lit pass.** `render3d/skin3d.h` (prefix `skin3_`): skeletons, poses as quaternions, meshes whose vertices follow up to four bones, drawn on the GPU (`engine_depth3d_skin.vert`, `engine_shadow3d_skin.vert`): the frame's poses and palettes in one storage buffer, each mesh's copies in one instanced draw, each copy with its own or a shared pose, culled per pass, shadows cast. `render3d/skin3d_figure.h`: people (`Skin3Body`: height, build, sex, age, hair, clothes) and dogs, cats, horses and deer (`Skin3Beast`) generated at three levels of detail, coloured per copy by a palette from a seed. `render3d/skin3d_gait.h`: walk, run, idle and sit or graze from a gait and a phase, mixed by speed. Lab PEOPLE, test `skin3d`.
  May: draw people and animals with `skin3_human_build` / `skin3_beast_build`, `skin3_mesh_init`, and each frame `skin3_human_pose`, `skin3_put_pose`, `skin3_put_palette`, `skin3_draw`. Must: nothing (the `Depth3` struct gains two fields, `skin` and `skin_count`).

## 0.88 (2026-12-04): life on a town's streets

- **Life on a town's streets** (`systems/traffic.h`, core part; `render3d/traffic3d.h`, fps part; lab STREETS, test `traffic`). `traffic_init` fills a `CityPlan`'s streets in fixed pools (2000 vehicles, 5000 people). Vehicles drive in lanes on the right or the left, keep their distance (the intelligent-driver rule and a hard gap), give way at junctions (the bigger road, then the longest wait; ways that don't cross go together; never blocking the box), are routed by Dijkstra, park on residential streets, and come and go by a demand curve (rush hours). People with a home and a workplace walk their day's trips door to door. Full simulation near an eye, coarse farther away; the same seed and steps give the same streets. `traffic3_draw` draws six procedural bodies and rigid walking figures in a `Town3`'s place, with levels of detail and lights by night; `Traffic3Desc.draw_person` lets other figures replace them. Labs: `demo_seconds` 600.
  May: a game with a town calls `traffic_init`, then `traffic_step` each tick and `traffic3_draw` after `town3_draw`.

## 0.87 (2026-12-04): a camera clear of buildings

- **A camera clear of buildings: town solids and planet-camera obstacles.** `render3d/town3d.h` gains a town's SOLIDS (pure, no GPU, `town3d_solids.c`): each building's masses as boxes cut by their roofs' slopes, its chimneys, plant, stacks and tanks as boxes, in a grid; `town3_height_at` (the highest point at a place), `town3_ray` (the first face a ray meets), `town3_solids_height` (exact, or a smooth cover with a spread), and `town3_solids_make` to make them from a join alone for a game's rules; a `Town3` makes its own (`Town3.solids`). `render3d/planet_cam3d.h`: an optional `obstacles` callback in `PlanetCam3Ground` (with `obstacle_top`, `obstacle_step`, `obstacle_clear`, `obstacle_rise`): the pick finds roofs and walls, so a zoom goes toward the roof and a grab drags the building, and `planet_cam3_pose` lifts the eye straight up over the obstacles' cover, climbing a ramp rather than jumping, never inside, without changing the camera's numbers. Lab: TOWN CAMERA.
  May: give the planet camera a town's solids as its obstacles (`town3_solids_height` in a `PlanetCam3ObstacleFn`).
  Must: a `PlanetCam3Ground` written as a positional initializer (`{ fn, ctx, top }`) becomes a designated one (`{ .ground = fn, .ctx = ctx, .top = top }`), or `-Wextra` warns of the new fields.

## 0.86 (2026-12-04): clang-tidy clean for the world generators

- **clang-tidy clean for the world generators.** `planet_surface3d`, `cityplan`, `building3d` and `town3d` pass the tidy target: their float loop counters are integer-counted loops (each float the same value as before, so the same seed gives the same bytes), and the analyzer's bounds are explicit (the city grid's cells clamped on the int; a junction that could not be made never becomes a road's end). Fixed: a terrace on a lot too narrow for a door read its front paths from an array never written; it now has none, and `test_building3d` checks every path leads to a door. `test_building3d` is in the engine's test list again (a merge had dropped it).
  May: nothing to change in a game.

## 0.85 (2026-12-04): a town drawn in the lit pass with levels of detail

- **A town drawn in the lit pass with levels of detail** (`render3d/town3d.h`, fps part, lab TOWN, test `town3d`). `town3_init(&town, d, &plan, &desc)` turns a `CityPlan` into a town seen from 25 km up to its pavements. The join (`town3_join`, pure): every lot with a building becomes a `Building3Lot`; semi-detached halves pair into one SEMI, terraced runs become rows of up to 8, attached shops parades of up to 4, a church, hall or school keeps its kind; parks, the square, car parks and allotments get none; shared fences are marked once. The ground (lots by use, carriageways, kerbed pavements, centre lines, the paved square) in square chunks; every building's FAR mesh merged per chunk, built as jobs on `desc.jobs`; MID and NEAR meshes for the buildings near the eye in fixed pools (`near_slots`, `mid_slots`), chosen with hysteresis (`town3_level_choose`), built as jobs and uploaded within `upload_vertices` a frame, a building never vanishing while a finer mesh is built. Lamp posts and street and park trees; `town3_draw(t, d, night)` lights the nearest `desc.lights` lamps by night. Placement by an origin and a yaw (`town3_place`, `town3_to_town`, `town3_to_world`) and an optional `drop` that bends a flat town onto a sphere. Fixed caller-owned memory (a `Town3` is about 4 MB: static); `town3_release` takes its jobs out of the queue first. `Building3Lot.civic` (`Building3Civic`) lets a civic lot name its kind (0: the seed chooses, as before).
  May: a game that streamed its town's lots and roads as polygons each frame draws it with `town3_init`, `town3_update` and `town3_draw` instead.

## 0.84 (2026-12-04): buildings that look real, from a lot and a use

- **Buildings that look real, from a lot and a use** (`render3d/building3d.h`, fps part, lab BUILDINGS, test `building3d`). `building3_plan` turns a `Building3Lot` (a polygon of up to 8 corners on a flat plane, its frontage edge, its ground height, a seed) and a `Building3Use` into a `Building3Spec`: detached and semi-detached houses, terraced rows, apartment blocks, shops with flats above, offices, civic buildings (hall, school, church), workshops, warehouses and heavy industry, by real rules (setbacks, storey heights, masses, roofs and features: bay windows, porches, dormers, shopfronts and awnings, balconies, loading docks, stacks, tanks and silos; fences, walls and hedges). `building3_mesh` writes its flat-shaded `Depth3Vertex` triangles in world metres at NEAR (real window openings with reveals, frames, glazing bars and sills), MID (flat panes) or FAR (masses and roofs); each level has a vertex budget it never exceeds, the caller's capacity is never overrun, and panes glow only by night (`depth3_material_night`). `building3_mesh_size`, `building3_bounds`, `building3_eaves_height` and `building3_ridge_height` help a game cull and place.
  May: a game that draws towns plans each lot once and keeps its meshes (`depth3_mesh_init`), choosing NEAR, MID or FAR by distance.

## 0.83 (2026-12-04): a town's plan from a seed

- **A town's plan from a seed** (`systems/cityplan.h`, core part, lab CITY PLAN, test `cityplan`). `cityplan_generate(&desc, &plan)` lays out a town as data, in metres on a flat local plane (x east, z north, the centre at the origin): roads (a planar graph of junctions and segments with a kind: main road, high street, street, lane, industrial road, footpath; carriageway and pavement widths), the blocks they enclose, and lots (convex polygons fronting one road, each with one of 16 uses: detached, semi-detached, terrace, apartments, shop, office, church, hall, school, light industry, warehouse, heavy industry, park, square, car park, allotment; storeys, a setback, shared walls and a seed of its own). The town grows as a real one did: a market place with its church and hall; main roads to other towns (`desc.arrivals`), the high street through the core; an old core of irregular streets; grids, then curved streets and cul-de-sacs; industry at the edge (towards `desc.coast`); parks and schools spread out. Lot sizes are real ones; density and height fall outward. The caller's `height` and `water` callbacks keep streets off water and steep ground. Fixed pools in a caller-owned `CityPlan` (about 4 MB: static); a full pool stops that kind and sets a bit in `plan.full`. `cityplan_road_at` and `cityplan_lot_at` answer "what is here?". The same seed gives the same bytes.
  May: a game lays a town out with `cityplan_generate` and builds on its lots.

## 0.82 (2026-12-04): a map-style camera over a planet

- **A map-style camera over a planet** (`render3d/planet_cam3d.h`, 3d part, lab PLANET CAMERA, test `planet_cam3d`). `PlanetCam3` is a plain value: a target direction on the ground, a distance (log scale, metres to radii), a heading and a tilt allowed only when low (`PlanetCam3Limits`, `planet_cam3_limits_default`). It flies as a map program does: `planet_cam3_grab_begin`/`_move`/`_end` keep the grabbed ground point under the pointer (off the planet it pans), `planet_cam3_zoom_at` zooms toward the pointer, `planet_cam3_orbit` turns and tilts about the target, `planet_cam3_fly` pans and zooms by keys or pad at a speed that grows with the height, and `planet_cam3_settle` keeps the eye a clearance above the ground. The ground is a callback with the planet's largest radius as a bound (`PlanetCam3Ground`), so no `Planet3` is needed. Picking is in doubles: `planet_cam3_ray`, `planet_cam3_project`, `planet_cam3_pick` (bounding sphere, march, bisection). `planet_cam3_pose` gives the eye and its basis in doubles, and `planet_cam3_lat_lon` feeds `planet3_turn_below` (a mirror: in the planet's frame the pose's right is cross(forward, up)).
  May: a world observer or map view uses `PlanetCam3` instead of a camera of its own.

## 0.81 (2026-12-04): a planet's ground in the library, with flat places for towns

- **A planet's ground in the library, with flat places for towns** (`render3d/planet_surface3d.h`, lab PLANET SURFACE, test `planet_surface3d`). The seeded planet surface `perdia_gen` and `perdia_view` draw is now the library's `PlanetSurface3` (`planet_surface3_init`, `planet_surface3_sample` as a `Planet3Surface`), so a game can use it; the same seed gives the same bytes. A game's rules ask it questions in doubles: `planet_surface3_height`, `_ground_radius`, `_natural_height`, `_is_sea`, `_slope`. It holds up to 32 sites (`planet_surface3_add_site`): a circle of perfectly flat ground and a smooth ring back to the terrain, with no step or seam; `planet_surface3_site_weight` says where a site is flat. `planet_surface3_find_sites` finds town places from a seed: on land, above the sea, gentle, near a coast, spread apart. `gen/planet_surface.c` is gone.
  May: build a planet on `PlanetSurface3` and level its towns' ground with sites. Must (a host that compiled `gen/planet_surface.c`): drop it from the host's sources, include `render3d/planet_surface3d.h`, and rename `GenSurface` to `PlanetSurface3`, `gen_surface_init` to `planet_surface3_init` and `gen_surface_sample` to `planet_surface3_sample`.

## 0.80 (2026-12-04): a planet seen from orbit to the street; night lights

- **A planet seen from orbit to the street** (`render3d/depth3d_air.h`, lab PLANET AIR, test `depth3d_air`). `Depth3Scene.air` is a shell of air round a planet (`depth3_air_default`: Earth-like, 60 km thick): the lit pass draws single scattering through it (Rayleigh and haze, the sun's way through the air by Schueler's Chapman approximation; the faces' share at their vertices, the sky's at its pixels; measured within the bench's noise at 4K): the limb glowing against space, the day side hazed blue, sunlight reddened near the terminator, the sky going black with height. The ground's own sky and fog show below `blend_low` (2 km) and give way to the shell's by `blend_high` (25 km); with the air on, the fog's height is measured from the planet's surface and without its 500 m cap on the eye, and the planet's shadow darkens slopes facing a sun under their horizon. `depth3_end` fits the scene to the eye's height each frame: sun shadows off above `shadow_height` (3 km), the sky box pushed beyond the planet; the sky's reflection cube is drawn again every 9 % of height. A planet sky's clouds no longer show overhead once the eye is above their layer. CPU copies of the arithmetic: `depth3_air_altitude`, `_space`, `_sunlight` (the sunlight's colour at a place), `_light`, `_night`. Faces can glow by night only: `depth3_material_night(code)` (`DEPTH3_CODE_NIGHT`, 2^21, above every shine and surface number; `depth3_material_is_night`). The lit pass's vertex uniform block grows (`Depth3VertexUniforms`, 320 bytes; the fragment block 1792): a game with its own lit vertex shader declares the new rows or keeps reading only the first 13. **Must:** a `Planet3Surface` is now `void (*)(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)`: write `out->height` and `out->albedo` where it wrote `*height` and `*albedo` (the planet pre-fills a sample: height 0, grey, no glow); `out->glow` is new (the vertex's emissive; `Planet3Desc.glow` its colour, 0: the albedo's), and code that calls a surface itself passes a `Planet3Sample`.
- No change for a game: the engine, halls, labs, the starter and the tests build with no warnings with clang on Linux as with GCC (`-Wenum-float-conversion`: an anonymous enum constant met a float or double; it is now cast to that type first, so every result is the same); and `nav3d_why_stand` on a map never built returns `NAV3D_WHY_OUTSIDE` before it works out a column (it divided 0 by 0 and cast the NaN to `int`, which clang's UBSan reports).
- No change for a game: the README's "Make a game" picture is the lit starter's title as a new game shows it (`MY GAME`, the interface's words included: `PERDIA_SNAP_HUD=ui` in `docs/media/shots-new-game.cfg`), not the old arcade starter's.
- No change for a game: the README is a showcase (the layout of docs/README_STANDARD.md, section 5, shared with PerDia Arcade Engine's): a hero clip, a showreel, one part for each capability with a clip or still, the labs, tools and tests, how to make a game, how it is organised, status. Its media are made by `tools/capture_media.py` from `docs/media/shots-{halls,labs,view,showreel,new-game}.cfg`; the tool gains the `args:` token, which starts a host program (`perdia_view`) with command-line arguments and records through its own `--rec` (numbered BMP frames), so a shot of a host and a `join` of parts from several programs and repositories are made like any other. `tools/make_intro.py` and `docs/media/intro.cfg` are removed (one tool makes the media); `docs/README-3D.md` is folded into the README; DEVELOPERS.md says how to make the media.
- No change for a game: four more labs that belong to the arcade engine are removed (DVEC3, TRACKPAD, ROUTES and LAUNCH LINES); the headers that quoted them keep their examples as text.

## 0.79 (2026-12-04): the 2D and projected examples and labs are gone

- The 2D and projected example games (sample, arena, rooms, orbit), 17 labs of the 2D and projected parts, cookbook-2d, cookbook-projected and chapter 06 are removed (they live on in PerDia Arcade Engine). The default build is halls and labs; the engine's shared tests are built with halls (ctest names `halls.<test>`). The starter is a lit template (a walk through one room). Lab groups `core` and `input` are `basics` and `controls`. **Must:** a game's `PERDIA_GAMES` should name `halls` first; a game that took `sample` as its template starts from `starter/` or `halls/`; ctest names `sample.*`, `arena.*`, `rooms.*` and `orbit.*` are gone.

## 0.78 (2026-12-04): labs as one file, with groups

- Labs: a lab is one file (`labs/game/lab_<name>.c`) ending in `LAB_DEFINE(name, Type, title, line, group, check)`; `labs/game.cmake` globs `game/lab_*.c` and writes the table. `labs.def`, `lab_headers.h` and the `LabState` union are gone; the state lives in one arena (`LAB_STATE_BYTES`). Every lab has a group (core, ui, input, save, sound, 2d, lit, flight, world): tests `labs.<group>`, `PERDIA_LAB=group:<g>`, `PERDIA_LAB_GROUP=<g>`, headings in the L list. Each lab's own checks moved into its file; `labs.labs` tests the framework. Must: none for games; `lab_gpu.h` is now `labs_gpu.h`.

## 0.77 (2026-12-04): test tiers and a quiet check

- Test tiers: tests over a second and the document and generated-file checks carry the ctest label `slow` (`ctest -LE slow` is the quick tier). `tools/check.sh <build> [quick|full]` builds, runs ctest on every core and prints only warnings, failing tests and one summary line. A game lists its slow tests in the optional `PERDIA_GAME_SLOW_TESTS` (game.cmake). ccache is used when installed (`PERDIA_CCACHE=OFF` stops it). `CMakePresets.json` has `quick` and `full` test presets. Test `engine.test_tiers`. Must: none.

## 0.76 (2026-12-04): what the first game needed: units, projectiles, a pack, a slot list, rig pieces, the world toolset's gaps

All of it came from a game's workarounds; each part has a test and a lab.

- **Walkers fire from range and keep their distance:** `Walker3Config.fire_range`, `keep_distance`, `retreat_speed` and `muzzle_ahead`, a `WALKER3_EV_FIRE` event with `muzzle` and `aim` (the retreat is walked by the mind, on the map). `Walker3.walk` turns by the body's motion along its facing and runs back when it moves backwards. A walker's hit box is `box_half_x`, `box_half_z` and a centre offset, turned with the walker (`walkers3_box`). New `mech3_pose_strike` and `Mech3Pose.strike` for a blow from close. Lab WALKERS. **Must:** replace `Walker3Config.box_half` with `box_half_x` and `box_half_z`; a kind that fires from range sets `fire_range` and handles `WALKER3_EV_FIRE` where it handled `HIT`; a game that reads `Walker3Event` positionally should use designated initialisers.
- **Projectiles 3D** (`systems/projectiles3d.h`): shots that fly. A fixed pool of 64 points, each stepped every tick as a line through the game's trace callback, then its target callback; kinds with speed, life, radius and stand-off in a `Projectiles3Config`; the endings (HIT a body, BURST the level, EXPIRED) reach the game's event callback. Damage and blasts are the game's. Lab PROJECTILES.
- **Units that stand and turn, units that hover, one numbering for targets** (`systems/units3d.h`, `systems/targets3d.h`): turret-like and drone-like units with the walkers' kind of events (spotted, fire with muzzle and aim, hurt, died) and a muzzle callback; `Targets3` addresses walkers and units by one number. `events3_units` and `EVENTS3_UNITS` in `systems/events3d.h`. Lab UNITS.
- **The pack** (`ui/pack.h`, `ui/pack_draw.h`): slots with a kind, a param and a count; stacking to a limit; the cursor, use, drop and close of its screen reported to the game as results; an item as one number (`pack_code`); the grid drawn in a style the game sets. Lab PACK.
- **Save slots:** `ui/slot_list.h` and `states/slots.c` are the engine's list of save slots: NEW (a used slot asks "overwrite?", NO first) and LOAD (a refused row says why), keys, pad and pointer, in the theme; `FRONT_ROUTE_SLOTS`, `STATE_SLOTS`, hooks `GAME_SLOTS_OPEN`, `GAME_SLOTS_CHOSEN` and `GAME_PLAY_LEAVES`; `PERDIA_SCENE=slots`. `systems/slots.h`: words in a slot (`slot_data_set_str` / `_get_str`; `format = 2` only when a slot has words), two game numbers in `SlotSummary`, a filter on `slot_latest` / `save_slots_continue`, a first slot number; `SLOT_TEXT_MAX` is 6144. `core/events.h`: `EVT_MENU_MOVE`, `_PICK`, `_DENIED`, `_BACK` with the menus' sounds. Lab SLOT LIST. **Must:** `save_slots_init` gains `first` before `count` (0 keeps the old numbering); `slot_latest(list, count, accept, user)` and `save_slots_continue(s, accept, user)` take a filter (NULL, NULL); `slot_summary_make` takes the keys (NULL); `SlotData` has `string_count` and `strings` where `spare` was.
- **The world toolset:** the pickups' want callback is given the pickup's index, `pickups3_take` and `pickups3_remove` act by index, and a pickup gone for good gives its slot back; `brush3_top_at` and `brushgrid3_floors` answer the walking map's floors question from the brush grid; `systems/effects.h` keeps named timed effects (lab EFFECTS); the hook `GAME_BETWEEN_TICKS(world)` is called after every tick of play and the attract demo and when play is left for the title; `GAME_STARTED_UP` is handed a throwaway profile's folder, not writable, in an unattended run with `PERDIA_SAVE_DIR`. **Must:** a `Pickups3WantFn` gains a `pickup` argument after `body`; a `GAME_STARTED_UP` hook gains a second argument, `bool writable`.
- **Rigs and drawing pieces:** `mech3_burst` rests each part on the floor a `Mech3Floor` callback gives; `Mech3Look` has wear and skin tints; rigs and props leave out a surface that is not loaded and keep their own paint (`depth3_surface_usable`); new `mech3_turret_solid`, `mech3_turret_reach`, `shape_wear`, `shape_bare`, and `ui/hud_parts.h` (strokes, plates, segmented bars, meters). **Must:** `mech3_burst` takes `(Mech3Floor floor_at, const void *user)` where it took `float floor_y` (NULL, NULL for a flat floor at 0, or `mech3_floor_flat`).
- The `engine.bake_font` test runs the files it expects to be refused with core dumps off, so a stale tool cannot open a crash dialog.

## 0.75 (2026-12-04): snapshots: checkpoints and saving mid-level

- New: `systems/snapshot.h`, a running world kept as bytes, for a checkpoint (in memory, put back on a death) and a mid-level
  save (the same bytes in a file, put back by Continue or a quick-load). A game registers plain-data blocks of its World by
  name in a `SnapSet` on the stack (`snap_set_begin`, `snap_set_add`); `snap_encode` writes a header (magic, format, game
  version, a key, the length, a CRC) and each block zero-run encoded with its own CRC-32 (a mostly empty pool costs
  little: `snap_set_bound` sizes a fixed buffer); `snap_decode` is all or nothing, verifying the format, the version
  (older reads, newer is `SNAP_TOO_NEW`), the key (`snap_key`, `snap_key_add`: another level is `SNAP_MISMATCH`), the
  block names, order and sizes, every CRC and the exact length before it writes a byte, and never reads or writes outside
  its buffers. The bytes are this build's layout (a changed struct size is `SNAP_MISMATCH`, not a crash). The file half
  (`snap_save_file` atomic, `snap_load_file`, `snap_delete_file`) is quiet with no path (an unattended run). Pure,
  no malloc: a World may call it. Test `<id>.snapshot`; lab `snapshot`; guide: "Snapshots: checkpoints and saving
  mid-level" (03-rules-and-lists.md). May: nothing changes for an existing game.
- No change for a game: clang-tidy is clean with LLVM 23 (Linux). The tidy target reads the engine's tests (`tests/*.c`)
  only when they are built (`PERDIA_ENGINE_CHECKS`), so a game's own `tidy` no longer fails on them. `.clang-tidy`
  turns off two optional analyzer checks (Padding, EnumCastOutOfRange). Fixed: a one-byte overflow in `lab_level_text`'s
  line wrapping, the settings row bound to `Settings.game[]`, the achievements list clamped to its table, the depth
  pass's model loops safe against a missing model or material, and `sdffont`'s run with no text.
- No change for a game: the screen tests' recorded numbers (`<id>.title`, `<id>.screens_menus`, `<id>.screens_pages`)
  are eight weighted sums of the vertices' numbers compared with a tolerance (`st_sums`, `st_check_recorded` in
  `tests/screen_test.h`), not a hash of rounded values: a rounded value on a rounding boundary changed the hash between
  maths libraries (glibc 2.44's `sinf` against macOS's, on PerDia Orbit's launch screen). One recording holds on Linux
  and macOS; a mismatch names the screen, the case and the sum.
- No change for a game: `perdia_bake_font` (`tools/bake_font.c`) refuses a file that is not a font with a message and
  exit code 1 instead of crashing in stb_truetype (it checks the tag, the table directory, that every table lies inside
  the file, and the fields `stbtt_InitFont` reads); `engine.bake_font` requires exit code 1 for a text file, a cut-off
  table directory and tables past the end of the file.

## 0.74 (2026-12-04): surfaces loaded on worker threads

- May (`render3d/depth3d_surface.h`): `depth3_load_surfaces_begin` loads surfaces on worker threads without holding
  the frame (faces keep their colour and pattern until the first `depth3_begin` that finds all ready uploads them);
  `depth3_surfaces_loading` says whether a load is on its way. `depth3_load_surfaces` runs the same jobs and waits. A
  Debug build optimises `render/texture.c` (PNG decoding). Migration: none; a game that keeps `depth3_surface_loaded`
  from one frame should ask it each frame once it uses `_begin`.
- No change for a game: the engine, its examples and its tests build with zero warnings under GCC 16 (Linux):
  `-Wenum-compare` casts in compile-time checks, `FLT_MAX` as the rings' far limit (`src/render3d/sphere3d.c`),
  `snprintf` lengths checked in tests.

## 0.73 (2026-12-03): the level text format after its first whole level

- May (`systems/level3d_text.h`, docs/level_format.md): keys take numbers (a least and a most), one word of the key's
  OWN list, a name, a quoted text or nothing (a flag); a kind of thing has keys of its own; a text without a key is
  the first text key's. Records without a place (`Level3RecordKind`, `Level3.records`). `light` and `spot` take a
  `name` and the game's `light_keys`. The game's own check between the two passes (`Level3Words.check`,
  `level3_refuse`). `room`: `north`/`south`/`east`/`west <m>`, `roof <m>`, `lintel <d>`; `gap floor|ceil x z sx sz`;
  a `gap`'s own `lintel` and `trim`. New statements `wall`, `ramp`, `repeat`, `define`/`end`, `place`;
  `turn <degrees>` on solids and `steps` (`brush3_turn`).
- May (`systems/nav3d.h`): `nav3d_why_unreached`, `nav3d_why_stand`, `nav3d_why_link`, `nav3d_reason_text`: why a
  place is not reached on the walking map.
- `GAME_FRAME_INPUT` is also called on every drawn frame of the attract demo, with the bot's `Input`.
- The LEVEL TEXT lab shows all of it; `engine.level3d_format`.
- Must (migration, a game that reads levels): `Level3Words.values` / `value_count` are gone: each key that took a
  value word becomes `LEVEL3_KEY_WORD(word, id, LIST)` with its own `Level3Word` list (a WORD key no longer accepts a
  number, a NUMBERS key no longer a word). `Level3Key` rows are written with the macros: `{ "size", KEY_SIZE, 3 }`
  becomes `LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 3, 3)`, a text setting `LEVEL3_KEY_TEXT("title", SET_TITLE)`
  (`LEVEL3_TEXT` is now a `Level3KeyKind`, not a count). `Level3Words.kinds` is `const Level3Kind *`:
  `{ "walker", THING_WALKER, NULL, 0 }` or with its own keys. `LEVEL3_THING_VALUES` is `LEVEL3_MAX_VALUES`. A `Level3`
  with `record_max > 0` needs `records`. `open north|south|east|west` now builds nothing outside the space on that
  side (two rooms side by side share one wall): a room that relied on its floor under a wall of boxes there uses
  `wall ... floor <m>`. New reserved words: `ramp`, `wall`, `repeat`, `define`, `end`, `place`; a game's light key may
  not be `radius`, `color`, `strength`, `dir`, `aim`, `cone`, `name`. A `gap`'s optional height and sill must start as
  numbers. Some mistakes' wording changed (unknown key, counts, word lists).

## 0.72 (2026-12-03): things as good as walls: skins, solids, fittings, machine rigs, a weapon's place in the view

- May: `render3d/depth3d_space.h`: a PATTERN SPACE for streamed faces (`depth3_set_space`): patterns, details and
  textured surfaces placed in a thing's own frame, so they ride with it. One more draw call a run of faces; nothing
  per vertex.
- May: `Props3Skin` in every built prop (crate, barrel, wall panel, pillar, arch, door, rock, health, ammo, lamp
  post): a surface for the body and one for the trim, a size, a shift, a tint. None by default: the look is unchanged.
- May: `props3_<thing>_solid` and `props3_solid_box`: the box that blocks, from the numbers the shape is drawn from.
- May: `render3d/props3d_fittings.h`: console, pipe run, vent, locker, tank, ceiling light (returns its light),
  railing, girder and truss, rubble, hull fragment; each skinnable, each with its solid.
- May: `render3d/shape3d.h`: `shape_chamfer_box_in`, `shape_block_in`, `shape_tube_in`.
- May: `render3d/mech3d.h`: rigs of rigid parts for machines: walker, crawler, turret, drone, strider. One
  `Mech3Pose` (walk, hover, fire, hurt, dead, mix), legs planted by `mech3_ik2` from `mech3_gait_step`,
  `mech3_<rig>_aim`, `Mech3Frames` with the eye and muzzle points, `mech3_<rig>_box`, `mech3_burst` to throw the
  parts apart.
- May: `systems/walker3d.h`: `Walker3Config.box_half`, `.box_height`: a kind's own hit box for `walkers3_box`.
- May: `render3d/viewmodel3d.h`: a first-person weapon's frame (sway, bob, kick, raise, roll) and its muzzle in the
  world.
- Labs: PROPS SKIN, MACHINES, WEAPON VIEW. The labs' baked surfaces are shared (`lab_surface_load`) and gain a fifth.
- Must (migration): nothing for a game that draws through the engine's props; every new field defaults to zero. A
  game that fills a `Props3*` struct or a `Walker3Config` with a POSITIONAL initialiser gains a trailing field (the
  skin; `box_half`, `box_height`): use the `*_default` function or designated initialisers. A game with its own
  vertex shader in place of `engine_depth3d.vert` declares the block `Space` (set 1, binding 1).

## 0.71 (2026-12-03): the lit pass blends, and highlights no longer glitter

- May: **blended quads in the lit pass** (`render3d/depth3d_blend.h`): smoke, fire, beams, flashes and glass, drawn
  after the solids and the water. They are depth-tested, not depth-written, sorted far to near by their centres,
  alpha or added, fogged, lit by the sun's shadow, the ambient light and optionally the lamps, and faded out within
  their `soft` metres of a solid. Their look is worked out in the shader (flat, glow, puff, flame, beam, flash,
  ring); no picture files. Helpers: `depth3_blend_puff`, `_glow`, `_flame`, `_beam`, `_flash`, `_ring`, `_pane`, and
  `depth3_blend_quad`. After `depth3_set_blend`, `shape_veil` and `shape_streak` are blended too. A frame with no
  quad costs nothing. The dither (`depth3_set_see_through`) stays for what casts a shadow. The BLEND lab
  (`PERDIA_LAB=blend`); `engine.depth3d_blend`.
- **Specular anti-aliasing:** `Depth3Scene.specular_aa` (1 in `depth3_scene_default`) widens a highlight where the
  normal changes within a pixel, for shiny faces, textured surfaces and models. The SURFACE lab switches it (W).
- Internal: the pass's default fillers moved to `depth3d_defaults.c`; the water's blending leaves the picture's
  alpha alone.
- Migration: none needed. A game that fills its `Depth3Scene` without `depth3_scene_default` sets
  `scene.specular_aa = 1.0f` to get the anti-aliasing. A game with its own lit-pass fragment shader writing into the
  pass's targets writes `opaque_alpha()` (`engine_lit3d.glsl`) as its alpha, so blended quads fade against it.

## 0.70 (2026-12-03): the interface as a game's own

- May: leave rows off the settings screen with `GAME_SETTINGS_NO_GRAPHICS`, `GAME_SETTINGS_NO_BACKGROUND`,
  `GAME_SETTINGS_NO_CRT` (`settings_rows`, `states/screen_tables.h`); the setting behind a row left out is held at
  its default (`save_settings_hold`).
- May: replace any word the engine's screens print: every heading, row, value, key hint, LOCKED / UNLOCKED is a
  `GAME_WORD_*` of `core/words.h` with the old word as its default (`GAME_WORD_HEAD_*`, `GAME_WORD_ROW_*`,
  `GAME_WORD_SET_*`, `GAME_WORD_ACCESS_*`, `GAME_WORD_CONTROLS_*`, `GAME_WORD_HINT_*`, `GAME_WORD_PLAY`,
  `GAME_WORD_QUIT_TO_TITLE`, `GAME_WORD_VERSION` ...). `engine.words` now fails on a capital word written into
  `src/states/`.
- May: keep one of the ENGINE's stats off the stats page by giving it the label "" (`GAME_WORD_STAT_TOTAL_SCORE`,
  `_BEST_SCORE`, `_DEATHS`, `_BEST_COMBO`, `_EXTRA_LIVES` ...); it is still counted and saved.
- May: `#define GAME_KIND_CAMPAIGN 1`: a third project kind (`PROJECT_CAMPAIGN`, `core/project.h`): PLAY and QUIT TO
  TITLE, the achievements shown, no score tables, name entry or attract demo, the launch screen only with a craft to
  choose. Naming it together with `GAME_KIND_GAME` stops the build.
- May: give an engine sound a new design without files: `GAME_SFX_REDESIGN(MENU_MOVE, { design })` in
  `game/sfx.def` (`sfx_redesigned`, `SFX_ENGINE_COUNT`).
- May: `PERDIA_SNAP_SIZE=1280x720` saves a snapshot run's frames at that size, drawn with that many pixels
  (`snap_parse_size`, `renderer_capture_set_size`, `renderer_capture_size`).
- `UiTheme` gains `row_panel`: the band under each row of HOW TO PLAY (both looks: the blue it always had).
- Fixed: with a theme that frames a menu or numbers its rows, the controls screen's numbers lay over the key table's
  words; the default table now has the menu as wide as the key table (the neon look is unchanged).
- Must (migration): a game that fills a `UiTheme` field by field without `ui_theme_defaults` / `ui_theme_neon` first
  sets `row_panel`. A `game/sfx.def` expanded by a game's own code or tool defines `GAME_SFX_REDESIGN(id, ...)`
  (empty) beside `GAME_SFX`. Code that switches over `ProjectKind` handles `PROJECT_CAMPAIGN`. A `GAME_SCREEN_LAYOUT`
  hook that widened the controls' MENU part to its table for a framed theme may drop that. A game that defined
  `GAME_WORLD_ACHIEVEMENTS` and `GAME_WORD_LEAVE "QUIT TO TITLE"` to pass for a campaign defines
  `GAME_KIND_CAMPAIGN` instead. Nothing else changes for a game that defines none of the new names.
- Examples: unchanged in look and sound; the labs' `sfx.def` redesigns `SFX_MEDAL` (played by no lab) for the test.

## 0.69 (2026-12-03): a level as a text file, read again when it is saved

- May: **a level as a text file** (`systems/level3d_text.h`, `core/filewatch.h`; the format: docs/level_format.md). A
  first-person level is written as text: `box`, `block`, `prism`, `cut` (ramps), `steps`, `room` (floor, ceiling and
  four walls round the space given, with `gap` for doorways and windows and `open` to leave sides out), `default`,
  `origin`, things (`<kind> x y z [yaw] [name] [<key> values]...`), `light`, `spot`, `spawn`, `point`, `area` and
  `set`. Materials, kinds of thing, their keys, value words and settings are the game's own words, handed in as
  tables (`Level3Words`) and mapped to the game's numbers; an unknown word is a mistake with file, line and reason.
  `level3_parse` (a string) and `level3_load` (a file) fill caller-owned arrays through a `Level3`, count what did not
  fit, and leave the level untouched after a mistake (the text is read twice). Each brush has a `Level3Surface` beside
  it (side, top and bottom materials; `level3_surface_material`). `FileWatch` polls one file's time and size and says
  "changed" once for each save that has settled, never for a missing file. The LEVEL TEXT lab
  (`PERDIA_LAB=level_text`, its level `labs/data/lab_level.level`); `engine.level3d_text`.
- Migration: none. A depth game may keep its levels in text files and reload them on save from its draw side.

## 0.68 (2026-12-03): textured surfaces for level geometry

- May: **textured surfaces** (`render3d/depth3d_surface.h`). A face drawn by `depth3_polygon` (or built as
  `Depth3Vertex`, a retained mesh, the ground's materials) may name a SURFACE: colour, relief (a normal picture),
  shine and glow read from pictures per pixel and lit by everything the lit pass has (sun and shadows, clustered lamps
  with highlights, fog, the sky's reflection). No texture coordinates: the shader lays the pictures by world position
  along the face's axis, in metres per repeat (`Depth3SurfaceLook.tile`), so adjoining brushes line up; slanted faces
  blend; the relief is turned with each reading. Up to 32 surfaces, the layers of two array textures with mipmaps,
  drawn in the batch the polygons already use. `depth3_load_surfaces` takes PNG files (colour, relief, shine or
  roughness, glow) or pixels in memory (`Depth3MaterialPixels`, as a model's); a missing colour picture is logged and
  the faces keep their colour and pattern. `depth3_set_surface` (reset by `depth3_begin`), `depth3_material_surface`
  for hand-built vertices, `depth3_surface_set_look`; `texture_array_from_texels` in `render/texture_array.h`. The
  SURFACE lab (`PERDIA_LAB=surface`); `engine.depth3d_surface`.
- Migration: none (`Depth3Vertex` is unchanged; a game that loads no surface draws as before). A surfaced face
  ignores `depth3_set_shine`: its look's `shine` and `gloss` say how it shines.

## 0.67 (2026-12-03): worlds first, and a holographic interface

- Must: a project that wants scores, lives, high scores and the attract demo defines `GAME_KIND_GAME` in its
  game_info.h; without it the engine treats it as a WORLD (decided 2026-12-03: the lit-3D engine is worlds first).
- In a WORLD (`core/project.h`: `project_kind`, `project_is_world`, `project_version_label`): the title's first row
  reads `GAME_WORD_ENTER` ("ENTER"); there is no HIGH SCORES row, hi-score line or name entry, no attract demo, no
  ACHIEVEMENTS row (`GAME_WORLD_ACHIEVEMENTS` keeps it), no launch screen with a single craft; the pause menu's way
  out reads `GAME_WORD_LEAVE` ("LEAVE"). `FrontFlags` gains `world` and `no_achievements`.
- The screens take a HOLOGRAPHIC HUD look by default: near-white, cyan-tinted words in the real font (Inter) on the
  interface layer (no bloom), thin cyan-white lines, a faceted frame round a menu, dim row numbers, a small triangle,
  a faint bar and a slow scan line on the selected row, slanted strokes round a heading, the version in the title's
  corner ("WORLD 0.67" or "VER 0.67"), a steady DEMO label; nothing pulses. `UiTheme` (ui/theme.h) gains `line`,
  `line_dim`, `selector` (`UI_SELECT_HOLO`, `UI_SELECT_CHEVRONS`, `UI_SELECT_BAR`), `frame`, `frame_chamfer`,
  `line_width`, `row_numbers`, `title_effects`, `heading_strokes`, `corner_label`; new `ui_faceted_frame`; thirteen
  `holo_*` tuning numbers. The interface's `ui_init(NULL)` takes the new `ui_style_holo` (assets/styles/holo.style).
- May: a game that wants the old neon arcade look sets `#define GAME_UI_THEME ui_theme_neon` (or calls
  `ui_theme_neon(theme)` first in its own GAME_UI_THEME); code that relied on `ui_init(ui, NULL)` meaning neon passes
  `ui_style_neon()`. A world renames its two verbs with `GAME_WORD_ENTER` / `GAME_WORD_LEAVE`.
- Examples: sample, arena, rooms and orbit declare `GAME_KIND_GAME` and keep the neon look; labs is a game in the
  new look (its backdrop a calm gradient); halls and the starter are worlds.

## 0.66 (2026-12-03): what a first world built, moved into the engine

Five pieces that PerDia Craft (a ring station by a wormhole) built for itself, made general. Nothing a game supplies or
calls has changed.
- May: `render3d/facet3d.h`, a FACETED SHAPE KIT for the lit pass. A `Facet3Build` writes whole triangles into the
  caller's `Depth3Vertex` array: strips and sweeps of a cross-section along x (`facet3_strip`, `facet3_sweep`), raised
  panels with chamfered borders (`facet3_panel`, `facet3_panel_bevel`), quads and fans lit on a hinted side
  (`facet3_quad`, `facet3_quad_glow`, `facet3_fan`, `facet3_tri`), and lathed prisms with chamfered corners
  (`facet3_lathe`). An optional `bend` (the caller's function and pointer) maps each point and normal as it is
  written, for example a flat deck bent round a ring. A FINISH TABLE (`facet3_finish_add`, `facet3_finish_code`)
  gives each colour its shine and gloss once. Test `facet3d`; lab FACETED SHAPES.
- May: `render3d/habitat3d.h`, a SPINNING HABITAT: a ring station, O'Neill cylinder or spinning drum whose rules run
  on a flat unrolled deck (x along the ring, y up towards the axis, z along it) while drawing bends it into a ring
  turning about the world's z. A `Habitat3` (radius, spin period, a point on the axis); `habitat3_point`,
  `habitat3_dir`, `habitat3_turn`, `habitat3_gravity` (at any height, falling towards the axis), `habitat3_wrap`,
  `habitat3_circumference`, `habitat3_units` (a whole number closing the ring), `habitat3_deck`/`habitat3_deck_x`
  (back from the world), `habitat3_instance` (a mesh built bent at deck x 0, placed), `habitat3_frame` (its spin as a
  `Flight3Frame`), `habitat3_rate`. Test `habitat3d`; lab SPINNING HABITAT.
- May: `physics/repeat3d.h`, SOLIDS BUILT ROUND EACH MOVE for a long repeating world: a `Repeat3Track` of `count`
  units along x that may wrap at a period, a callback giving a unit's boxes in its own space, `repeat3_units_near` and
  `repeat3_trace` (clips a begun trace by their boxes, built on the stack, under 3 KB); hit numbers stable across
  moves and the wrap (`repeat3_hit_unit`). Test `repeat3d`; lab REPEATING TRACK.
- May: `physics/sdf3d.h`, SIGNED DISTANCES to simple solids that may spin or move (a box in its own axes, a capsule,
  a section swept round an axis), each answer with the way out and the surface's velocity (`Sdf3Hit`);
  `sdf3_nearest`, `sdf3_push` (a ball pushed out, keeping its speed along the surface against the surface's own
  motion), `sdf3_list_distance`. And in `render3d/flight3d.h` the AUTOPILOT'S WAY ROUND obstacles:
  `flight3_way_clear` (a `Flight3Way` with a distance callback), `flight3_detour_candidates`, `flight3_detour` (one
  point clear both ways, else the first of two, else a step out from the nearest surface), `flight3_frame_still()`.
  Documented: `flight3_autopilot` reads its frame as the TARGET's motion at any weight: a fixed point takes
  `flight3_frame_still()`. Test `sdf3d`, more of `flight3d`; lab DISTANCES.
- May: SNAPSHOT STILLS ARE PNG: `PERDIA_SNAP` writes `<prefix>_<seconds>.png` (1920 x 1080 RGB, uncompressed)
  through `core/png_write.h`, a PNG writer with no library; `PERDIA_SNAP_FORMAT=raw` keeps the raw bytes; recordings
  stay raw. NAMED DEBUG VIEWS: `snap_view_name`, `snap_view_is`, `snap_view_arg` (`core/snap.h`) read `PERDIA_VIEW` in
  the builds with the scenes; `depth3_look_at` aims the lit pass's camera at a point. Test `png_write`.
- Inside: the labs' demo tour is 440 s (52 labs).

## 0.65 (2026-12-03): a flight assist

- May: `render3d/flight3d.h`, a FLIGHT ASSIST for a craft with full orientation. With `FLIGHT3_ASSIST_ON` the
  sticks hold a velocity in the craft's axes (`max_speed` ahead, `boost_speed` boosting, `strafe_speed` sideways and
  up), limited by each axis's thrust, relative to a `Flight3Frame` (a structure's centre, velocity and spin, and a
  weight saying how much of it the assist follows, faded with distance by `flight3_frame_weight`); the craft's
  attitude turns with the frame's spin, so a spinning station looks still from the cockpit (following a spin needs
  the centripetal push v^2 / r from the thrusters). With `FLIGHT3_ASSIST_OFF` the craft is Newtonian; BRAKE stops
  relative to the frame in both. Turning eases at `turn_ease` about the craft's own axes; auto-level rolls about the
  nose towards a given up. `flight3_autopilot` fills the sticks to fly to a point (still or moving with a frame),
  brake in time and hold station within `arrive`. HUD helpers: `flight3_closing_time`, `flight3_speed`; blending
  between ticks: `flight3_pos_at`, `flight3_basis_at`. The FLIGHT ASSIST lab; the test `flight3d`. Nothing a game
  must change.

## 0.64 (2026-12-03): reflections and shine

- May: SHINY MATERIALS. `depth3_material_shine(code, shine, gloss)` adds to a vertex's material code how much of the
  face is a mirror (`shine` 0..1) and how sharp the mirror is (`gloss` 0..1: satin to polished), in 7 steps each;
  `depth3_set_shine(d, shine, gloss)` does it for what `depth3_polygon` draws next (none each frame). A shiny face
  takes Blinn-Phong highlights from the sun and every lamp (thin and bright when polished, wide when satin), and
  mirrors more at a grazing angle (Schlick's Fresnel term); its albedo tints what it mirrors (a coloured metal). No
  vertex grows: the shine rides in the same float (`DEPTH3_CODE_SHINE`).
- May: REFLECTIONS OF THE SKY. `Depth3Scene.sky_cube` (texels a side; 0, the default: none) draws the engine's sky box
  into a cube map round the eye, with mipmaps, which shiny faces mirror along the reflected ray (a smaller mipmap the
  lower the gloss: a satin sheen). It is drawn again only when the sky changes (a hash of the uniform rows the sky
  reads): never for the eye's moving, so a static sky costs one bake. `reflect_strength` scales it (1 by default).
  Needs `sky_box`. The REFLECTIONS lab shows five shines from plain to mirror. Not yet: the room itself in the
  mirror (a cube map captured at a place), reflections on water or textured models.
- Inside: `engine_depth3d.frag` has a third sampler (the cube) and its storage buffers move to bindings 3 and 4; the
  highlight code of textured models (`highlight`, `lamps_shine`) moved into `engine_lit3d.glsl`, shared. A face with
  no shine is drawn as before.

## 0.63 (2026-12-03): a wormhole in the sky

- May: `Depth3Scene.wormhole` (`Depth3Wormhole`, `depth3_wormhole_default`), a WORMHOLE in space's sky: a sphere that
  shows another galaxy's sky through it (its own band, nebulae and stars, the whole of it crowded towards the edge),
  a thin ring at the edge where both skies wind round the throat, this sky bent a little round it, and a soft glow.
  Real optics (`render3d/wormhole3d.h`): the shape of a film's wormhole (James, von Tunzelmann, Franklin and Thorne,
  2015), its `lens` from a crisp sphere (0.05) to a wide halo of bent stars (1). The rays are traced on the CPU into a
  table of 256 bendings; tables for 24 sizes are made once for a lens (a third of a second or so) and each frame's is
  blended from them, so a wormhole growing on the screen costs nothing; the shader only reads it, so a pixel of sky
  pays a lookup. Space's sky only; it lights nothing (a game adds a lamp for its glow). The WORMHOLE lab
  shows it with three lenses. Nothing changes for a game that leaves it off.
- Inside: the space sky's galaxy, nebulae and stars are one function (`deep_sky` in `engine_depth3d.frag`), drawn
  once for this side and once for the far side of a wormhole; the fragment shader's scene block grows by 70 rows (the
  table). The pictures drawn without a wormhole are the same.

## 0.62 (2026-12-03): textured models in the lit pass

- May: `render3d/depth3d_model.h`, things whose detail is in PICTURES instead of vertices. A `Depth3Model` is vertices
  with a normal, a tangent and a place in a picture (u, v), and triangles as 32-bit vertex numbers
  (`depth3_model_tangents` works the tangents out; `depth3_model_init`; `depth3_model_refill` replaces the vertices,
  for a shape that is edited or morphed). A `Depth3Material` is two square pictures made from bytes the game bakes
  (`depth3_material_init`, `depth3_material_refill`): colour, and a surface picture holding the normal's lean
  (`depth3_model_lean_byte`), how much each texel shines and how much it glows; its `specular`, `gloss`, `glow` and
  `relief` are the game's to set. `depth3_model_draw(d, &model, &material, &instance)` adds a copy placed by a
  `Depth3Instance`: lit, shadowed, fogged and culled as everything else, with a Blinn-Phong highlight from the sun
  and every lamp. One draw a copy, at most `DEPTH3_MAX_MODEL_DRAWS` (1024) a frame. The MODEL lab shows one beside a
  plain mesh of the same triangles. Nothing changes for a game that makes no model.
- Inside: the lit pass's light and air (the scene's block, shadows, lamps, fog) moved from `engine_depth3d.frag` into
  `engine_lit3d.glsl`, included by it and by the models' fragment shader; the pictures drawn are the same.

## 0.61 (2026-12-03): the craft optional, the score through hooks, quiet sound sets, the game's accessibility notes

- Must: the score is the game's. A game with high-score tables names `#define GAME_SCORE_RUN my_score_run`
  (`bool my_score_run(const struct World *w, struct ScoreEntry *entry)`: fill `score`, `wave`, `ship`, `mark`, return
  whether the run counts) and `#define GAME_SCORE_BEST my_score_best` (`void my_score_best(struct World *w, int best)`:
  the table's best for the HUD, at every start) in `game/game_info.h`. The engine no longer reads `World.score`,
  `wave`, `ship`, `hi_score` or calls `world_hiscore_counts`. Without `GAME_SCORE_RUN` a game has no high scores (no
  row, hi-score line or name entry). `GAME_FRONT_NO_SCORES` and `GAME_SCORE_MARK` are gone (the mark is
  `entry->mark`). `app_score_rank(app, &entry)` and `app_submit_score(app, &entry, initials)` take the run's entry.
- Must: `world_cheat_skip_wave` returns `int`: the wave the game is at after the skip, 0 for a game without waves
  (`app_skip_to_wave`, PERDIA_WAVE, the benchmark).
- May: `game/ship.h` is optional. Without it the engine's default (`src/defaults/game/ship.h`: one unnamed craft,
  always open, drawn as nothing) takes its place. With `GAME_FRONT_NO_LAUNCH` the engine fills no `GameSetup.ship` or
  `cheat_ship`.
- May: the accessibility screen's notes are the game's words (`GAME_ACCESS_NOTE_FLASHING / _COLOUR_AID / _SPEED /
  _AUTOFIRE / _HUD_SIZE / _SHAKE`, defaults in `core/words.h`), and `GAME_ACCESS_NO_AUTOFIRE`,
  `GAME_ACCESS_NO_COLOUR_AID`, `GAME_ACCESS_NO_HUD_SIZE` leave out those rows. With `GAME_ACCESS_NO_AUTOFIRE` no
  `world_apply_autofire` is needed.
- A sound set (`GAME_SFX_SET`) logs one line with how many sounds it gave; a missing file is no longer logged, and a
  file that fails to load still is.
- Migration: a game that keeps score adds the two hooks (`world_score_run` filling the entry from its fields and
  answering `world_hiscore_counts`, `world_score_best` setting `hi_score`: see `sample/game/world.c`) and changes
  `world_cheat_skip_wave` to return `w->wave`. A game with `GAME_FRONT_NO_SCORES` deletes it and may drop
  `world_hiscore_counts` and the World's `score`, `wave`, `lives`, `hi_score`, `ship` fields (`world_cheat_skip_wave`
  returns 0). A game with no craft deletes `game/ship.h` and `ship.c`, and with `GAME_FRONT_NO_LAUNCH` drops
  `GameSetup.ship` and `cheat_ship`. A game without shooting adds `GAME_ACCESS_NO_AUTOFIRE` and deletes
  `world_apply_autofire`.

## 0.60 (2026-12-03): no sun disc when the light is no sun

- May: `Depth3Look.sun_disc` of 0 now leaves out the sun's disc and halo in the ATMOSPHERE sky too (before, it drew
  its own disc wherever `sun_dir` pointed, whatever its brightness): for a scene whose light is not a sun (a black
  hole's disc at night, a lamp-lit scene). Set the look with `depth3_set_look`.
- Migration: nothing to do (the default look keeps the disc).

## 0.59 (2026-12-03): a black hole in the sky

- May: `Depth3Scene.hole` (`Depth3BlackHole`: `dir`, `radius` in radians for the shadow, `disc_normal`, `disc_outer`
  in M, `brightness`, `temperature` in K, `mass` in suns, `clock` in seconds) draws a Schwarzschild black hole in
  either sky. Its rays are traced in the sky's shader (`engine_blackhole3d.glsl`): the shadow, the photon ring, the
  stars bent round it; a thin accretion disc seen direct and bent over and under the shadow, Doppler-boosted and
  redshifted, turning at Kepler's speeds by the clock. `depth3_black_hole_default` fills one; `render3d/blackhole3d.h`
  holds the same physics in C (`engine.blackhole3d`); the BLACK HOLE lab shows it. The lit pass's fragment uniform
  block grows to 37 rows.
- Migration: nothing to do. A zeroed `hole` (as `depth3_scene_default` leaves it) is no hole; a game that builds a
  `Depth3Scene` without `depth3_scene_default` should zero it.

## 0.58 (2026-12-03): a sound set of the game's own; back and pause sounds

- May: `#define GAME_SFX_SET "holo"` in `game/game_info.h` makes the App read `assets/sfx/holo/<sfx_name>.wav` into
  sound set 1 at start-up and play from it; a sound with no file keeps the synth's. New sounds `SFX_MENU_BACK`,
  `SFX_PAUSE_OPEN` and `SFX_PAUSE_CLOSE` ("menu_back", "pause_open", "pause_close"): every screen plays `menu_back`
  when it is left (the launch screen's back, which played `menu_move` before, too); the pause menu plays
  `pause_open` when it opens and `pause_close` on resume. Their synth sounds are `menu_select`'s two-note rise;
  pause close a softer one. New `audio_sound(a, id)` (`audio/audio.h`) gives the samples `audio_play` would start,
  and `audio_load_sfx_set` also fills an Audio with no device. The recipe: the cookbook, "The interface's sounds: a
  set of your own".
- Migration: nothing to do. A game that loaded its sound set by hand can use `GAME_SFX_SET` instead. A game that
  relied on the numeric values of its own `SfxId`s (from `game/sfx.def`) sees them move up by 3; names are unaffected.

## 0.57 (2026-12-03): fewer tests built with each change

- May: `PERDIA_TESTS` (CMake: `game`, `engine` or `full`) says how much of the test suite is built and run. A game's
  own repository now builds and runs only the game's own tests, its size limits and its tuning file's bake (`game`,
  the default there: 3 tests for a one-test game, not 84): the engine's tests are no longer compiled with every build
  of a game. `-DPERDIA_TESTS=full` brings them back; `tools/release/package.sh` sets it, so a release still runs them.
- The engine's own build defaults to `sample` and `labs` (`PERDIA_GAMES`) and `PERDIA_TESTS=engine`: the engine's
  tests with the first game, the quick checks, 90 tests. `tools/check_games.sh` builds every folder with
  `PERDIA_TESTS=full` (188 tests, as before).

## 0.56 (2026-12-02): the theme gives every screen's words their face and layer

- May: `UiTheme` (`ui/theme.h`) has `face`, `heading_face` (a `MenuFace` each) and `layer` (a `RenderLayer`): a game's
  `GAME_UI_THEME` sets them to draw every screen's words in another face, say the real font on the interface layer
  (crisp, no bloom), without a `GAME_SCREEN_LAYOUT`. They reach a table's parts (`screen_part` fills a HEADING, TEXT,
  MENU or HINT part's words from them), what the screens draw themselves (the score tables, the controls' keys, the
  help rows, the achievement list, the name entry's letters, the launch screen's craft), the DEMO label and the
  toast. The defaults are the display face in the scene: every screen draws exactly as before.
- May: `screen_text`, `screen_text_width` and `screen_words_theme` (`ui/screen_layout.h`): words in the theme's face and
  layer, for a game's own screens; `screen_face_of` turns a `MenuFace` into a `ScreenFace`.
- The THEME FACE lab: one screen's words in four looks, FIRE for the next.

## 0.55 (2026-12-02): the engine is PerDia Engine

- Must: the project is renamed PerDia Engine, in full, and the word "kit" for the engine is gone with it: the build's
  names, the environment variables, the programs, the tests and the documents. Nothing old is kept. A game's
  repository runs `../perdia-engine/tools/rename_perdia.py` at its top (on a branch; `--dry-run` first, `--keep WORD`
  for a name of its own that contains "neon"), sets `PERDIA_GAME_NEEDS_ENGINE 0.55`, and configures an empty build
  folder. What changes:

  | Was | Is |
  |---|---|
  | Neon Kit, `project(NeonKit ...)`, the folder `neon-kit` | PerDia Engine, `project(PerDiaEngine ...)`, the folder `perdia-engine` |
  | `NEON_KIT_DIR` (a game's `CMakeLists.txt`), `add_subdirectory(... kit)` | `PERDIA_ENGINE_DIR`, `add_subdirectory(... engine)`: a game's program is at `<build>/engine/<id>/` |
  | `NEON_GAME_*` in `game.cmake`, `NEON_GAME_NEEDS_KIT` | `PERDIA_GAME_*`, `PERDIA_GAME_NEEDS_ENGINE` |
  | `NEON_GAMES`, `NEON_KIT_PART_*`, `NEON_KIT_TESTS*`, every other `NEON_*` CMake name | `PERDIA_GAMES`, `PERDIA_ENGINE_PART_*`, `PERDIA_ENGINE_TESTS*`, `PERDIA_*` |
  | `neon_add_game`, `neon_add_host`, `neon_bake_text`, `neon_add_shader`, the targets `neon_core_<id>`, `neon_shaders`... | `perdia_add_game`, `perdia_add_host`, `perdia_bake_text`, `perdia_add_shader`, `perdia_core_<id>`, `perdia_shaders`... |
  | the library `neon_kit`, `neon_kit_shared` | `perdia`, `perdia_shared` |
  | the environment: `NEON_SCENE`, `NEON_SNAP*`, `NEON_LAB`, `NEON_BENCH*`, `NEON_SAVE_DIR`, `NEON_DISPLAY`, every `NEON_*` read with `SDL_getenv` | `PERDIA_SCENE`, `PERDIA_SNAP*`, `PERDIA_LAB`, `PERDIA_BENCH*`, `PERDIA_SAVE_DIR`, `PERDIA_DISPLAY`, `PERDIA_*` |
  | the macros `NEON_TUNING_FILE`, `NEON_KIT_TUNING_FILE`, `NEON_DEFAULT_ACTIONS`; the generated `neon_version.h` (`NEON_KIT_VERSION`, `NEON_KIT_COMMIT`) | `PERDIA_TUNING_FILE`, `PERDIA_ENGINE_TUNING_FILE`, `PERDIA_DEFAULT_ACTIONS`; `perdia_version.h` (`PERDIA_ENGINE_VERSION`, `PERDIA_ENGINE_COMMIT`) |
  | `src/core/tuning_kit.cfg`, `tuning_kit_list.h`; the shaders `kit_depth3d*`, `kit_shadow3d*`, `kit_terrain3d.glsl`, `kit_water3d.glsl` | `tuning_engine.cfg`, `tuning_engine_list.h`; `engine_depth3d*`, `engine_shadow3d*`, `engine_terrain3d.glsl`, `engine_water3d.glsl` |
  | the tests `kit.*` | `engine.*` |
  | the programs `neon_sample`, `neon_arena`, `neon_rooms`, `neon_orbit`, `neon_halls`, `neon_labs`, `neon_starter_game`, `neon_view`, `neon_gen` | `perdia_sample`, ... `perdia_starter_game`, `perdia_view`, `perdia_gen` |
  | the examples' names (NEON SAMPLE, Neon Orbit...) and save folders (`neonkit/neon-<name>`) | PERDIA SAMPLE, PerDia Orbit...; `perdia/perdia-<name>` |
  | `tools/new_game.py --kit`, `tools/kit_split.py`, `docs/guide/3d-world-kit.md`, `docs/media/shots-kit.cfg` | `--engine`, `tools/engine_split.py`, `docs/guide/3d-world-toolset.md` ("the 3D world toolset"), `shots-engine.cfg` |
  | `~/.local/neon-deps`, `NEON_DEPS_DIR` (macOS) | `~/.local/perdia-deps`, `PERDIA_DEPS_DIR`: move the folder, or point the variable at the old one |

  Kept: the words of the LOOK, which name a drawing style and not the project (`render/neon.h`, `neon_line`,
  `neon_ring`, `NEON_INTENSITY`, `ui_style_neon`, `assets/styles/neon.style`), and the games' own names.
  A game's own save folder is its own: the script changes `neonkit` (the examples'
  maker), so a real game whose `GAME_SAVE_ORG` was `"neonkit"` puts it back to keep its players' saves. The screens'
  recorded tables for the sample game and the starter were recorded again (their names are drawn); every bit-for-bit
  reference is unchanged.

## 0.54 (2026-12-02): the interface: layers, two kinds of font, the pieces, screens as tables of parts, camera rigs

- May: LAYERS of a frame (`render/layer.h`). `renderer_set_layer(r, RENDER_LAYER_UI)` sends the drawing calls that
  follow to the interface's layer, drawn over the finished picture after the post-effects, at the window's own pixels:
  no bloom, sharp under RENDER 1080P. `RENDER_LAYER_SHOW` is a second one, for an interface made for a recording.
  A game that changes nothing draws as before: everything is in the scene.
- May: what a saved frame takes. A snapshot or a recording takes the scene alone unless told: `NEON_SNAP_HUD=none|show|ui|all`
  for a game (`core/snap.h`), `HostDesc.capture_layers` for a host. Only what is drawn in the interface's layers is
  left out; a HUD drawn in the scene is still in the picture.
- May: `renderer_round_rect` (round corners with a one-pixel rim, in any layer), `renderer_triangle_uv`, and run
  KINDS (`renderer_set_kind`: plain, distance field, corner) drawn by the new `ui.frag`.
- May: lines SMOOTH THEMSELVES in an interface layer (there is no MSAA over the window): `renderer_line`, and so the
  vector font, `neon_line` and every stroke, are drawn with a one-pixel rim there. `neon_line` and the vector font are
  drawn at their true colour in an interface layer (`neon_intensity`), since nothing blooms there.
- May: STYLED vector text. `font_draw_styled` with a `FontStyle` (`render/font.h`): weight, slant, a gradient from
  the capitals' top to the baseline, a shadow, brightness and letter spacing, in either face.
  `font_style(face, color)` draws what `font_draw_face_text` draws.
  `FontStyle.round` gives strokes round ends (`renderer_capsule`, `render/layer.h`), so bold curves and corners join
  smoothly; left false, text has the square ends it always had.
- May: the vector font's THIRD FACE, `VECFONT_ROUND` (`render/vecfont.h`): proportional, with true curves (bowls
  and shoulders are arcs drawn as short chords on quarter units), open counters and a two-storey 'a', for worlds and
  longer interface text. Every `font_draw_face_*`, `font_draw_styled`, `vecfont_wrap` and measuring call takes it. Its
  table (`render/vecfont_glyphs_round.c`) is written by `tools/vecfont_round.py`. `VECFONT_MAX_SEGMENTS` is now 32
  (was 16) and `VECFONT_FACE_COUNT` 3: a game with its own array of 16 segments or of two faces sizes it with the
  macros. The VECFONT lab shows the three faces and a page of styled text.
- May: a REAL FONT, Inter, from a distance-field atlas (`render/sdffont.h`). Inter Regular and SemiBold (SIL OFL 1.1,
  `assets/fonts/`) are baked at build time by `tools/bake_font.c` into an atlas, a glyph table (ASCII and Latin-1),
  kerning pairs and line measures, compiled into the engine: no font file is opened at run time. `sdffont_draw_text`
  takes `font_draw_text`'s pos, size (the capitals' height) and align, so a call can swap fonts and keep its place;
  text is UTF-8, kerned, and `SDFFONT_TABULAR` keeps a changing number's digits in their columns. Sharp at any size,
  in the scene and in an interface layer. The build gains a host tool, `neon_bake_font`, built and run before the engine.
- May: the interface's PIECES (`ui/ui.h`). Panels, readouts and things to act on, as calls: `ui_panel_begin` /
  `ui_panel_end` at one of the nine anchors, with rows and `ui_row` columns. Reading pieces: `ui_heading`, `ui_label`,
  `ui_note`, `ui_value`, `ui_bar`, `ui_prompt`, `ui_text_at`. Acting pieces with pointer, keys, focus and the menus'
  parked-pointer rule: `ui_button`, `ui_toggle`, `ui_slider`, `ui_stepper`, `ui_list`. One fixed `Ui` owned by the
  host or game; a `UiInput` filled by `ui_input_from_host` or `ui_input_from_actions`; a `UiStyle` apart from layout,
  with `ui_style_neon` (the vector font, in the scene, bloomed) and `ui_style_clean` (Inter, round dark panels, in
  the interface's layer). The pieces run in a tick's pass (they act, nothing is drawn) and a frame's pass (they draw,
  nothing is acted on), so a result is never lost or doubled and is applied in the update. `ui_set_show` sends a
  second Ui to the SHOW layer. Everything but `ui_input_from_actions` is in the library `neon_kit`. `ui/hud.h` and
  the menus are unchanged.
- May: the interface's SCREENS. A `UiStyle` can be read from text: `ui_style_parse` (lines of `name = value`, one a
  field; a refusal names its line and changes nothing), `ui_style_load` for a host's file, `ui_style_write` for the
  way back; `assets/styles/neon.style` and `clean.style` are the two built-in looks written that way, and a game may
  bake a style into its program (`neon_bake_text`). `ui_pin` and `ui_pin_button` put a label on a point of the world
  through a `UiView`, with an arrow at the picture's edge when the point is out of it (`ui_set_pin_arrows`).
  `ui/ui_backdrop.h` draws what lies behind a screen in code: a gradient, stars, a grid to the horizon, a nebula, or
  a veil over the live world. `ui/ui_screen.h` is an options and help overlay: tabs, pages that are the caller's
  functions, a footer of prompts, a backdrop; `ui_help` and `ui_paragraph` lay out a help page, and `sdffont_wrap`
  breaks text for the real font. Every piece is used without a pointer: `UiInput.tab` (a pad's shoulders, Page Up /
  Page Down) turns a screen's pages, `ui_wants_keys` says the keys are the screen's, `ui_take_back` lets a page keep
  back for itself. Code that fills a `UiInput` field by field without zeroing it sets the new `tab` to 0.
- May: SCREENS AS TABLES OF PARTS; the title is the first. A screen is a `ScreenLayout` (`ui/screen_layout.h`): parts
  in drawing order (backdrop, heading, rule, sweep, text, menu, hint, a part the game draws), each with an anchor and
  offset, a size, an alignment and its words' face (three vector faces or the real font), style, colour by theme role
  and layer (scene or interface). The title is drawn from one (`ui/title_layout.h`: the default and three other
  layouts, `title_layout_left`, `_low`, `_poster`). Two optional hooks: `GAME_SCREEN_LAYOUT(screen, layout)` changes a
  screen's table each time it opens, `GAME_SCREEN_DRAW(renderer, art, screen, part_id, box, time)` draws a part of the
  game's own. A `Menu` can be placed and aligned (`x`, `align`, `face`: leave them zero for the menu as it was).
  Orbit's title uses them. A game naming neither hook has the same title, vertex for vertex; the title's tuned places
  are now read when the title opens, not every frame.
- The interface, after its first game. `ui_set_enabled(ui, false)` makes a HUD a READOUT while its host takes no
  interface input: nothing hot or in focus, no focus mark, acting pieces drawn as their values, the focus kept for
  later. `ui_choice` is one of a few on one row (click a segment; left / right with the focus on it). Acting pieces
  write through their pointers only in a tick's pass, on the tick the person changed the value, and never in a
  frame's pass: a draw with const state hands them locals (ui.h, "STATE THE DRAW MUST NOT WRITE"; the UI lab). A
  panel's height is remembered by its id, so a panel that comes and goes no longer moves a later panel's pointer
  boxes. `ui_note` and `ui_text_at` take a colour by role (`UiRole`). `UI_FACE_VECTOR_ROUND` (`face = vector_round`)
  and a third shipped style, `assets/styles/round.style`. Key prompts follow the bindings: `input_action_keys` /
  `input_action_buttons` name what an action is bound to, and `ui/ui_keys.h` (`ui_key_names_read` in the update,
  `ui_prompt_action` in the pieces) carries the names to a HUD. A screen's pages come through the Input: two fixed
  engine actions, `ACTION_MENU_PAGE_PREV` / `_NEXT` (Page Up / Page Down, LB / RB), so a bot and a replay turn pages.
  `rig3_fit(rig, radius)` sizes a rig's distances and limits for its subject. A pin's label slides clear of earlier
  pins' labels and of panels closed before it. Test: `ui_live`. A game that binds Page Up / Page Down or the pad's
  shoulders to its own actions ignores them while `ui_wants_keys`; `ui_stepper` no longer clamps a number nobody stepped.
- May: EVERY SCREEN IS A TABLE OF PARTS. Pause, settings, accessibility, controls, how to play, high scores,
  achievements and stats, the name entry and the launch screen are drawn from a `ScreenLayout`, as the title is. Each
  has a default table (`states/screen_tables.h`: `<screen>_layout_default`, its lines of words and its own kinds of
  part) handed to `GAME_SCREEN_LAYOUT(screen, layout)` each time it opens; `GAME_SCREEN_DRAW` draws a game's own part
  on any of them. New shared kinds `SCREEN_PART_VEIL` and `SCREEN_PART_PANEL`; roles `SCREEN_ROLE_WARNING`, `_BEST`,
  `_LETTER`; `ScreenWords.alpha`. A BACKDROP part with `SCREEN_BACKDROP_CODE` carries a `UiBackdrop`
  (`ScreenPart.code`). What only one screen has (the score table, the key columns, the how-to rows, the letters, the
  craft, the achievements list) is a part of that screen's own kind, drawn in the part's box: moved, resized
  (`screen_fit_begin`) or removed like any other. A menu's rows may be in the real font (`MenuFace`). Neon Orbit's
  pause menu and settings are down its left column. A game naming no hook has every screen as it was, vertex for
  vertex. Debug scenes `NEON_SCENE=pause`, `access`, `name`. Must (only a game that already has the hook or set
  `Menu.face`): a `GAME_SCREEN_LAYOUT` hook is handed a FILLED table for every screen, so it looks at `screen` before
  changing anything; `Menu.face` is a `MenuFace` (`MENU_FACE_READING` for `VECFONT_READING`).
- May: every Renderer can draw the real font (`sdffont_draw(r, face, ...)`): no `SdfFont` of one's own is needed.
  Its atlases are made the first time they are asked for, so a game that only uses the vector font never pays for them.
  `renderer_mark`, `renderer_rewrite_rect`, `renderer_rewrite_round_rect`, `renderer_shift` (`render/renderer_patch.h`).
- May: the interface's seam to the world, and camera rigs. `render/uiview.h`: a `UiView` is one small struct a host
  fills once a frame from whichever renderer drew the world (`ui_view_from_view3` / `_view3r`, `ui_view_from_depth3`,
  `ui_view_from_camera`, `ui_view_from_eyeview`; `_at` forms for a world drawn relative to an origin in doubles).
  `ui_view_project` says where a world point is on the screen, `ui_view_ray` what ray lies under a screen point,
  `ui_view_pick_nearest` which of a list of points is under the pointer. `render3d/rig3d.h`: a `Rig3` places a camera
  by one of four rules (first person, third person on a lagging boom, orbit, top), switched with a blend
  (`rig3_set_kind`), and gives the eye in doubles and a basis blended between ticks. `quat_from_basis` joins
  `render3d/orient3d.h`. `render3d/dvec3.h` is now in the core part (same path).
- `neon_view`: its readout and keys are panels made of the pieces. `--no-hud` is gone: a saved frame takes the world
  alone, and `--capture none|ui|show|all` says otherwise.
- The demo's Input carries the player's bindings (`input_copy_bindings`), so a HUD's key prompts name real keys
  while the demo plays. A title's GAME part may draw through a pass of its own (the lit pass) and nothing in the batch.
- Documents: the guide, ARCHITECTURE.md and DEVELOPERS.md cover the interface and engine 0.44 to 0.53: the layers of
  a frame, the fonts, a HUD from the pieces, an options screen, a screen as a table of parts, pins, camera rigs, how a
  screen's default is proven unchanged; TECH_DEBT.md TD-035 to TD-044.
- Labs: LAYERS, SDF FONT, UI, UI SCREEN, RIG 3D, TITLE LAYOUT, SCREEN LAYOUT; VECFONT shows three faces and styled
  text. Tests: `layer`, `sdffont`, `ui`, `ui_live`, `ui_screen`, `ui_backdrop`, `uiview`, `rig3d`, `screen_parts`,
  `kit.bake_font`; once a game: `title`, `screens_menus`, `screens_pages`; `labs.labs_interface`.
- Migration: nothing for a game that uses none of the new work. The "Must" lines above apply only to code written
  against this unreleased work or that sized arrays by the old `VECFONT_MAX_SEGMENTS` / `VECFONT_FACE_COUNT`.

## 0.53 (2026-12-02): a recorder for hosts, the viewer's tours, the README's intro clip

- May (hosts): a RECORDER in the host runtime. `HostDesc.rec_path`, `rec_start_frame`, `rec_frames` and `rec_fps`
  (`core/host.h`) save a run of frames as `<rec_path>_%05d.bmp` on a FIXED clock: every frame is exactly 1 / rec_fps
  seconds of ticks, whatever the real time it took, so a recording is the same on every run and a slow machine
  records as smoothly as a fast one. `Host.rec_failed` reports a failed write. Nothing to change in a game.
- `neon_view`: scripted cameras, `--tour orbit|descent|skim`, each a pure function of time (with `--lat`, `--lon`,
  `--heading`, `--sun`, `--no-hud`), and `--rec`, `--rec-start`, `--rec-frames`, `--rec-fps` to record one.
- `tools/make_intro.py` cuts the README's intro clip (`docs/media/kit-intro.webp`) from `docs/media/intro.cfg`:
  folders of recorded frames, a game's raw recording and stretches of existing clips. Python 3 with Pillow; no ffmpeg.

## 0.52 (2026-12-02): the runtime as a library, a host runtime, neon_view

- New: the runtime is a LIBRARY. `neon_kit` is the engine files that depend on no game (the renderer, the lit pass,
  render3d, physics, the generators; `src/` and SDL3 public), and `neon_add_host(<target> SOURCES ... [FOLDER]
  [INCLUDES] [SHADERS])` builds a program that is not a game on it. `neon_gen` links it and no game.
- New: `core/host.h`, a host runtime with no game: the window and the GPU (`host_open_window_and_gpu`, now the App's
  too), a fixed-step loop with update and draw callbacks (`host_run`), raw per-tick input (`HostInput`: keys by
  scancode, the mouse, the wheel), and for unattended runs a number of frames and a `.bmp` snapshot. Limits: vsync
  only (no frame-rate cap); the picture's logical size is the renderer's 1920 x 1080. Test `kit.host`.
- New: `neon_view` (`view/`), the first windowed host that is not a game: the seeded planet of `neon_gen`, live, with
  a free camera from orbit down to the ground, the seed and the relief changed while it runs, and export to glTF.
  `<build>/view/neon_view [--seed N] [--radius R] [--relief H] [--height M]`; `view/README.md` has the keys.
- `gen_planet_export` (`gen/gen_planet.h`) lets any host write a planet. `startup_fail` moved to
  `core/startup_fail.c` (the shared shader loader calls it). Nothing for a game to change: a game builds as before.

## 0.51 (2026-12-02): neon_gen, the first headless host: a planet to a glTF file

- New: `neon_gen` (`gen/`), the first headless host. `neon_gen planet --seed N --out FILE.glb [--level L] [--radius R]
  [--relief H] [--workers W] [--no-color]` writes a seeded planet as one glTF 2.0 binary mesh with no window and no
  GPU; the same seed gives the same bytes whatever `--workers` is. Built with the engine at `<build>/gen/neon_gen`;
  `gen/README.md` has the levels and how to open the file. Tests `kit.gen_planet`, `kit.gen_planet_same`.
- May: `render3d/planet3d.h` gives the pure part of the planet to any caller: `planet3_build_patch` (one patch's
  vertices, no `Depth3`, no GPU, the caller's `Planet3Scratch`), `planet3_patch_numbers`, `PLANET3_GRID_VERTICES` and
  `PLANET3_GRID_INDICES`. The planet's own jobs call the same function.
- May: `systems/gltf_write.h`, a streaming glTF binary writer (POSITION with its bounds, NORMAL, COLOR_0, 32-bit
  indices; a temporary file renamed when complete; the same input gives the same bytes). Nothing for a game to change.

## 0.50 (2026-12-02): a whole planet, built on the job queue

- May: `render3d/planet3d.h` (fps part; from an outside game), a whole planet for the lit pass: a cube sphere of patches
  in a quadtree, refined round the eye (the pixels a quad spans, the horizon, a view cone), built from the caller's
  pure surface function into a fixed pool of refilled indexed meshes, with skirts against cracks, placed in doubles.
  Its patches are built as jobs on the host's `core/jobs.h` queue (`Planet3Desc.jobs`, borrowed and shared; NULL builds
  them inside `planet3_update`): the planet starts no threads, and `planet3_release` takes its own jobs out of the
  queue. The surface is the same on every machine; which level of detail is drawn on a given frame depends on thread
  timing, except with no queue or 0 workers. The PLANET 3D lab (`planet3d`: a globe of `core/noise3d.h`); test
  `test_planet3d`.
- Migration: a game with its own copy of the planet deletes it, includes `render3d/planet3d.h`, replaces
  `.workers = n` with `.jobs = &queue` (a `Jobs` made with `jobs_init(&queue, n, ...)`), and shuts the queue down after
  `planet3_release`.

## 0.49 (2026-12-02): patterns anchored to a mesh

- May: patterns ANCHORED to a mesh. `depth3_mesh_set_anchored(&mesh, true)` (`render3d/depth3d_mesh.h`) places a
  retained mesh's patterns and detail pictures in the mesh's own space, so they ride with it (a mesh that moves or
  turns, a world drawn relative to the eye) and every copy shows the same. Off as made: nothing drawn before changes.
  `Depth3.instances_anchored` counts a frame's anchored copies. The ANCHORED lab (`anchored`); test
  `test_mesh_anchored`. Limits: an anchored pattern follows the copy's scale; lava's flow, the glass's ripple and the
  sky stay placed by the world and the clock.
- `render3d/depth3d.h` describes the convention for worlds larger than floats: places in doubles, an origin chosen
  each frame, everything drawn at `dvec3_relative(place, origin)`.
- Must (only for a game with its own vertex shader feeding `kit_depth3d.frag`): also write `v_pattern` (vec4, location
  7: xyz the world position, w 0) and `v_pattern_normal` (vec3, location 8: the world normal).

## 0.48 (2026-12-02): orbits stepped by hand, one set of orbit formulas

- May: `render3d/orbit3d.h` (3d part), orbits flown by hand, in doubles: bodies under one planet's gravity stepped by
  velocity Verlet (`orbit_step`, `orbit_body_step`, a push held through the tick), a frame locked to an orbit
  (`orbit_locked_basis`, `orbit_frame_at`: what a flight assist holds a craft to) and a planet's shadow with the sun's
  soft edge (`orbit_sunlight`). From an outside game. The ORBIT 3D lab (`orbit3d`); test `test_orbit3d`.
- May: `render3d/kepler.h` gains `kepler_mu_for_period`, `kepler_circular_speed` and `kepler_pull`, the one set of
  formulas the clock, the gravity wells and `orbit3d.h` share; `orbit_body_from_kepler` and `orbit_kepler_from_state`
  carry a body between the clock and the integrator. `kepler_mu_for` and a well's pull may differ from before in the
  last bit.
- Migration: a game with its own copy of `game/orbit.c/h` deletes it, includes `render3d/orbit3d.h`, and
  renames `orbit_gm_for_period` to `kepler_mu_for_period` and `orbit_circular_speed` to `kepler_circular_speed`.

## 0.47 (2026-12-02): lathe and sweep shapes

- May: `render3d/lathe3d.h` (fps part), hard-surface shapes from a few numbers, drawn into a `Depth3` (usually a
  collecting pass kept as a retained mesh): `lathe3_draw` turns a profile round the y axis (open or closed),
  `sweep3_draw` carries a tapering rectangular beam along a path with capped ends, `window3_row_draw` sets a row of lit
  and dark windows round a circle. From an outside game's station. The LATHE 3D lab (`lathe3d`) shows a tank, a dome, a
  ring and a pylon, FIRE changing the segments; test `test_lathe3d`.
- Migration: a game that kept its own copy (`game/render3d/lathe3d.c/h`) deletes it and includes
  `render3d/lathe3d.h`; the functions are unchanged.

## 0.46 (2026-12-02): a job queue

- May: `core/jobs.h`, a fixed job queue for work a frame cannot afford (building meshes, terrain, paths): up to 64 jobs
  run by up to 8 worker threads (`jobs_init`, `jobs_add`, `jobs_state`, `jobs_release`, `jobs_cancel`, `jobs_wait`,
  `jobs_busy`, `jobs_shutdown`). The caller owns the `Jobs` (fixed size, no allocation after `jobs_init`) and one
  thread calls it; a job is a function and the caller's data. With 0 workers every job runs inside `jobs_add`, in
  order: tests and headless runs use that. The queue decides no order the world can see: a caller that needs the same
  result on every machine takes results in slot order after `jobs_wait`. Test `test_jobs`. Nothing to change.
- Labs (no change for a game): the JOBS lab (`jobs`), a field built in row jobs that is the same with 0, 2, 4 or 8
  workers; `lab_on_leave` (`labs/game/lab.h`) lets a lab release what it owns that is not on the GPU when it is left.

## 0.45 (2026-12-02): 3D noise in doubles; the uniform structs checked at compile time

- May: `core/noise3d.h`, seeded 3D gradient noise in DOUBLES, for planet and terrain generators (a point on a globe
  thousands of kilometres across keeps its detail): `noise3d` (-1 to 1), `noise3d_fbm` (octaves, lacunarity, gain; -1
  to 1) and `noise3d_ridged` (0 to 1). Pure functions of the seed and the point, the same on every machine; no state,
  no allocation. `core/noise.h` (2D, float, wrapping) is unchanged. The NOISE 3D lab (`noise3d`) shows a slice moving
  through the field; test `test_noise3d`. Nothing to change.
- No change for a game: the C structs pushed as uniform data (the lit pass, water, ground rings, bloom, composite,
  flow) are checked against their shaders' std140 blocks when the code compiles (`_Static_assert` on each struct's
  size and every member's offset), and each hand-typed sampler, storage-buffer and uniform-block count names the
  shader declarations it mirrors. A struct and a shader that disagree now stop the build instead of drawing wrong
  pixels. Every struct and count was found correct.

## 0.44 (2026-12-02): a game's engine version is checked; the build records the engine's commit

- Must (only for a game that names a newer engine than it builds with): `NEON_GAME_NEEDS_KIT` is now a gate. A game
  whose `game.cmake` needs a newer engine than the one found stops the configure, with a message naming the game, both
  versions and the engine's folder (with several checkouts of the engine on one machine, a game could build against
  the wrong one and fail later, or not at all). Update the engine, or point `-DNEON_KIT_DIR` at a newer one. An older
  or equal need, or none, configures as before. Test `kit.needs_kit_refuses`.
- May: the build records which engine it was made from. The configure prints `Neon Kit <version>, commit <hash>, in
  <folder>`, and `--version` prints `<name> <game version> (Neon Kit <version>, commit <hash>)`; `-dirty` follows the
  hash when the engine's tracked files have uncommitted changes, and it is `unknown` without git (a release tarball).
  The commit is read when CMake configures, so it is as old as the last configure.

## 0.43 (2026-12-02): the engine draws the sky, last; labs in 3D; tidy for game repositories

- May: the `tidy` target reads every `.c` under a game's `game/`, subfolders included (`game/render3d/*.c` was never
  analysed before), and reads a file with no `.clang-tidy` in its folder or any folder above it with the engine's own
  settings (`--config-file`): a game in its own repository no longer stops with "no checks enabled". A game that keeps
  a `.clang-tidy` of its own is read with that one. Nothing to change; a game with code in subfolders of `game/` may
  see findings there for the first time.
- Labs (no change for a game): the labs can draw through the lit depth pass. `labs/game/lab_gpu.h`: `lab_depth3(r)`
  gives a lab the program's one shared `Depth3` (NULL with no GPU), `lab_gpu_on_release` registers a lab's function
  that releases its own GPU objects, and `labs_gpu_shutdown` (the labs' `GAME_GPU_SHUTDOWN`) calls those before it
  shuts the pass down. New lab MESH REFILL (`mesh_refill`): a pool of nine refilled meshes (0.41) drawn through shared
  indices (0.42), FIRE switching to plain triangles, ALT stopping the refills; test `test_lab_mesh_refill`.
- May (changes the picture of no game): the lit pass draws THE SKY ITSELF, after everything opaque. `Depth3Scene.sky_box`
  (default 10,000 km, from `depth3_scene_default`) is the distance of a box it draws round the eye in the sky pattern,
  last, so the depth test leaves out every sky pixel something nearer already covers before the sky's shader runs (in
  one game, half the screen is a planet). A game that draws its own box of `DEPTH3_PATTERN_SKY` faces may delete it
  (they were drawn first, so every sky pixel was shaded, then covered); kept, it still looks the same. `sky_box = 0`:
  no box of the engine's. `halls` no longer draws one.
- The space sky costs less per pixel, looking the same: the galaxy's clumps and dust are worked out only near its band,
  a nebula's wisps and colour only inside its clouds, the stars from the 2 x 2 nearest cells of each layer instead of
  3 x 3 (each star's glow now fades out by half a cell, so none is cut off), and the scene's planet only when it has
  a radius (`planet_radius` 0 left a faint glow where it pointed: now nothing, as documented).

## 0.42 (2026-12-02): shared indices for meshes

- May: SHARED INDICES for retained meshes (`render3d/depth3d_mesh.h`). `Depth3Indices` is a list of triangles as
  16-bit vertex numbers, made once (`depth3_indices_init`, `depth3_indices_release`) and shared by any number of meshes;
  `depth3_mesh_init_room_indexed(&m, pass, capacity, &numbers)` makes a room drawn through it, refilled as any room with
  its vertices only (each once, not once a triangle). Such a room on a GPU pass keeps no CPU copy. For a grid (a
  planet's patches) that is about 6 times fewer vertices to store and to shade, and with no CPU copy about 11 times less
  memory a mesh. New field `Depth3Mesh.indices`. A plain mesh, and every mesh on a collecting pass, is as before.

## 0.41 (2026-12-02): refillable meshes

- May: retained meshes that can be REFILLED (`render3d/depth3d_mesh.h`). `depth3_mesh_init_room(&m, pass, capacity)`
  makes a mesh with room for `capacity` vertices and none in it yet; `depth3_mesh_refill(&m, pass, vertices, count)`
  replaces all of its vertices (up to its room) with no allocation, its GPU buffer cycled so a frame in flight keeps the
  old ones, its culling sphere worked out again. A fixed pool of rooms streams geometry that changes now and then (a
  planet's patches refined round the eye) without allocating in the game loop. New field `Depth3Mesh.capacity`.
- Fixed: the lit pass's fog (`kit_depth3d.frag`, `kit_depth3d_water.frag`) gave NaN, drawn black and spread by the
  bloom, for a point far below the eye (tens of kilometres with the default `fog_falloff`: a planet's ground seen from
  orbit), even with `fog_density` 0. No fog now means no fog, and the height term is held finite.
- Engine-internal: `gpu_staging_upload_buffer` takes a `cycle` flag (`render/gpu_staging.h`); a game that calls it
  directly adds `false` for the old behaviour.

## 0.40 (2026-12-01): a new space sky; sharp on HiDPI

- May: a new space sky for the lit pass (`DEPTH3_SKY_SPACE`). Stars are round points about a pixel across at any
  resolution (they were squares about ten pixels wide at 1080p): three layers, few bright and many faint, coloured
  from blue-white to orange-red, denser along the galaxy's band, no longer twinkling. New: a galaxy band with clumps
  and dark dust lanes, clouds of nebula blending between two colours, and the sun's disc with its glare (the scene's
  `sun_dir` and `sun`). New `Depth3Look` fields: `star_colour`, `galaxy`, `galaxy_axis`, `galaxy_core`,
  `galaxy_width`, `galaxy_dust`, `nebula2`, `nebula_amount`, `sun_radius`, `sun_disc`, `sun_glare`. Changed meaning
  and defaults: `nebula` is the clouds' first colour (it was a faint band), `star_share` is the share of the finest
  layer's cells holding a star (0.25; it was 0.0035), `star_brightness` the brightest stars' (6; it was 2.5), `space`
  is darker. A game on the space sky sees the new one at once; one that set `star_share` itself sets it again on the
  new scale. A sun disc shows where `sun_dir` points: `sun_radius = 0` turns it off.
- May: `#define GAME_RENDER_NATIVE 1` in `game/game_info.h` starts new players with Settings > RENDER on NATIVE (the
  window's own pixels, sharp on HiDPI and 4K screens) instead of 1080P. Only the default: a saved choice still wins.

## 0.39 (2026-12-01): the lit pass may roll

- Must (only a game that uses the lit depth pass, `render3d/depth3d.h`): the camera of `Depth3Scene` is a full
  orientation, `Basis3 view` (`render3d/orient3d.h`: right, up and forward), in place of `float yaw, pitch`, so the
  lit pass can roll: a craft that banks, loops or flies upside down. Where a game wrote `scene.yaw = yaw;
  scene.pitch = pitch;` it writes `scene.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);` (the same axes, so the
  same picture); a craft that keeps a `Quat` writes `scene.view = quat_to_basis(q);`.
  `depth3_camera_axes` is removed: `basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f)` gives the same three directions
  (`.forward`, `.right`, `.up`). `depth3_scene_default` sets the view to `basis3_identity()` (north, level); a scene
  filled with zeros by hand must set `view`, as a zero basis looks nowhere. The shaders, culling, shadows and lamp
  clusters follow the view as they followed the yaw and pitch. Changed with it: `halls/`. The starter, the other
  examples and the labs do not use the lit pass. No lab: the labs have no lit pass yet.

## 0.38 (2026-12-01): one blank starter, five more optional lists, a faster gate

A new game starts blank and is shaped in conversation; the engine asks less of a game.

- May: `game/events.def`, `game/stats.def`, `game/sounds.def`, `game/art.def` and `game/modes.def` are optional, like
  `sfx.def`, `music.def`, `actions.def` and `settings.def` before them. A game without one gets the engine's default
  in `src/defaults/game/`: no events, stats, sounds or images of its own, and the three modes in plain words. A game
  that has them changes nothing; one whose list is empty may delete it.
- New games: the three starters (`starters/2d`, `starters/projected`, `starters/depth`) are replaced by one,
  `starter/`: one shape that moves round an empty field, with the engine's menus round it. `tools/new_game.py` takes
  the title and nothing else (`tools/new_game.py "My Game"` makes `../my-game`); `--kind`, `--list` and the
  positional folder are gone (`--dir DIR` instead). The new game also gets two Claude Code subagents in
  `.claude/agents/` (gate-runner, Explore) and a CLAUDE.md section, "Starting the game". A game made from an older
  starter changes nothing.
- A build folder of the engine made before this version keeps the old `NEON_GAMES` (with `starters/...`) and stops at
  the configure: configure it again with `-U NEON_GAMES` (CLion: Tools > CMake > Reset Cache and Reload Project).
- The gate (`tools/check_games.sh`) builds the starter as it is and as a generated game; 2D and 3D are kept up by the
  examples and the labs.
- Faster builds of several games (the gate): the engine files that depend on no game (about 110 of 160) compile once,
  into the object library `neon_kit_shared` (`tools/kit_split.py` sorts them when CMake configures); the 37 engine
  tests that do not read a game's lists run once, with the first game of `NEON_GAMES`. A game's own build is the
  same. `NEON_GAME_DEFINITIONS` now reaches the game-dependent engine files and the game's own, not the shared ones.
  The gate runs without the outside game when it is not on the machine, with a warning that such a run is not the gate.
- The engine's own repository has the same subagents for its work (`.claude/agents/`: gate-runner, Explore,
  docs-checker).

## 0.37 (2026-12-01): the fixes of the 0.36 code review

A full read of the engine, the games, the labs and the tools found 68 defects; this entry is their fixes. Nothing new for
a game to use beyond the few names listed under "May".

- Must: CMake 3.26 or newer (it was 3.25; `cmake -E copy_directory_if_different`, which copies a game's data, is 3.26's).
  A game's own `CMakeLists.txt` and `CMakePresets.json` say 3.26 too: a game made earlier changes the two numbers.
- Must (only a game that calls them): `backdrop_lights_defaults()` is removed, call `backdrop_lights_default()`;
  `App.show_stats` is removed (the flag is `app->screens.achievements.show_stats`); `HOWTO_KEY_WIDTH` is removed
  (`howto_key_column`); `startup_format` takes a `StartupPlatform` first and `startup_check_frame` takes
  `(bool drawn, Uint64 now_ns)`.
- Must (only a game with save slots): `slot_data_set_text` is for the label only and now gives exactly what `slot_encode`
  accepts (a character past ASCII becomes '?'); the scene and the checkpoint are set with the new `slot_data_set_id`
  (a character outside the id alphabet becomes '_'; false when the text was altered). `SlotData.saved_at` must be
  0 to 4e18. A slot file with a line that is not "key = value", a value too long or a stamp out of range is
  `SLOT_DAMAGED` (it was read as good).
- Must (only a game that calls `kv_parse` and treats an unused result as an error): it returns the number of damaged
  lines (`int`, was `void`); write `(void)kv_parse(...)` to ignore it.
- Must (only a game made from the depth starter before this): `GameSetup.infinite_lives` was ignored. Add
  `World.cheat_infinite_lives`, set it in `world_start` and test it before `w->lives--`, as `starters/depth` now does,
  or the benchmark's scenes past wave 1 start again from wave 1.
- Behaves differently: the demo bot's `tick` is the demo's own count (1 on its first tick), not the program's uptime, so
  the attract demo and a benchmark scene play the same game for the same seed. `App.ui_time` (and the `t` given to
  `GAME_HOWTO_PICTURE`) starts again from 0 every 3600 s, so menu pulses never stall: use it for pulses, and
  `App.ui_ticks` to measure time.
- Behaves differently: `People2d.events` holds the events since the tick before, so the SET_OFF, BLOCKED or GAVE_UP of
  `people2d_go_now`, `_set_schedule`, `_resume` and `_place` is there after the next tick (it was thrown away);
  `People2d.dropped` is no longer reset each tick. Read the list once, after each tick.
- Behaves differently: `NEON_SNAP` alone is an ordinary run; a snapshot run needs `NEON_SNAP_AT` or `NEON_SNAP_REC`, and
  one that cannot start or cannot write a frame in full ends with exit code 5. `--check` counts drawn frames and ends
  with exit code 6 when none can be drawn for 10 s.
- Behaves differently: `fog2d_draw_darkness` draws nothing when `Fog2d.max_vertices` is under `FOG2D_MIN_VERTICES` (96;
  smaller budgets never returned or drew at infinity). `neon_dashed_line` with a `gap` of 0 or less draws one solid line
  and with a `dash` of 0 or less nothing (both looped forever). `tilemap_from_text` and `tilemap_blank` take a cell of 0
  or less as 1. A Kepler orbit whose `ecc` is not in 0 <= ecc < 1 is an orbit of no radius (it gave NaN).
  `depth3_vertices` refuses a count that is not a multiple of 3. An achievement whose `value` or `min_value` is not a
  number is skipped with a log line (it became a filter of 0). Stats stay in 0 to `STATS_VALUE_MAX`.
  `name_entry_repeat_step` is at least 0.01 and rooms' `map_room_min` at least 4.
- Behaves differently: Debug builds with the sanitizers stop at the first UBSan report
  (`-fno-sanitize-recover=undefined`): a test that printed "runtime error:" and passed now fails. Every target is
  compiled with `-ffp-contract=off` (no fused multiply-add), so a replay does not depend on the compiler; on arm64 with
  Clang replay fingerprints may differ once from earlier builds. `tools/bake_tuning.py` bakes the number it read:
  `010` is 10 (it was compiled as octal 8).
- May: `NEON_SAVE_DIR` (environment): a game keeps its files in `<NEON_SAVE_DIR>/<GAME_SAVE_ORG>/<GAME_SAVE_APP>/` on
  every system (`systems/kvfile.h`). `tools/capture_media.py` records with it, so a capture on macOS no longer reads the
  player's own save. `ground_water_stretches` and `ground_bridge_stretches` (`physics/ground.h`) lay a pool or a bridge
  by stretch number. `hud_column` and `hud_row` (`ui/hud.h`). `perf_overlay_gpu_lines`, `texture_array_total_bytes`,
  `audio_take_tuning`, `app_skip_to_wave`. `Depth3Mesh` has an `id` (fill one through `depth3_mesh_init`, or zero it).
- Fixed, input: a mouse click on a button bound to a confirming action no longer confirms the keyboard-selected menu
  row; a click shorter than a tick is no longer lost; an axis held by a mouse button reads as held; with several
  gamepads one pad's resting trigger no longer presses another's held one (`Input.trigger_down` is per pad, and a
  button event sets `Input.mouse_latched`).
- Fixed, screens and start-up: on macOS a failed start has its own words (Metal, no package-manager lines) and its
  message box; `NEON_WAVE` no longer hangs a game without waves; a present mode the swapchain refuses is followed by a
  real switch to VSYNC; a how-to table's `row_count` is held to `HOWTO_ROWS_MAX`; the performance overlay's GPU memory
  shows as two lines that fit its panel (`NEON_PERF_LOG=1` logs the long form).
- Fixed, saves and sound: `scores.cfg` is no longer rewritten on a run that changed no score; the mixer keeps its own
  copy of the tuning it reads (a dev reload raced the audio thread); a sound design with no length is logged and
  silent instead of turning all sound off, and its numbers are brought into range; a journal's time is written and
  read by one family of functions and a time that is not finite is refused.
- Fixed, drawing: back faces are culled along the camera's forward under an orthographic camera; a `shadow_map_size`
  outside 64 to 8192 filters with the texel of the map actually made; a shadow pipeline that cannot be made is logged
  once and that kind casts no shadow (the scene went blank); retained meshes draw in the order they were made, not by
  address; texture uploads report a failed submit and refuse sizes past 4 GB; the GPU ledger's totals stay right past
  16,384 live objects; a half-failed capture set-up keeps nothing; a dialogue line reached again in one update types
  again; an inventory bar with an anchor out of range sits at the top-left; a tile-map minimap far from its map draws
  nothing.
- Fixed, worlds: a wandering walker waits for an unfinished path search instead of standing as if arrived; generated
  pools are right far along a world whose spacing a float cannot hold exactly (land at arena's spacing is the same bit
  for bit); a spacing or cell of 0 no longer divides.
- Fixed, the example games: Orbit takes no input, scores nothing and says GAME OVER once when the ring is lost, and a
  seeker lets go of a foe whose slot was reused; in the arena a life lost between waves is handled there and the next
  wave waits; the labs' list keeps its own scroll under the pointer, their demo shows every lab (240 s), and a lab's
  bot no longer leaves its pointer to the next lab; halls' scene starts from `depth3_scene_default`.
- Fixed, tools and the gate: `tools/check_games.sh` builds with the sanitizers on every system, and with `<before>`
  fails when a fingerprint is missing on either side or nothing was compared; the two refusal tests match the tool's
  message (they passed on any failure); `tools/new_game.py` refuses an id that is an engine test's name and a program
  name that is a CMake or engine target; `tools/check_sizes.py` passes a file of exactly 800 lines;
  `tools/capture_media.py` holds a WebP clip to its playing time; the `tidy` target reads `src/main.c` and
  `tools/sfx_dump.c` and works from a path with a space; `tools/setup_macos.sh` fetches again after a failed fetch.
- Tests: one more engine test per game, `<id>.core` (start-up, the demo's clock, snapshots, pacing; a game does not name
  a test of its own `core`), and `kit.tuning_refuses_unknown`, `kit.tuning_refuses_range` and `kit.tuning_spelling`.
  `labs.labs` also checks that drawing a lab leaves its state as it was.

## 0.36 (2026-12-01): the labs, and the engine candidates of a space game and a story game

- Must (only a game with a test of its own named like a new engine test): the engine's tests are built once per game
  as `<id>.<name>`, and this release adds `names`, `poly2d`, `dvec3`, `kepler`, `eyeview`, `input`, `fog2d`, `sphere3d`,
  `pick3d`, `tilemap_minimap`, `route`, `speedfx3d`, `farscale3d`, `sfx`, `launch`, `cockpit`, `slots`, `places2d`,
  `vecfont`, `script`, `dialogue`, `front`, `people2d` and `journal`: a game whose `NEON_GAME_TESTS` lists one of them
  fails to configure (two targets of one name). A game that had its own copy of a module the engine now holds (its
  vector font, eye view, script runner, dialogue box or journal) deletes the copy and its test and uses the engine's;
  any other test is renamed.
- Must (only a game with lower case in its words): the vector font draws every printable ASCII character (32 to 126).
  `font_draw_text` draws lower case as lower case (it drew capitals) and now has the signs it lacked (the comma,
  apostrophe, quotes, brackets, question mark and the rest); a byte past ASCII is drawn as '?' (it was a gap) and a
  control character takes no room. Capitals, digits and the old signs draw exactly as before, vertex for vertex (the `<id>.vecfont` test). A game whose words were
  written in lower case and meant to show in capitals writes them in capitals (or `SDL_toupper`s them); the controls
  screen does so for SDL's key names.
- Must, for a game that uses `physics/ground.h`: its walking bodies are named after their module, so a game's own `Body`
  no longer clashes with the engine's (the engine's tests are built with each game's headers). Rename `Body` to
  `GroundBody`, `BodyMove` to `GroundBodyMove`, `body_step` to `ground_body_step` and `body_move_default` to
  `ground_body_move_default` (a search and replace of whole words; `blocks_collide` now takes a `GroundBody *`). The
  mixer's `Sound` and `Voice` (`audio/audio.h`) are `AudioSound` and `AudioVoice`: a game that reached into
  `Audio.sound_sets` or `Audio.voices` renames them too. The engine test `<id>.names` (`tests/test_names.c`) defines
  a game's `Body`, `BodyMove`, `body_step`, `Sound` and `Voice` before the engine headers that used those names, so
  a clash fails the build; do not name a game test `names`.
- Fixed: particles and 2D shots drawn inside a zoomed camera. `particles_draw` and `shot2d_draw_*` / `shots2d_draw`
  set the renderer's one scale to WORLD_SCALE (or the look's scale) and then reset it to 1, which threw away a camera's
  zoom: the particles came out unzoomed, and so did everything drawn after them before `camera_end`. They now draw
  through the new scales that nest and leave the scale as they found it.
- May: draw something smaller (or bigger) round its own place inside the scale in force: `RendererScale before =
  renderer_push_scale(r, center, scale)` ... `renderer_pop_scale(r, before)` (`render/renderer.h`, in
  `render/renderer_scale.c`). The lab PARTICLES shows particles bursting in a zooming camera with shapes drawn after
  them keeping the zoom (ALT: the old way). `renderer_set_scale` / `renderer_reset_scale` are unchanged: they replace
  the scale (what `camera_begin` / `camera_end` use).
- Must (only for a game that relied on the old reset): a game that drew its HUD after `particles_draw` or the shots
  INSIDE a camera without `camera_end` got it unzoomed by accident; it now comes out zoomed: call `camera_end` first.
  A game that drew its particles last inside the camera to dodge the bug may draw them in their natural place again.
  A game that called `renderer_set_scale` inside a camera itself has the same bug: use `renderer_push_scale` /
  `renderer_pop_scale` instead. The Renderer's `scale_center` field is now `scale_shift` (a point p comes out at
  p * scale + scale_shift); a game never read it.
- Fixed: the engine test `<id>.run` no longer needs a game action `ACTION_FIRE` (its autofire case holds the engine's
  `ACTION_CONFIRM`), so a game whose `game/actions.def` has no FIRE builds every engine test without a placeholder.
- May: see an engine feature on its own in the labs: `labs/`, one program (`neon_labs`, built by default) with a small
  world for each engine feature (Tab: the next lab, Page Up: the one before, L: a list to pick from; FIRE, ALT, WASD,
  the arrows, the pointer and the wheel for the lab). In a Debug build `NEON_LAB=<name>` opens one lab and keeps the
  demo on it (`NEON_SCENE=bot NEON_LAB=hello NEON_SNAP=/tmp/shot NEON_SNAP_AT=2 ./build/labs/neon_labs`). The first
  lab, HELLO, is the template the others are copied from. Every new engine feature comes with its lab (decided
  2026-12-01): docs/guide/09-engine-work.md, "An engine feature's lab". Nothing changes for a game.
- May: read a trackpad (closes the gap "horizontal scroll and pinch are ignored"). `Input.wheel_x` is the wheel
  sideways (right positive, fractions pass through, "natural" scrolling undone, like `Input.wheel`), and `Input.pinch`
  the pinch since the last tick, as the log of the zoom asked for (`zoom *= expf(in->pinch)`), from SDL 3.4's pinch
  events (`INPUT_HAS_PINCH`: 0 with an older SDL, and `pinch` stays 0). Four new mouse bindings for an action's mouse
  column: `INPUT_MOUSE_WHEEL_LEFT` / `_RIGHT`, `INPUT_MOUSE_PINCH_OPEN` / `_CLOSE`; the controls screen binds them
  when the player scrolls or pinches. One scroll event now presses only the way it went furthest, so a swipe up that
  drifts sideways is WHEEL UP alone (before, any up or down part pressed WHEEL UP / DOWN). `INPUT_MOUSE_BINDINGS` grew
  by four; the old values keep their numbers, so saved bindings stand. The TRACKPAD lab shows every reading (guide:
  04-controls-and-settings.md, "The trackpad"). A game that fills an Input by hand for a bot and clears `wheel` each
  tick may clear `wheel_x` and `pinch` too.
- May: steer by the pointer's place on a trackpad: `input/pointer_stick.h` (`pointer_stick_axes`,
  `pointer_stick_from_input`, `pointer_stick_amount`, `PointerStickStyle`, `pointer_stick_style_default`): its offset
  from the screen's middle (or a centre of the game's own) through a round dead zone, a reach and a curve, -1..1 per
  axis. And switch between captured mouse-look and a free pointer while running: name `GAME_MOUSE_LOOK_ON(world)` in
  `game/game_info.h` (asked every tick of play; `app_mouse_look_wanted`, `app_update_mouse_look` in `core/app.h`). A game
  with `GAME_MOUSE_LOOK` or neither behaves as before. Lab: POINTER STICK. Closes the gap "no pointer-as-joystick
  steering; mouse-look fixed at compile time". docs/guide/04-controls-and-settings.md.
- May: close a screen the World draws inside play (a journal, a map, an inventory) with the usual "back": the optional
  hook `GAME_WANTS_BACK(world)` in `game/game_info.h` answers a `GameBack` (`states/play_back.h`). While it answers
  `GAME_BACK_TO_WORLD`, Backspace and pad B (`ACTION_BACK`) go to the World's `Input` instead of pausing, and Esc and
  Start still pause; `GAME_BACK_AND_MENU_TO_WORLD` hands over Esc and Start too. `play_takes_back` is the decision, a
  pure function; `app_wants_back` (core/app.h) asks the hook. The labs' list now shuts with Backspace / pad B, and the
  lab WANTS BACK shows the hook. Nothing changes for a game without the hook.
- May: choose the launch screen's lines under a craft: the optional hook `GAME_LAUNCH_LINES(ship, lines, max)`
  (`states/launch_lines.h`) writes up to four lines, or none, so a game without shots no longer shows SPEED, SHOT SPEED
  and SHOTS; its `ShipDef` then needs no `speed`, `shot_speed` or `extra_shots`. Without the hook the screen prints the
  same line as before. The lines are built by a pure function (`launch_lines_for`), tested in `<id>.launch`; the lab
  LAUNCH LINES shows them, and the labs' own launch screen shows lines about the bench.
  Must (a game that names `GAME_SHIP_STATS`): the hook is replaced by `GAME_LAUNCH_LINES`; turn
  `void f(const ShipDef *def, char *text, size_t size)` into `int f(int ship, char lines[][LAUNCH_LINE_LEN], int max)`
  that writes `lines[0]` from `ship_def((ShipType)ship)` and returns 1 (the orbit and halls examples and the depth
  starter are changed).
- May: choose the title's menu and where each row leads (`ui/front_menu.h`, `core/app_front.c`): the gap "a front end
  for a story" (New Game, Continue, Load, a Debug chapter list; no launch screen, high scores or name entry). Optional
  hooks in `game/game_info.h`: `GAME_FRONT_MENU(menu, flags)` fills the rows (`FrontMenu`, `front_menu_add`),
  `GAME_FRONT_CHOSEN(action, setup)` answers for the game's own actions with a `FrontRoute` (PLAY changes the
  `GameSetup` it is handed); `GAME_FRONT_NO_LAUNCH`, `_NO_SCORES`, `_NO_DEMO` switch those parts off. The routing is
  one pure function, `front_route`. `app_start_game` is now `app_game_setup` + `app_start_setup` (both public). A game
  naming none of them keeps today's front end exactly (`tests/test_front.c`). Lab: STORY FRONT END. Nothing changes
  for a game.
- May: bake a text file into the program at build time (scripts, levels, dialogue read by the World's rules): list
  `<file> <C name>` pairs in `game.cmake`'s `NEON_GAME_BAKE_TEXT`, then `#include "baked/<C name>.h"` gives
  `const char <C name>[]` (the bytes and a `'\0'`) and `<C name>_size`. CMake alone (`tools/bake_text.cmake`, through
  `neon_bake_text`, which also takes a target); any byte comes through and no literal length limit applies; the file
  is baked again when it changes. A game with its own bake step (a `tools/bake_text.cmake` and an
  `add_custom_command` into `NEON_GAME_GENERATED`) may drop it for the list; its array is then declared in the
  generated header rather than by the game. Recipe: docs/guide/03-rules-and-lists.md, "A text file baked into the
  program"; the BAKE TEXT lab; the `kit.bake_text` test.
- May: `render/vecfont.h` (pure: no renderer): the glyphs in two faces, `VECFONT_DISPLAY` (the engine's look, one
  width) and `VECFONT_READING` (finer, proportional, for dialogue and notes); `vecfont_text_width` / `_span_width`,
  `vecfont_line_height`, `vecfont_wrap` (lines at most a width wide, into the caller's `VecFontSpan` array; it returns
  how many lines the whole text needs, so a box can page) and `vecfont_drawable` (a test's check of a game's words).
  `render/font.h` gains `font_draw_face_text` and `font_draw_face_span` (one wrapped line). Lab: VECFONT. The examples'
  and starters' "drawable" checks call `vecfont_drawable`; `tools/new_game.py` takes any printable ASCII title but `"`
  and `\`. Closes the font gap of a game with story text (lower case, punctuation, wrapping).
- May: dialogue, choices and cut-scenes as text: `systems/script.h` (core). A file of scenes (`say`, `choose` / `opt`,
  `wait`, `set` / `add`, `if` / `else` / `endif`, `label` / `goto`, `goal`, `checkpoint`, `end`; docs/script_format.md)
  is parsed by `script_parse` into a fixed-size `Script` (line-numbered errors, names interned into tables), and a
  `ScriptRun` plays a scene as a pure function of the flags and a `ScriptInput` (advance, choice, done), so the rules
  keep it and the tests play it headless. The runner owns the control flow; everything else is the game's own VERBS,
  listed with the shape of their arguments (`{ "walk", "actor mark", false }`) and handed back as `ScriptCmd`s, so a
  game adds verbs without changing the engine. Closes the gap "a script or cut-scene runner". The SCRIPT lab plays a
  scene beside its source. Nothing changes for a game.
- `systems/lineparse.h`: `lineparse_quoted` (the next word in "double quotes", spaces and `\"` kept) and
  `lineparse_peek` (the next word's first character). `lineparse_next_line` now keeps a `#` that is inside double
  quotes as text (it started a comment before): a game whose own files have a `"` before a `#` comment on one line
  reads that line differently.
- May: a dialogue box over the scene, `ui/dialogue.h` (core). A `Dialogue` (plain data in the World) plays scenes of
  a `Script` (systems/script.h) in a row: the line typed out (`chars_per_second`, a blip every few characters), paged by
  `vecfont_wrap` at the box's width (`lines` a page), the speaker's name and colour, a choice's options with a marker
  (up / down, or a pointer through `dialogue_option_at`), and auto-advance. Its rules are pure (`dialogue_update` with
  a `DialogueInput`: go on, move, point, done) and push the game's events: a `DialogueConfig` (from
  `dialogue_config_default`) names the game's speakers (`DialogueSpeaker` table), its events for a line, a blip, a
  choice moved and made, and its `sound` verb, whose event the box pushes by name; other commands stay in
  `run.cmds[]` for the game. `dialogue_draw` draws the box in the reading face. Lab: DIALOGUE. Closes the gap "a
  dialogue box" (only `ui/speech.h`'s one line over a point existed). Nothing changes for a game.
- May: keep a game's progress in save slots (`systems/slots.h`, core part): several slots, each a `SlotData` of named
  values (flags, counters, choices), the act, scene and checkpoint, the time played, a label and a caller's stamp for
  "when"; text written atomically (a temp renamed over), versioned (the format's and the game's own), a missing slot
  reported empty and a damaged or newer one reported and never half-loaded; Continue picks the newest. The pure half
  (`slot_encode` / `slot_decode`) is for the World and tests, the file half (`save_slots_*`) for the hooks, given the
  folder `GAME_STARTED_UP` gets (NULL in an unattended run: no file touched). Closes the gap "story state and save
  slots" (`systems/save.h` kept settings and craft only). Guide: 03-rules-and-lists.md, "Save slots: a story's
  progress"; lab `save_slots`. Nothing changes for an existing game.
- May: keep a journal or logbook of entries between sessions: `systems/journal.h` (a fixed list of 64 entries, each
  added once by its key, in categories of the game's own, with a time stamp, read and done marks; newest-first lists,
  unread counts; refuse or drop the oldest when full) and its text form (`journal_encode` / `journal_decode`, or
  `journal_decode_kv` from a game's own `kv_parse`), so it sits in the game's save file. `ui/journal_draw.h` draws it
  as a tabbed panel with a scrolling list and the chosen entry's words (wrapped by `vecfont_wrap` in the style's
  `text_face`, the reading face by default), and moves the reader's place (`JournalView`). The lab JOURNAL shows it. Nothing changes for a game.
- May: a synthesiser layer can start late and strike each note again (`audio/sfx_internal.h`). `.delay` is the seconds
  of silence before a layer starts (the sound lasts until its last layer ends); `.restrike`, with `.steps` above 1,
  gives every note the whole envelope again. A two-tone "ding-dong" now strikes its second tone (two layers, the
  second delayed) instead of stepping one held tone down; a bell can ring three times; a layer repeated later is an
  echo. Both fields come last in `Layer` and default to off: every existing design renders exactly as before (the new
  `<id>.sfx` test compares every sound with a frozen copy of the old synthesiser, bit for bit). Also new:
  `sfx_length` and `sfx_render` (`audio/sfx.h`: a sound into a buffer of the caller's, no allocation), and
  `sfx_design`, `sfx_design_length`, `sfx_design_render` (`audio/sfx_internal.h`: read a design, or make one written in
  place). The labs' SYNTH lab plays and draws three such sounds beside the same sounds without the fields; the labs
  gained `EVT_LAB_SOUND` (its value the sound to play) for it. Nothing changes for a game.
- May: collide turned shapes by their shape, not only their box: `physics/poly2d.h` (part 2d). A `Poly2` is a convex
  polygon of up to 8 corners held by value; `poly2_rect`, `poly2_triangle`, `poly2_regular` and `poly2_turned` build
  it turned and placed; `poly2_contains` (point inside), `poly2_points_inside` (the corners of one inside another),
  `poly2_overlap` (the separating axis test, with the least push-out), `poly2_circle` (a circle's push-out) and
  `poly2_ray` (where a segment enters, and the edge's normal). `core/math.h` gains `vec2_dot`, `vec2_cross`,
  `vec2_perp`, `vec2_rotate` and `vec2_normalise` (with a fallback, as `vec3_normalise`); a game that wrote its own
  under these names removes them. The POLY2D lab shows it. Closes the gaps "no 2D polygon collision" and "no
  vec2_rotate, vec2_dot or normalise".
- May: show a 2D world as an eye inside its plane sees it: `render/eyeview.h` (part 2d), a projection from 2D to 1D.
  `eyeview_cast` sends a ray per column from an eye against a fixed array of `EyeShape` polygons and keeps the nearest
  hit, dimmed by an `EyeViewFog` (clear up to one distance, dark past another); an `EyeShape` is a `Poly2`
  (`physics/poly2d.h`) and a brightness, built with poly2d's builders, so what the eye sees is what collides; `eyeview_profile` reads one shape out of the columns as numbers a bot can use
  (its run, its nearest point, how sharply it falls away from it); `eyeview_draw_strip` draws the columns as a band of
  light in each shape's colour. The EYEVIEW lab shows it. Closes the gap "a one-dimensional eye-view".
- May: darkness over a flat world, with lights (`render/fog2d.h`, part 2d): `fog2d_light` says how lit a point is
  (1 within a light's clear radius, falling smoothly to the fog's floor at its sight radius; overlapping lights take the
  brightest), `fog2d_fade` dims a colour by it, and `fog2d_draw_darkness` lays a see-through darkness over the view
  with holes round any number of lights (one grid of gradient quads, split at the holes' edges, within a vertex budget,
  in world units through `render/camera.h` at any zoom). Closes the gap "no 2D fog, darkness or light radius". The lab
  `fog2d` shows it. Nothing changes for a game.
- May: draw a 2D Tilemap's minimap: `ui/tilemap_minimap.h` (part 2d). `tilemap_minimap_fit` (the whole map) or
  `tilemap_minimap_follow` (centred on the player, at a scale), then the walls (`tilemap_draw_minimap`: one bar a run of
  wall cells that touch floor, so a whole map stays well inside the vertex budget; an optional `known` query draws
  unexplored walls dim or hides them), filled cells (`tilemap_minimap_cells`: the explored floor, a room lit), the
  camera's view, blips (`TilemapBlip`: squares, or diamonds held at the rim as arrows while off the map), the player's
  heading arrow and a frame; nothing is drawn outside the rectangle. Closes the gap that `ui/minimap.h` suits only square
  3D worlds that wrap: a top-down game no longer draws its own map from the Tilemap. Lab: `tilemap_minimap`. Nothing
  changes for a game.
- May: places of their own joined by doors, for a 2D game whose world is more than one map (the rooms of a house,
  the streets of a town): `systems/places2d.h` (2d part). A table of places (bounds, or a Tilemap's cells through
  `places2_add_place_map`) and doors (a rectangle in one place, an arrival point and facing in another, an optional key:
  `Keys2`, `keys2_with`, `keys2_has`); `places2_check`, the pure "which door does this box touch"; a `Travel2` per body
  ticked by `travel2_tick`: fade out, the place swapped (the `TRAVEL2_ARRIVED` step: the game puts the body at the
  door's `arrive`), black, fade in, with a locked door told once a visit and the re-arm rule (a door the body arrives
  standing in does not take it back until it has stepped out); `travel2_fade` and `places2_draw_fade` draw the fade.
  Recipe: docs/guide/06-2d-recipes.md, "Places joined by doors, with a fade between"; lab: DOORS2D. Closes the story
  games' gap "places joined by doors" (`systems/doors3d.h` is 3D only; `physics/tilemap.h` is one map). Nothing
  changes for a game.
- May: people who live in a top-down world, and a bot that walks to a goal: `systems/people2d.h` (part 2d). A fixed pool
  of people, each keeping a schedule of up to eight stops (a place, an arrive-by time of day or a stay, a facing, a bark
  id) on the game's own clock: each sets off in time, plans a path round a `Tilemap`'s walls (a breadth-first search,
  straightened), turns at a capped rate, plans again when a wall appears across the way, and when a stop is shut off
  tries again and then gives it up and goes on with the day. A script's order (`people2d_go_now`, held until
  `people2d_resume`); events out (set off, arrived with its bark, blocked, gave up); pure and deterministic.
  `people2d_steer_to` turns "walk to that spot" into a move input (-1..1), so a demo bot can walk the player to the
  next goal through a maze. Closes the gaps "people who live in the world" and "a bot that plays to goals" of a 2D
  story game. Seen in the lab PEOPLE2D. Nothing changes for a game.
- May: traffic on routes (`systems/route.h`, part core). A `Route` of up to 32 waypoints (a loop or one-way, a wait at
  each) and a `RouteFollower` per mover: far, moved exactly along the line by time (`route_far_update`, deterministic
  however the time is cut into ticks; `route_far_advance` by distance); near, a body (place and velocity) steered for a
  point ahead on the route, cutting corners a little and slowing into stops (`route_near_update`, a `RouteSteer`); the
  handovers without a jump (`route_to_near`, `route_to_far`); and a `RouteLod` that picks the near movers by distance
  with a band of hysteresis and a budget per tick (`route_lod_update`). Closes the gap "steering helpers but no route
  following and no cheap far simulation" a space game with traffic met. The ROUTES lab shows it. Nothing changes for a
  game.
- May: a world bigger than a float holds (a solar system, a long flight): `render3d/dvec3.h` (3d part, header only)
  gives `DVec3`, places in doubles with the basic operations, `dvec3_relative(p, origin)` (the difference taken in
  doubles, then made a float `Vec3` for the views), and `DVec3Origin`, a floating origin that rebases to the camera
  past its reach (`dvec3_origin_init`, `dvec3_origin_follow`, `dvec3_origin_local`, `dvec3_origin_world`), so
  `view3_*`, `view3r_*` and `painter3_*` only ever see small floats. A game with its own double vector can switch to
  it (names: `dvec3_to_vec3_from(p, o)` is `dvec3_relative(p, o)`). Recipe: docs/guide/07-3d-recipes.md; lab: DVEC3
  (plain floats against the origin, a billion metres out); test: `tests/test_dvec3.c`. Must (only a game with a
  `DVec3` or `dvec3_*` of its own): the engine's tests `<id>.dvec3` and `<id>.kepler` are built with the game's
  headers, so its own names clash; delete them and include `render3d/dvec3.h` (the same fields and operations).
- May: orbits from the clock (`render3d/kepler.h`, part 3d). A `KeplerOrbit` (semi-major axis, eccentricity, incline,
  node, periapsis, period, phase) gives a body's place and velocity at any time in doubles (`kepler_position`,
  `kepler_velocity`: worked out from the time, never stepped, so nothing drifts and the time may run at any speed),
  points along it (`kepler_point_at_angle`, `kepler_points`), Kepler's equation and third law
  (`kepler_eccentric_anomaly`, `kepler_period_for`, `kepler_mu_for`), its ring drawn cut at the near plane
  (`kepler_draw_orbit`, `kepler_draw_orbit_r` for a rolling camera), and gravity wells (`kepler_well_pull`: mu / d^2
  inside a radius, none outside; `kepler_well_find`: the innermost well holding a point). Closes the gap "nothing for
  orbits" a space game met. Places and velocities are `DVec3` (`render3d/dvec3.h`), a well's centre too, so they
  go straight into a floating origin. The KEPLER lab shows it. Nothing changes for a game.
- May: draw planets with `render3d/sphere3d.h` (part 3d): lit spheres through the 2D batch, any number of them.
  `sphere3_draw_lit` draws a dot, a 2D disc (night fill, steps of light to a terminator of chosen softness, bands of
  latitude, an atmosphere rim, an outline) or, once the sphere reaches the near plane or covers several screens, the
  ground, a grid and the horizon in 3D; `sphere3_draw_rings_back` / `_front` draw rings in two halves round it (split at
  the sphere's horizon plane, so the sphere hides the far half and the near half crosses it); `sphere3_project` says how
  a sphere is seen and where, `sphere3_surface_line` draws a game's own patterns on it. Closes the gap of a vector
  sphere (a `Mesh3` holds 48 points; the lit pass paints one backdrop planet). The lab SPHERES shows it. Nothing
  changes for a game.
- May: an orthographic camera and picking. `view3_set_ortho(&v, half_height)` (`render3d/view3d.h`) turns a `View3`
  (or a `View3R`'s base) orthographic, for a tilted map or a diorama: every view3_ drawing, clipping, particle and
  billboard path draws it unchanged, depths still sort and fog. `view3_scale(&v, depth)` is the screen units per world
  unit in either projection (use it where a game wrote `focal / depth`; the projected starter does); `view3_forward`,
  `view3_up`. New `render3d/pick3d.h`: `view3_screen_ray` / `view3r_screen_ray` (the pointer's ray, for
  `physics/collide3d.h`'s ray tests), `view3_screen_ground`, `view3_pick_nearest` / `view3r_pick_nearest` (the point
  projected nearest the pointer). The lab ORTHO PICK shows them. `View3` has a new field, `ortho`, set by `view3_init`:
  nothing changes for a game.
- May: show speed in a projected 3D game with `render3d/speedfx3d.h` (part 3d): `speedfx3_fov` / `speedfx3_fov_log` give
  the field of view a speed wants, a `SpeedFx3Fov` eases the view towards it tick by tick (`speedfx3_fov_follow`,
  `speedfx3_fov_at`), and a jump or warp draws a tunnel of rings and streaks along the view with its spool-up
  (`speedfx3_draw_spool`, `speedfx3_draw_jump`, `speedfx3_draw_tunnel`, a `SpeedFx3Tunnel` look from
  `speedfx3_tunnel_default(seed)`), deterministic from the seed and the time. Closes the gap of a fixed view and no
  jump tunnel (a game drawing its own can move to these). Speed streaks stay `sky3_draw_dust`. A lab, SPEED FX
  (`NEON_LAB=speedfx`): a ship through a field of markers, W/S the throttle, FIRE a jump. Nothing changes for a game.
- May: draw a solar system's bodies through the painter (`render3d/farscale3d.h`). `farscale3_body` moves a far body
  in along the line from the eye and shrinks it by the same share (the same place and size on the screen, from numbers
  no larger than a cap; the drawn distance never decreases as the true one grows). `farscale3_sphere_key` and
  `farscale3_point_key` are painter keys by distance from the eye, a sphere's being the distance to its outline: a
  ship in front of a planet's near side is drawn after it, a moon behind its edge before it, and a planet flown low
  over (its centre below the camera, its usual depth about 0) no longer covers the ship ahead. `farscale3_sphere_hides`
  is the exact test. Closes the "sorting at system scale" gap of a game drawn at that scale. The FAR BODIES lab shows
  it with and without. `Painter3` is unchanged: nothing changes for a game that does not use it.
- May: a cockpit round a cockpit eye: `ui/cockpit.h` (part 3d) draws, in screen units after the world, a canopy frame (two
  struts from the dash to the top corners, a bow across the top, the dash line with its hump, a dash panel and a tint over
  the glass, all from a `CockpitStyle`; `cockpit_style_default()` is a fighter's) and dash gauges made of neon lines (a
  speed tape, a throttle bar, an attitude ball from the pitch and roll: `cockpit_draw_gauges`, or each alone). A
  `CockpitPose` (a small roll and an offset) makes it all sway against the world; `cockpit_point` hangs a game's own
  instruments on it. Closes the "no cockpit frame" gap: a game with a rigid `chase3` cockpit eye no longer draws its
  canopy by hand. The COCKPIT lab flies through a field of markers from the cockpit. Nothing changes for a game.
- May: run clang-tidy on macOS. On Apple the `tidy` target also finds the clang-tidy bundled with JetBrains CLion and
  Homebrew's llvm (`-DCLANG_TIDY=<path>` names another), and passes what a clang-tidy not built by Apple needs: the
  target (`--target=<arch>-apple-macosx<version>`), the SDK when CMake does not, and Apple clang's own headers when
  the clang-tidy has none (with `-DSTBI_NO_SIMD`: those older headers' SIMD intrinsics do not parse in a newer
  clang). docs/BUILDING_ON_MACOS.md, "clang-tidy". Build tooling only: no lab.
- The newer clang-tidy's findings are fixed for every platform: the engine's tests compare values bit for bit through
  `same_bytes` (tests/test_common.h), which says why bytes and not members (a determinism check; 0 and -0 differ) and
  when it is safe (no padding, or padding zeroed); `test_perf.c` keeps its block when a `realloc` fails; the labs'
  `lab_info` takes an `int` index, so the list draws its rows without casting to the enum. A game's own tests may use
  `same_bytes` too; nothing changes for a game.
- May: one game with several kinds of view (a flat world, a line, a world in perspective): the kinds are starters,
  not limits, since every game is built with all the parts. The recipe: docs/guide/01-start.md, "One game, several
  kinds of view" (a mode per scene in one World, each drawn with its own camera, one input and one save; the labs are
  the worked example). Docs only: no lab.

## 0.35 (2026-12-01): macOS, drawing through Metal

- May: build on macOS (docs/BUILDING_ON_MACOS.md, `tools/setup_macos.sh`). On Apple the build also translates every
  SPIR-V shader to MSL (`shadercross`); `render/shader.c` loads the `.msl` when the GPU device takes MSL, and
  `core/app.c` asks for SPIR-V or MSL. A game's own shaders (`NEON_GAME_SHADERS`) get the same, with no change.
  On Apple the build searches `NEON_DEPS_DIR` (default `~/.local/neon-deps`), so CLion builds with no settings.
- On Apple, `NEON_SANITIZE` (ASan and UBSan in Debug builds) defaults to OFF: with them a 3D game's Debug build ran
  at a few frames a second on an Intel Mac (docs/BUILDING_ON_MACOS.md). `-DNEON_SANITIZE=ON` turns them on. Linux
  is unchanged.
- Fixed for Clang: three static shape tables initialised from `static const Color` variables (a GCC extension) in
  `sample/game/howto_pages.c` and the 2d starter's `ship.c` and `world_draw.c` now use macros; four `backdrop.h` files
  and `halls/game/world_draw.c` gained their final newline.
- Fixed: `systems/nav3d.c` zeroes each node before filling it, so two builds of a map are equal byte for byte with any
  compiler (Clang left the padding unset). `core/heapcount.h`'s `heapcount_rss_bytes` reports on macOS too.
- Fixed: the `kit.new_game` and `kit.optional_lists` tests pass the build's `CMAKE_MAKE_PROGRAM` to the CMake they
  run, so they pass where Ninja is not on the PATH (CLion's bundled Ninja).

## 0.34 (2026-11-30): water: a sea with waves, surf and shallows in the lit pass

**May: water in the lit pass** (`render3d/depth3d_water.h`). A `Depth3Water` (a plain value: a sea `level`, up to
eight Gerstner `Depth3Wave`s, the look) is drawn by `depth3_water_draw(d, &w, time)` between `depth3_begin` and
`depth3_end`, after `depth3_water_init(d)` once: nested rings of the ground's grid round the eye, the waves made in the
vertex shader, culled block by block, blended last in the main pass (no shadow cast; the sun's received). The look: deep
to shallow colour by the depth over a shore (`w.shore`, a `Depth3Terrain`), foam on crests and along the shore, a
fresnel mix of the sky and the sun's glint, the many lights, fog, the ground seen through the shallows; ripples
(`depth3_water_ripple`) for splashes and wakes. The rules read the same surface: `depth3_water_height_at` and
`depth3_water_normal_at` (a floating ship, a buoy), `depth3_water_height_seen` for drawing far things on the waves as
drawn. `depth3_water_sea(&w, storm, wind)` fills a natural sea from a calm-to-storm amount. Every GPU object goes
through the ledger ("water.*" tags); nothing is allocated per frame. halls: `NEON_HALLS_WATER_DEMO=1` (or
`NEON_HALLS_DEPTH_DEMO=water`) draws a beach, a sea, a boat, buoys and crates. Tests: `<id>.water3d`.

## 0.33 (2026-11-30): four times the mesh copies, a reach with a look, a World of any size

**May: four times the mesh copies, and a reach with a look.** `DEPTH3_MAX_INSTANCES` is 32768 a frame (was 8192: a
4 km city's buildings, lit windows, lamps and ground tiles together went past it); the instance buffers grow with it
(about 7.9 MB on the GPU for the three passes' regions, allocated once). `depth3_mesh_draw_reach_look` takes a
`Depth3Reach` and a `Depth3InstanceLook` together (a glowing lamp head left out past a distance); `depth3_mesh_draw`,
`_reach` and `_look` are it with NULLs. Tests: `<id>.lights3d` (the call with both, in a collecting pass).

**Fix: a World of any size.** `main` keeps the App (and so the game's World) in static storage, not on the stack: a
World past about 8 MB (a 4 km city with its citizens) overflowed the stack at start.

## 0.32 (2026-11-30): a frame-rate cap and a performance overlay, the GPU memory ledger, culling, many lights; the gate is the starters and one outside game

**The gate is the starters and one outside game; no compatibility shims** (decided 2026-11-30). `tools/check_games.sh` now
builds and tests the engine's examples, the three starters as they are AND as games generated from them by
`tools/new_game.py`, and one outside game (with its replay fingerprints); the other games on the
engine are samples, outside the gate. It builds and tests with
`NEON_CHECK_JOBS` threads (12 unless set). `NEON_GAME_NEEDS_KIT` is documentation: a newer one than the engine's is a
warning, no longer a stop. TECH_DEBT's port log is now the migration notes (what an older game does), not a merge rule.

**Progress may reset in 0.32:** a save written before engine 0.28 keeps its craft under the old keys
`ship_fast_unlocked` / `ship_heavy_unlocked`, which are no longer read (`systems/save.c`): those craft must be earned
again. Nothing else in a save changes.

**May: a frame-rate cap the player chooses, vsync on or off, and no frames for a window nobody sees.** The settings screen
gains FRAME RATE (DISPLAY, 30, 60, 75, 90, 120, 144, 165, 240 or UNLIMITED; 60 for a new player), VSYNC and PERFORMANCE,
saved as `frame_cap`, `vsync` and `show_perf` in `save.cfg` (`systems/save.h`). `core/pacing.h` keeps the cap: a
pure plan picks the swapchain's present mode (VSYNC when the cap is at the refresh, MAILBOX plus a timer under it,
IMMEDIATE plus the timer with vsync off), a deadline schedule that does not drift, and a sleep that ends in a short spin
(twice the OS sleep's measured lateness) so frames start on time; a frame within 4 % of its nominal length is handed to
the fixed tick as exactly that, so a 60 cap runs one tick a frame and a 30 cap two. A minimised or covered window draws
nothing and wakes `tune.pace_hidden_fps` (10) times a second; an unfocused one is capped at `tune.pace_unfocused_fps`
(30; 0 = no lower cap). A benchmark, a snapshot run and a `--check` are never paced, so their numbers and pictures are
unchanged. The settings screen's rows are a little shorter to fit three more. Tests: `<id>.helpers` (the plan, the
schedule, the spin, the snap to whole ticks, the settings through the save text).

**May: the performance overlay** (`ui/perf_overlay.h`). F12 in every build (F12 can no longer be bound), SETTINGS:
PERFORMANCE, or `NEON_PERF=1`: fps, average, p99 and worst frame over the last second, the CPU's own ms, the swapchain
wait and the pacer's sleep, the cap and its present mode, the depth pass's vertices, mesh instances and lights, and a graph
of the last 240 frames. The GPU's own ms with `NEON_PERF_GPU=1` (frames fenced one by one: SDL3's GPU API has no
timestamp queries, so that run is slower). `NEON_PERF_LOG=1` logs the summary once a second. Optional hook
`GAME_PERF_LINES` (`game/game_info.h`) adds up to three lines of the game's own. `RendererStats` gains
`pass_instances` and `pass_lights`, reported by `depth3_end` through the new `renderer_report_pass_counts`; the
swapchain wait (`RendererTiming.wait_ms`) is measured in every run. Tests: `<id>.helpers` (the summary and its p99
from a ring that wrapped, the GPU average over timed frames only).

**Docs: the sprite and billboard path is for 2D games.** In a 3D game, `render3d/billboard.h`,
`view3_textured_triangle` and the renderer's atlas mode are deprecated: draw vector shapes and meshes. Nothing is
removed and the games that use them keep working (`docs/MAKING_A_GAME.md`, `docs/guide/07-3d-recipes.md`).

**May: a GPU memory ledger, a leak check at shutdown, churn and heap counts in the benchmark, and a soak run.**
`render/gpu_ledger.h` (part core): every GPU object the engine makes (buffers, textures, transfer buffers, samplers,
pipelines, shaders) is made and released through small wrappers (`gpu_create_buffer` / `gpu_release_buffer`, and the
same for `_texture`, `_transfer`, `_sampler`, `_pipeline`, `_shader`) that write it in a ledger with a short tag
(`depth3.mesh`, `terrain.height`, `postfx.target`...): counts and bytes by kind and by tag, alive now, at the peak, and
made and released in the last frame (`gpu_ledger_frame_end`, called by the main loop). Pure accounting in static memory (a
hash table of up to 16384 live objects, 96 tags), no allocation; the core (`gpu_ledger_note_create` / `_release`) is
tested headless. To read it: `gpu_ledger_totals`, `gpu_ledger_live_bytes`, `gpu_ledger_live_count`, `gpu_ledger_tag`,
`gpu_ledger_format` (one line, for an overlay). **At shutdown**, after the game's `GAME_GPU_SHUTDOWN` and the engine's own
releases, every object still alive is logged by tag (`gpu_ledger_report_leaks`); a Debug build and every unattended run
(`--check`, `NEON_BENCH`, snapshots) then exits with code 3 (`GPU_LEDGER_EXIT_LEAK`), and so does a release of an object
the ledger never saw made. `core/heapcount.h`: `main` hands SDL counting memory functions first of all
(`heapcount_install`), so every `SDL_malloc` / `SDL_calloc` / `SDL_realloc` / `SDL_free` is counted (works under ASan);
`heapcount_last_frame`, `heapcount_live`, and the process's RSS and the card's VRAM in use (Linux). The benchmark's report
gains a line per scene: `gpu memory: ... | gpu objects created a frame: avg max (frames) | heap allocations a frame: avg
max` (`bench_format_memory`). `NEON_BENCH_SOAK=<minutes>` (with `NEON_BENCH=1`) plays the first game scene that long
and logs every 30 s (`NEON_BENCH_SOAK_EVERY`) the GPU ledger, RSS, heap blocks and allocations a frame, frame p50 / p99 and
the VRAM, then a verdict, STABLE, GROWING or CHURNING (`bench_soak_verdict`), exiting with code 4 on the last two
(`core/bench_soak.c`). Tests: `<id>.helpers` (`test_gpu_ledger`, `test_heapcount`, `test_sort`, `test_staging_size`,
`test_bench_memory`, `test_gpu_ledger_churn`: the same objects made and released 200 times, nothing grows),
`<id>.depth3d` (`test_mesh_leak`: a game that forgets `depth3_mesh_release` is reported; `test_steady_frame`: 100
headless frames of a mesh, a ground rectangle sent again and the ground drawn allocate nothing and make no GPU object).

**May: no GPU object made and no allocation in a steady frame.** `render/gpu_staging.h`: a transfer buffer kept for
uploads (grown to a power of two up to 1 MB, mapped with SDL's cycle flag); a bigger upload gets one of its own, released
at once. The depth pass (`Depth3.staging`: mesh uploads) and each `Depth3Terrain` (`staging`: heights and colours) use it,
so `depth3_terrain_upload` of a rectangle every frame (ground dug or flooded) makes nothing: measured in halls' proving
ground with `NEON_HALLS_DEPTH_DEMO_PULSE=1` (a 32 x 32 patch sent every frame), one transfer buffer and 13 heap allocations
a frame before, none after. `core/sort.h`: `sort_array`, a heapsort that never allocates, replaces `SDL_qsort` (which
allocates its pivot on every call) in the depth pass's instance sort and `painter3_sort`: one allocation a frame fewer for
every game that draws meshes or painter's faces (same order: both comparisons end with a tie-breaker).

**Must, only for a game that makes GPU objects of its own** (a pass of its own, released in `GAME_GPU_SHUTDOWN`):
release a shader returned by `shader_load` with `gpu_release_shader` instead of `SDL_ReleaseGPUShader` (it was counted
when made: released past the ledger it is reported as a leak, and a Debug run exits with code 3). Making its own objects
with the `gpu_create_...` wrappers is optional and recommended (they are then counted and their leaks reported). None of
the example games, starters or games in their own repositories makes GPU objects of its own.

**May: culling in the lit pass: mesh copies, ground blocks and shadow casters left out where they cannot be seen.**
`render3d/depth3d_cull.h` (part fps): `depth3_end` works out the camera's frustum (planes from the view-projection
matrix) and each shadow map's sides once a frame, then keeps each retained mesh copy (a sphere round the mesh, placed with
the copy) and each ground block (every ring is now drawn as 8 x 8 blocks of 16 x 16 cells, a box from the field's lowest
and highest heights, kept per 16-texel tile and updated with each upload) only in the passes that can show it: the main
pass when it is in view, a shadow map when it lies in that map's square AND its shadow, swept away from the sun and
widened by the map's filter and bias, can fall on something in view. Conservative: nothing visible is ever left out.
Nothing to change in a game: what was drawn before is drawn the same. New and optional: `depth3_mesh_draw_reach` with a
`Depth3Reach` (a copy drawn only within a distance, or while it spans enough pixels); `depth3_instance_bounds` and
`depth3_projected_radius` (to pick a level of detail); `depth3_set_culling(d, false)` to compare; the pure tests
`depth3_frustum_from_matrix`, `depth3_sphere_visible`, `depth3_box_visible`, `depth3_sweep_visible`,
`depth3_sphere_placed`; for the ground `depth3_terrain_height_range` and `depth3_terrain_block_box`. `Depth3Mesh` gains
`centre` and `radius`, `Depth3Terrain` `bounds` and `bound_levels` (allocated with the terrain), and the instance
buffer room for each pass's copies (three times the old size). A collecting pass culls nothing (tests count as before).

**May: the benchmark counts what culling kept, and splits the frame's time by part.** A scene drawn with the lit pass
gets "culling, a frame: mesh copies n, drawn n main, n shadow | ground blocks n, drawn n main, n shadow" (`depth3_end`
reports through the new `renderer_report_cull`; `RendererStats` gains `cull`, a `RendererCull`).
`NEON_BENCH_SKIP=shadow,meshes,terrain,stream,cull,depth,bloom` (any of them) leaves parts of the frame out for a whole
run (`RendererTiming.skip`, `RENDERER_SKIP_*` in `render/renderer.h`), and `NEON_BENCH_PARTS=1` does those runs itself:
each scene is measured whole, then once without each part, and one more line reads "where the time goes (gpu ms a frame):
whole x | shadow maps x | meshes x | ground x | streamed x | 3D pass x | bloom x | culling saves x" (`bench_format_parts`;
the GPU's own ms with `NEON_BENCH_GPU=1` too, since SDL3's GPU API has no timestamp queries). Halls' proving ground takes
`NEON_HALLS_DEPTH_DEMO_ROCKS=n` (up to 8000 rocks) to stress the culling. Tests: `<id>.depth3d` (`test_cull_shapes`,
`test_cull_passes`, `test_cull_terrain`), `<id>.helpers` (the culling line, `NEON_BENCH_SKIP`'s list, the parts line).

**May: many point and spot lights in the lit pass, clustered.** `render3d/depth3d_lights.h` (part fps): between
`depth3_begin` and `depth3_end`, `depth3_add_light(d, &lamp)` adds a `Depth3Lamp` (a copied value): a point light, or a
SPOT with a cone (`depth3_spot(pos, dir, radius, color, inner, outer)`: a torch, a headlight). Up to
`DEPTH3_MAX_FRAME_LIGHTS` (4096) a frame beside the scene's own `Depth3Scene.lights`, which go the same way (so the old
limit of 16 in the shader is gone; `DEPTH3_MAX_LIGHTS` stays 16 for the scene's array). Each frame `depth3_end` leaves out
the lights out of view, faded out, black or of no radius; keeps at most `DEPTH3_MAX_SHADED_LIGHTS` (1024), the most
important (brightest and nearest, `depth3_lamp_importance`); and lists, for each of 16 x 9 screen tiles x 24 slices of
distance ("clustered shading", 3456 boxes), the lights whose sphere (or cone) reaches it. A pixel loops over its own box's
list only. Lists are two storage buffers read by `kit_depth3d.frag`, made once by `depth3_init` (no allocation per frame;
at most `DEPTH3_MAX_LIGHT_REFS` (box, light) pairs, `light_refs_dropped` counts the rest). New
`Depth3Scene.light_fade_distance` (0: as before, never): lights fade out smoothly with their distance from the eye over
the last fifth of it, and it sets how deep the clusters reach; a `Depth3Lamp` may have its own `fade_distance`.
`Depth3` gains `lights_shaded`, `lights_dropped`, `light_refs_dropped`; the renderer gains `renderer_report_lights`
(`RendererStats.pass_lights`, `pass_lights_dropped`) and the benchmark's depth-pass line tells "lights shaded n (most
in a frame), dropped m" when a scene had lights. `render/shader.h` gains `shader_load_storage` (a shader with storage
buffers). No shadows from these lights (only the sun's). Pure helpers for tests: `depth3_light_grid`,
`depth3_light_slice`, `depth3_lamp_fade`, `depth3_lamp_sphere`, `depth3_lamp_cells`, `depth3_lamp_pick`. A game
that adds no light and sets no fade is lit exactly as before. Halls gains an opt-in proving ground,
`NEON_HALLS_LIGHTS=n` (any build, off by default; `halls/game/lights_demo.c`): the halls by night, lit by n moving
coloured lights, every sixth a sweeping spot, each with a glowing marker. Tests: `<id>.depth3d` (`test_light_cells`:
the grid, the boxes a point or spot light touches, never leaving out one it lights; `test_light_pick`: the fade,
importance and pick), `<id>.helpers` (the bench line).

**May: a glow colour and a see-through per mesh instance.** `render3d/depth3d_mesh.h`: `depth3_mesh_draw_look(d, &mesh,
&instance, &look)` with a `Depth3InstanceLook` (a glow colour: the copy glows in that colour instead of its tinted albedo's
and keeps casting its shadow; a see-through 0..1 joined with the faces' own, as `depth3_set_see_through`, over a half
casting no shadow). NULL or all zero is `depth3_mesh_draw`. A struct of its own so games' positional `Depth3Instance`
initialisers do not change. An instance is 80 bytes on the GPU (was 64). `depth3_instance_vertex_look` is the shader's
arithmetic on the CPU (a collecting pass draws with it). Tests: `<id>.depth3d` (`test_instance_look`).

## 0.31 (2026-11-30): geometry kept on the GPU (meshes by instancing, a height-field ground), the benchmark says CPU- or GPU-bound

**May: the benchmark says whether a frame waits for the CPU or the GPU, and how full the depth pass is.**
`NEON_BENCH=1` adds a line per scene: the CPU's own time a frame (update + draw + submit, less waiting), the time
spent waiting for a swapchain image, the share of frames that started with the GPU still on an earlier one, and
"bound by: the CPU / the GPU / the display (vsync on) / both" (`bench_bound_by`). SDL3's GPU API has no timestamp
queries, so the GPU's own time comes from a fence: `NEON_BENCH_GPU=1` (with `NEON_BENCH=1`) waits for each frame's
fence right after submitting it and reports "gpu ~x ms (submit to done)"; CPU and GPU no longer overlap then, so the
fps of that run is lower (`core/bench.h`, `render/renderer_timing.c`). A scene drawn with the lit depth pass also
gets "depth pass: vertices used / capacity, dropped": `depth3_end` reports them through the new
`renderer_report_pass` (`render/renderer.h`; `RendererStats` gains `pass_vertices`, `pass_capacity`,
`pass_dropped`). Normal and snapshot runs submit exactly as before. Tests: `<id>.helpers` (the bound-by decision,
the report lines), `<id>.depth3d` (the pass report).

**May: meshes kept on the GPU, drawn by instancing, in the lit pass.** `render3d/depth3d_mesh.h` (part fps): a
`Depth3Mesh` made once from an array of `Depth3Vertex` (`depth3_mesh_init`, copied into a GPU buffer of its own;
`depth3_mesh_release`), and each frame `depth3_mesh_draw(d, &mesh, &instance)` adds a copy placed by a `Depth3Instance`
(a position, three axes whose lengths scale it, a tint, a glow; `depth3_instance(pos, yaw, scale)`, `frame3_instance(&frame)`
in `render3d/shape3d.h`). `depth3_end` draws every mesh's copies in one instanced draw, in the main pass and in the shadow
pass; copies added after `depth3_end_casters` cast no shadow; normals follow any stretch (the inverse transpose). At most
`DEPTH3_MAX_INSTANCES` (8192) a frame, in a list allocated once with the first mesh (`instances_dropped` counts the rest). In
a collecting pass a mesh draw writes its moved vertices (`depth3_instance_vertex`), so tests count them as before. New
engine shaders `kit_depth3d_mesh.vert` and `kit_shadow3d_mesh.vert`. A game that makes no mesh pays nothing and draws
exactly as before. Halls gains an opt-in proving ground (`NEON_HALLS_DEPTH_DEMO=stream|gpu`, `halls/game/depth_demo.c`):
off by default, the game unchanged (with the ground below, it draws both kinds of GPU geometry). Tests: `<id>.depth3d` (`test_mesh_collect`).

**May: ground kept on the GPU, drawn round the eye in rings.** `render3d/depth3d_terrain.h` (part fps): a `Depth3Terrain`, a
square height field (a power of two of texels, 16 .. 8192, `metres_per_texel` apart, wrapping) kept on the GPU as a float
texture with a level per ring size, and an optional albedo texture of the same layout. `depth3_terrain_init`,
`depth3_terrain_upload` (all or a rectangle, from the game's float array), `depth3_terrain_upload_albedo`,
`depth3_terrain_release`; each frame `depth3_terrain_draw(d, &terrain, &look)`: nested rings of one fixed 128 x 128 grid
(geometry clipmaps), each twice the spacing of the one inside and snapped to its own grid, heights and normals read in the
vertex shader, morphing into the coarser ring over their outer cells (no cracks, no popping), drawn in the main pass and
the shadow pass (far rings left out of it). `Depth3TerrainLook` (`depth3_terrain_look_default`): a flat and a steep
material chosen per pixel by the slope with a dithered band, a tint, the number of rings, and an optional curve (the
ground drops by distance² / 2R; `depth3_terrain_drop` for things on it). Pure helpers for tests: `depth3_terrain_texel`,
`depth3_terrain_rings`, `depth3_terrain_vertex` (the vertex shader's arithmetic). New engine shaders
`kit_depth3d_terrain.vert`, `kit_shadow3d_terrain.vert` and the include `kit_terrain3d.glsl`; `kit_depth3d.frag` gains a
`terrain` uniform row read only for the ground's pixels (material -1), so every other face is drawn as before. Measured
in halls' proving ground (4K, Release): 700 rocks and a 128 x 128-cell ground built on the CPU, 6.35 ms of CPU a frame;
kept on the GPU, 0.07 ms (the frame 6.39 to 1.67 ms). Tests: `<id>.depth3d` (`test_terrain`: the levels, the rings, no
cracks where they meet). Limits: TECH_DEBT TD-029.

## 0.30 (2026-11-30): pathfinding, lasting world changes, HOW TO PLAY with the player's keys, the world kit's events, tidy over the tests

**May: the recorder's frame rate, a game's own scenes without `NEON_SCENE`, and a run that waits for the game's
moment** (TD-016). `NEON_SNAP_FPS=25` records at 25 frames a second of game time instead of 30 (1 to 120;
`snap_parse_fps`), and a shots file sets it with `rec_fps = 25` (`tools/capture_media.py`; its clips follow it unless
`clip_fps` is set). A game that defines `GAME_DEV_SCENE_ALWAYS` in `game/game_info.h` has its `GAME_DEV_SCENE` hook
called without `NEON_SCENE` too. A game that defines `GAME_SNAP_READY(world)` (a bool, from a const World) holds a
snapshot run until it returns true: stills and recordings count their times from that frame, and a moment that has
not come in 120 s is given up with a line in the log (`snap_wait`, `snap_waiting` in `core/snap.h`). A game without
the new hooks and a shots file without `rec_fps` work as before. Tests: `<id>.helpers` (the frame rate, the held
run), `kit.capture_media`.

**May: clang-tidy reads the tests, and `REQUIRE` for them.** The `tidy` target now analyses the kit's `tests/*.c` too, with the
same checks as the code, and a game's own `tests/*.c` when its `game.cmake` says `set(NEON_GAME_TIDY_TESTS ON)` (the
example games and the starters do, so a game made by `tools/new_game.py` does; a game without the line is analysed as
before). `tests/test_common.h` gains `REQUIRE(cond)`: a `CHECK` that, on a failure, also leaves the test function (which
returns `void`); use it where the next lines read through a pointer the check is about. `CHECK` is unchanged.

**May: changes to a generated world that last.** `systems/worldchanges.h` (part core): a `WorldChanges` record in the
World of what the player changed in a world made chunk by chunk from a seed, each change a chunk, the thing's number in
it and its new state (all the game's own numbers). `worldchanges_init` (with a forgetting policy), `worldchanges_set`,
`worldchanges_get`, `worldchanges_unset`, `worldchanges_of_chunk` (a chunk's changes as one sorted run),
`worldchanges_clear`. Fixed room for `WORLDCHANGES_MAX` (4096) changes, no allocation (about 96 KB: a World holding one
lives in static memory or the heap); when full, `WORLDCHANGES_FORGET_FARTHEST` forgets the change farthest from the
one being made, `_OLDEST` the one written longest ago, `_NOTHING` refuses the new one; `forgotten` counts them. The
arena keeps its broken crates in it (4096 of them, by chunk, the farthest forgotten first; it remembered 64, the oldest
first). Test: `<game>.systems` (`test_worldchanges`).

**May: a worked example of the land pieces, and checked diagrams.** `tests/test_land3d.c` (the `<id>.land3d` test, built
with every game) puts `physics/heightmap.h`, `physics/scatter.h`, `render3d/landdraw.h` and `ui/minimap.h` together as
a game would: a land and its woods from one seed, crashing into the ground or a standing tree, the land drawn far to near
with a tile look, and a map of the whole world. The projected cookbook's four recipes for them copy it (they copied
the test's copy of an outside game's code before). The diagrams in `docs/diagrams/` were rendered and corrected (the
layers, the parts, the contract, the frame), and `kit.docs` checks every Mermaid block's structure. Nothing to change
in a game.

**May: a rig's limb frames.** `props3_humanoid_limbs(d, &root, &look, &pose, &limbs)` draws the humanoid as
`props3_humanoid` does and fills a `Props3Limbs` with every part's frame (`Props3Limb`: pelvis, waist, chest, neck,
head, jaw, upper arms, forearms, hands, thighs, shins, feet), so a game hangs its own things on a limb;
`props3_quadruped_limbs` and `Props3QuadLimb` do the same for the quadruped. A NULL Depth3 works the frames out
without drawing. `props3_humanoid` and `props3_quadruped` draw exactly as before. Halls' shamblers carry a torch in
the right hand. Test: `<game>.props3d`.

**May: `tools/check_games.sh` from a git worktree.** Run from a linked worktree (`git worktree add`, made anywhere), it
looks for the outside games beside the main working tree (the folder above the one `git rev-parse --git-common-dir`
names) instead of beside the worktree, so it needs no `NEON_CHECK_GAMES` there. `NEON_CHECK_GAMES` still replaces the
list, and a missing folder is still an error.

**May: an optional list added to a built folder is picked up.** The engine now includes `game/sfx.def`, `music.def`,
`actions.def` and `settings.def` through one-line wrappers written into the build folder (`<build>/<id>/lists/game/`),
each naming the game's list or the engine's default; a `CONFIGURE_DEPENDS` glob re-runs the configure when one of the
four appears in or leaves `game/`. Before, a list added to a folder built without it left the engine files that had
included the default uncompiled, and the program mixed two lists (TD-020); a fresh build folder is no longer needed.
`src/defaults` is no longer on the include path (nothing included from it but these four). Nothing for a game to
change. Test: `kit.optional_lists`.

**May: the hooks are told more (TD-015).** All optional; a game that names none builds and runs as before.
- `GAME_ART_WANTED_ON(world, view, want, max)`: the streamed-pictures hook, handed a `const ScreenView *` instead of one
  flag. `state_view` (`states/state.h`) works it out from the screen stack: the `top`, `bottom` and `shown` screens,
  `game_shown`, `game_waiting` (a game on the stack under the menus: SETTINGS opened from the pause menu, the name
  entry), `backdrop_shown` and `title_loop_shown`. A game that keeps its pictures while `game_waiting` no longer has them
  let go and loaded again when SETTINGS is opened over a paused game. `GAME_ART_WANTED` is unchanged (`in_menus` is
  `title_loop_shown`) and is ignored when a game names both.
- `GAME_STARTED_UP(save_folder)`: called once by `app_init` before any player file is read, with the save folder (NULL
  in an unattended run), for files a game brings over from an older version of itself (`app_started_up`).
- `GAME_DAILY_LOCAL_DAY`: the Daily's day is the player's own date instead of UTC's (the default, unchanged); the launch
  and score screens then print the date without "UTC". New: `game_mode_daily_local`, `game_mode_daily_date`
  (`core/game_mode.h`).
- Moved, no change for a game: `app_today`, `app_music_for_world` and `app_music_wanted` are defined in the new
  `core/app_hooks.c` (still declared in `core/app.h`).
Tests: `<game>.systems` (`test_screen_view`: stacks made by hand, SETTINGS over a paused game; `test_daily_day`).

**May: no include crosses the parts' lines (TD-026).** `render3d/math3d.h` (the `Vec3` maths) is in the core part's
list now, beside `physics/wrap.h`, whose two `Vec3` forms need it; it keeps its path, so no include changes.
`render3d/sky3d.c` hashes its stars and dust by `core/hash.h`'s `hash_01` instead of `render/parallax.h`'s
`parallax_hash01` (the same numbers: the sky is unchanged). `kit.parts` has no written exceptions left. Nothing for a
game to do.

**May: HOW TO PLAY shows the player's own keys, and pictures of the game's vector shapes** (`states/howto.h`, TD-014).
A row whose icon is `HOWTO_KEYS_OF(ACTION_X)` is a KEYS row: it prints the keys and the mouse button bound to that
action at the moment the page is drawn ("HOLD LEFT CTRL OR Z": the row's name, if not `""`, goes in front), so a
rebinding on the controls screen shows at once. A row whose image is not loaded (no file, or GRAPHICS = VECTORS) asks
the new optional hook `GAME_HOWTO_PICTURE(r, row, x, y, size, time)` (`game/game_info.h`) to draw its vector
shape; without it, or when it answers false, the bright dot as before. A text row's key column is now as wide as the
page's widest key words plus `HOWTO_KEY_GAP` (48), not a fixed 420 (`HOWTO_KEY_WIDTH` stays, for a game's test that
reads it). New accessors: `howto_keys_action`, `howto_keys_words`, `howto_key_words`, `howto_key_column`.
Tables written before need no change (no field was added to `HowtoRow`). The sample (its FIRE and PAUSE rows, the
craft's hull and the pod's diamond), the arena (JUMP, FIRE, PAUSE) and the 2D and projected starters use them.
Tests: `<game>.parts` for every game, `sample.sample`, `arena.arena`.

**May: a body that finds its way through a maze.** `flow_direction_body(field, map, from, half)` (`physics/flow.h`) is
`flow_direction` for a square of half-size `half` instead of a point: it lines the body up with the row or column to
the next cell before going along it, so a thing following a flow field through corridors one cell wide never catches a
wall's corner. `tilemap_box_path_blocked(map, a, b, half)` (`physics/tilemap.h`) is `tilemap_path_blocked` for the
same square: whether it can walk straight from a to b. `flow_direction` gives the same directions as before. The
rooms example uses both for its crawlers in every mode: one that cannot walk straight to the hero follows the field round
the walls, and no longer wanders off when a corner stops it. Tests: `<game>.helpers` (a body through a winding maze, never
slowed by a wall), `rooms.rooms` (a crawler in a maze reaches the hero without wandering).

**May: a warning when a new game's save names are taken.** `tools/new_game.py` warns (and still makes the game) when the
`--save-org` / `--save-app` pair it writes to `GAME_SAVE_ORG` / `GAME_SAVE_APP` is already used on the machine: by a
`game/game_info.h` in a folder beside the new one, beside the engine or in it, or by a save folder that exists already
(`~/.local/share/<org>/<app>/`). Nothing changes for an existing game. Guide: [starting a game](docs/guide/01-start.md),
"The save names". Test: `kit.new_game`.

**May: billboards through a camera that rolls.** `billboard3_draw_roll` (`render3d/billboard.h`) takes a `View3R`: the
picture stands upright in the world and leans with the horizon, where `billboard3_draw` through `&view.base` stood it
where the un-rolled camera would see it. With no roll it draws what `billboard3_draw` draws. `billboard3_draw` is
unchanged. Test: `test_billboard_roll` in the render3d test (a level camera against `billboard3_draw`, a quarter-turn
roll against corners worked out by hand). TD-018 resolved.

**May: a shot that runs another program.** `tools/capture_media.py` takes `exe:PATH` on a still, a clip or the left of a
pair: that run starts PATH (relative to the folder of the program named on the command line) instead, so a `join` can
cut between several games of one build. The engine's README opens on such a reel (`docs/media/shots-kit.cfg`). Shots
files without it read and run as before. Test: `kit.capture_media`.

**May: the world kit's events through a table** (`systems/events3d.h`, in the fps part). A depth game turns the event
lists of `doors3d.h`, `pickups3d.h`, `hazards3d.h` and `walker3d.h` into its own events with one `Events3Row` a
kit event: the system, its kind, a type to match (`EVENTS3_ANY`), the game's event (`EVENTS3_NONE`: none), where the
value comes from (`EVENTS3_VALUE_ZERO`, `_TYPE`, `_AMOUNT`, `_INDEX`) and an optional act (the game's rule, run
first; it returns the value to emit). Every matching row is used, in the table's order. `events3_doors`,
`events3_pickups`, `events3_hazards` and `events3_walkers` read a list once after its tick; `events3_route` takes
one `Events3Event`. Reading the lists directly works as before. `halls/` and `starters/depth` use it (the same events,
in the same order). Test: `<id>.events3d` for every game (20 engine tests a game now).

**May: the starters, for steadier pictures and livelier bots.** Each starter has a `GAME_DEV_SCENE` hook
(`game/dev.c`) and a Debug scene variable `NEON_GAME_VIEW`: `horde` (2D: the wave's enemies in at once),
`swarm` (projected: the wave's drones in an arc ahead), `barrels`, `key`, `yard` (depth: the player placed); the
README's starter pictures are recorded from them (`docs/media/shots-starter_*.cfg`). The 2D and projected demos play
CLASSIC (`GAME_DEMO_MODE`), so the demo's HUD shows that table's best instead of its own score. The 2D starter has
its own `game/actions.def` (the engine's default moves and FIRE, with the left mouse button bound to FIRE, so it can
be rebound; JUMP, DASH and USE, unused, are gone), its enemies push each other apart, and its bot walks a round of
the room. The depth starter's bot shoots a barrel in sight with a walker in its blast (or with no walker in sight).
A game made from a starter before this keeps its own copy: nothing changes for it.

**May: box traces slide past slanted edges.** `physics/brush3d.h`: `brush3_cut` and `brush3_prism` now also find the
brush's EDGE bevels (Quake's: where two faces slanted off the axes meet, the plane through their edge parallel to an
axis), kept in the new `Brush3.bevels` and `bevel_count` (at most `BRUSH3_MAX_BEVELS`, 16) and tested by
`brush3_trace_clip` after the brush's planes and its box. A box passing near such an edge is no longer stopped early
(TD-024). Boxes, upright prisms and ramps cut along an axis have none and trace as before; a `Brush3` grows from about
420 to about 680 bytes. Nothing to change in a game. Test: `<id>.brush3d` (a box sliding past and into the edge of a
half octahedron).

## 0.29 (2026-11-29): starting a game, the guide by kind, a per-function reference, fixes

**May: start a new game with one command.** `tools/new_game.py DIR --kind 2d|projected|depth --name "My Game"` makes a
game repository from a starter: `starters/<kind>/` copied with the game's own id, program, title, window and save names,
`NEON_GAME_NEEDS_KIT` set to this engine's version, and a `CMakeLists.txt` that finds the engine at `../neon-kit` (or
`--kit`), `CMakePresets.json`, `.gitignore`, `CLAUDE.md` (the working rules for an AI agent), `HANDOVER.md`,
`README.md`, `CHANGELOG.md`, `DESIGN.md`, `TECH_DEBT.md` and `ENGINE_CANDIDATES.md`; `git init` unless the folder is
in a repository already or `--no-git` is given. DIR may already exist; nothing in it is ever overwritten (every file
that would be is listed and nothing is written). The title is checked against the vector font; `--list` shows the
kinds. Test: `kit.new_game` makes and configures a game from every starter.

**May: three starters, one for each kind of game,** in the default `NEON_GAMES` and in `tools/check_games.sh`, so every
engine change builds and tests them. Each is the smallest whole game of its kind, with every engine call named and the
places a game makes its own marked `/* YOUR GAME:`; each has a `starter.cfg` the script reads.
- `starters/2d`: top-down, a room written as text and bigger than the screen (`physics/tilemap.h`, `render/camera.h`),
  enemies in waves that find the way round the walls (`physics/flow.h`), shots (`physics/shots2d.h`), pictures made of
  parts (`render/shape.h`), points, extra lives and the combo (`systems/run.h`), shake and a HUD at anchors.
- `starters/projected`: 3D drawn through the 2D batch in perspective, the neon-vector look: a first-person walk on a
  grid between pillars with drones (`render3d/view3d.h`, `painter3d.h` far to near, `mesh3d.h`, `clip3d.h`, `fog3d.h`,
  `sky3d.h`, `particle3d.h`; `physics/collide3d.h` pushes and sweeps), mouse-look turned between ticks.
- `starters/depth`: first person in the lit depth-buffered pass: a room and a yard of brushes, Quake movement, a
  hitscan gun, and from the world kit trees, a bush, a rock, a crate, a door locked by a key in reach, health pickups,
  explosive barrels and two walkers on a walking map; an exit to reach.

**Docs.** The guide is organised by the kind of game: `docs/MAKING_A_GAME.md` starts with "Choose your kind" (2D, 3D
projected, 3D depth) and a table comparing them, then making a game with `tools/new_game.py` and a reading route per
kind. Four cookbooks in `docs/guide/` (`cookbook-2d.md`, `cookbook-projected.md`, `cookbook-depth.md`,
`cookbook-shared.md`): "I want X: use Y" tables (task, header, functions, the game that does it) and recipes whose
snippets are copied from real code. `docs/diagrams/`: seven Mermaid diagrams (layers, parts, the contract, a tick, a
frame, the three drawing paths, making a game). Every chapter has an introduction. New test `kit.docs`
(`tools/check_docs.py`): every relative link and anchor resolves, every snippet marked `<!-- from: path -->` is a
verbatim copy of that file, and the contents table lists each chapter's titles.

**The headers explain themselves.** Every public header opens with what it is for, the games that use it, its pattern
(a params struct with a default, a fixed pool with events, pure functions) and who owns what, and an Example taken from a
game (` * Example (from <file>):`). Every public function and type has a comment directly above it: what it does, what
each pointer is (in, out, borrowed, kept), what it returns, how long things live. Behaviour kept on purpose says so
("On purpose: ..."). Comments that had drifted from the code were corrected.

**The API reference is per function.** `docs/reference/`: a page for each public header (its job, prose and Example; each
type with its fields' comments; each function with its declaration and comment; `#if` conditions noted), an index page
per layer, and a front page by layer and by part. `tools/api_index.py --check` (`kit.api_reference`) fails when a page
differs from its header; `--missing` lists what has no comment. The parser has its own test, `kit.api_index_parse`.

**The engine's sources by part** (CMakeLists.txt): `NEON_KIT_PART_CORE`, `NEON_KIT_PART_2D`, `NEON_KIT_PART_3D` and
`NEON_KIT_PART_FPS` (the first-person kit), with `NEON_KIT_PART_CORE_PROGRAM` for the two files compiled into each
program. `NEON_KIT_SOURCES` is their union, so every game still compiles every file (the compile commands are identical).
New test `kit.parts` (`tools/check_parts.py`): every file of `src/` is in exactly one part, and no file includes a header
of a part its own does not need (core needs nothing; 2d and 3d need core; fps needs core and 3d), outside two written
exceptions (TD-026). `--list` prints each header's part. ARCHITECTURE.md has a "Parts" table.

**May: new functions beside the old** (nothing a game calls changed): `music_reload` (loads over a `Music` that holds a
track, freeing it), `map_generate_n` (`map_generate` with the caller's array size), `font_fit_size`, the kit tuning value
`title_logo_margin`, `mesh3_cut` (what the 48-point and 48-face drawing limits leave out), `Depth3.failed` (the last
`depth3_end` drew no scene), `Walkers3.ticked_events` and `Hazards3.ticked_events`.

**May: a default for every params struct.** `land_rules_default`, `map_rules_default`, `body_move_default`,
`ground_style_default`, `shot2d_look_default`, `parallax_ridge_default`, `inventory_bar_default`, `hud_bar_style_default`,
`depth3_scene_default`, `heightmap_shape_default`, `scatter_rules_default`, `aim3_shot_default`, `mesh3_style_default`,
`mesh3_oriented_style_default`, `landdraw_tile_look_default`, `chase3_offset_default`, `radar_style_default` and
`reticle_style_default` give the values an example game uses (each header names which): start from one and change a
field or two. `rack_set_slot` sets a slot's capacity and unlimited flag. The quadruped has pose makers like the
humanoid's (`props3_quad_pose_walk`, `_attack`, `_hurt`, `_dead`, `_mix`). `backdrop_lights_default` is the new name of
`backdrop_lights_defaults`, which still works. A mesh style with no palette draws nothing instead of reading through
NULL. Test: `<id>.defaults`.

**Fixed.**
- The world kit: events made between ticks (`walkers3_hurt`, `hazards3_hurt`, `hazards3_ignite`, `hazards3_blast`) are no
  longer cleared by the next tick: they are in the list after it, ahead of the tick's own, so a game that reads the lists
  once after each tick sees every event once. `walkers3_box`, `hazards3_box` and `hazards3_centre` answer an empty box
  at the origin for an index out of range. `nav3d_build` and `nav3d_build_begin` take NULL for the defaults.
  `props3_pose_mix` clamps k to 0..1. `landdraw_project` writes every field when it fails. `radar_begin` and
  `minimap_place` no longer divide by zero.
- The title screen shrinks a `GAME_NAME` too wide for the screen (titles that fit are drawn as before).
- An unloaded atlas clip's cell is empty (no divide by zero); `input_down`, `input_pressed` and `input_autofire` are
  range-checked; cellwall checks the wall number (`cellwall_cell` gives NULL out of range) and never reads past a short
  shape row; `rng_range` has no overflow for any two ints; `run_combo_hit_table` treats a zeroed struct as level 1, as
  `run_combo_hit` does; `sound_for_event` writes silence when it returns false; the stats, scores and achievements
  files' write buffers are sized for their worst case (a stat key longer than `KV_MAX_KEY - 1` characters is now a
  build error; the scores file could fail at 8 KB with every table full).
- A game with one craft (`SHIP_COUNT` 1) no longer makes Clang warn and clang-tidy fail in `core/app.c`.
- The how-to-play accessors are declared in `states/howto.h` (still seen through `states/state.h`); `core/tuning.c` and
  `render/particle.c` name their own paths.

Replay fingerprints of the outside games unchanged.

## 0.28 (2026-11-29): the 3D world kit and Neon Halls, the 3D pieces from a first-person game, the guide in chapters

### The 3D world kit, and Neon Halls
**Must:** nothing. Every game builds and plays as before; the kit is new headers a game may include.

**May**
- `render3d/props3d.h`: ready-made vector shapes for the lit pass, each from a params struct with an engine default
  (`props3_tree_default`...) and the caller's colours, its variation from a seed: trees (broadleaf, pine, palm, dead),
  bush, grass, mushroom, rock, crate, barrel (plain and hazard-striped), wall panel, pillar, arch, door slab
  (`props3_door`, `props3_door_frame`, `props3_door_strip_glow`), keycard, health and ammo boxes, a lamp post that
  returns its `Depth3Light`; rigs: `props3_humanoid` and `props3_quadruped` with poses (`props3_pose_walk`,
  `_attack`, `_hurt`, `_dead`, `props3_pose_mix`); `props3_hurt_paint` for a hit's flash.
- `systems/doors3d.h`: doors as movers that open for a body that may pass, keys by colour (`Keys3`), never closing on
  a body, events (opened, closed, locked-bump, blocked), `doors3_trace` and `doors3_barrier` for the walking map.
- `systems/pickups3d.h`: a pool of pickups (kind, amount, respawn), a collect test against a box with a callback for
  whether a body wants it, events, and the drawing's bob and spin.
- `systems/hazards3d.h`: explosive barrels with health and fuses, blasts with falloff, chain reactions that do not depend
  on the pool's order, damage through a callback, `hazards3_trace_box` and `hazards3_ray`.
- `systems/walker3d.h`: a ground unit (idle, wander, chase, attack, hurt, dead) moved by `pmove3d.h`, finding its way
  on a `nav3d.h` map, numbers per kind in a `Walker3Config`, its own randomness, events (spotted, swing, hit, hurt,
  died).
- A new example game, `halls/` (Neon Halls): a first-person walk through brush rooms and a courtyard built from the
  kit; in the default `NEON_GAMES` and in `tools/check_games.sh`.
- Guide: [docs/guide/3d-world-toolset.md](docs/guide/3d-world-toolset.md); the 3D chapters are linked from the contents.

### The guide in chapters, an API reference, and four gaps closed
**Must:** nothing. A game made on 0.27 builds and plays the same, and its players keep their saves.

**May**
- The guide is in chapters, `docs/guide/` (start, files and the tick, rules and lists, controls and settings, screens
  and HUD, 2D recipes, 3D recipes, testing, engine work, releases); `docs/MAKING_A_GAME.md` is their contents, so links
  to it still work. A first-person quick start, `docs/guide/3d-quick-start.md`.
- An API reference, `docs/reference/`: one page a layer with every public header's job, types and functions, made by
  `tools/api_index.py --write`; the test `kit.api_reference` fails when a header is missing from it.
- `ui/theme.h`: the colours of the screens round the game by role (`UiTheme`: heading, selected, hint...; the defaults
  are the colours they always had), and the optional hook `GAME_UI_THEME(theme)` for a game's own.
- `GAME_CONTROLS_VERSION` (optional, in `game/actions.def`; default 0): saved as `controls_version`; a save made under an
  older version gets every action's new default bindings (`save_controls_upgrade`).
- `SAVE_TEXT_MAX` (`systems/save.h`): how long a save file may grow for the game's lists; the engine's save tests format
  into a buffer that big, so a game with many actions no longer fails them.

**Fixed**
- The save file keeps the craft earned by position (`ship_2_unlocked`, `ship_3_unlocked`...), and still reads the old
  `ship_fast_unlocked` / `ship_heavy_unlocked` as the second and third: a game no longer has to name craft
  `SHIP_FAST` and `SHIP_HEAVY` (a game that does is unchanged).
- A snapshot run or a benchmark never pauses when its window has no focus (`NEON_SCENE=play` with `NEON_SNAP` showed only
  the pause menu): `app_pauses_on_focus_loss`.
- docs/RESTRUCTURE_PLAN.md: a plan (not done) for making the engine optional parts (core, 2D, 3D, a first-person kit).

### A walking map for 3D walkers
**Must:** nothing. A game that does not include it builds and plays the same.

**May**
- `systems/nav3d.h`: the walking map of a 3D world for monsters (moved in from a first-person game, made generic): built from the
  game's answers through callbacks (`Nav3dWorld`: `trace`, `floors`, optional `forbidden`, `region`, `barrier`)
  and its numbers (`Nav3dConfig`, `nav3d_config_default`); `nav3d_build`, or `nav3d_build_begin` and
  `nav3d_build_step` spread over ticks; `nav3d_find`, `nav3d_pos`, `nav3d_nearest`, `nav3d_nearest_reachable`,
  `nav3d_line`; flow fields `nav3d_select`, `nav3d_reach`, `nav3d_budget`, `nav3d_known`, `nav3d_flow`,
  `nav3d_walk`, `nav3d_downhill`; inline `nav3d_link_target` and `nav3d_step_cost` for a game's own search. A
  recipe: docs/guide/3d-walkers-nav.md. A test, `<id>.nav3d`.

### The lit 3D pass and posed shapes (from a first-person game)
**Must:** nothing. All of it is new and optional; a game made on 0.27 builds and plays the same.

**May**
- `render3d/depth3d.h`: a depth-buffered, lit 3D pass of a game's own on the frame's command buffer, drawn into the scene
  as one HDR picture (reversed infinite depth, 4x MSAA, sun, ambient and 16 point lights, fog and height fog, patterns,
  two skies, clouds, sun shadows in two cascades, triplanar detail pictures, screen-door see-through and veils), with a
  collecting mode and pure maths for headless tests. `Depth3Look` (`depth3_look_default`, `depth3_set_look`) makes
  the patterns', sky's and clouds' sizes and colours the game's choice. Shaders `kit_depth3d.*`, `kit_shadow3d.*`.
- `render3d/shape3d.h`: `Frame3` (a posed frame: `frame3_yaw`, `frame3_turn`, `frame3_move`...), `Paint`, and solids
  for the pass: `shape_box`, `shape_box_in`, `shape_taper_in`, `shape_prism_in`, `shape_spike_in`,
  `shape_quad_facing`, `shape_streak`, `shape_veil`. `render/color.h`: `color_mix` (a mix that keeps the opacity).
- `render/texture_array.h`: `texture_array_load` (picture files to one array texture, every mipmap made on the CPU, a
  flat layer where a file is missing, never an error; a caller's prepare function per layer), `texture_array_flat`,
  `texture_array_release`, and the pure helpers.
- `render/renderer.h`: `renderer_gpu`, `renderer_frame_commands`, `renderer_scene_width`, `renderer_is_collecting`, for a
  game's own GPU pass instead of reading `Renderer`'s fields.
- `NEON_KIT_FAST_DEBUG` (on): a Debug build compiles the pass, its shapes and the array loader at -O2.
- A guide, docs/guide/3d-lit-pass.md; a test, `<id>.depth3d`.

**Fixed:** the engine's shaders are copied beside a game by name, not as the whole `<build>/kit/shaders` folder, so an
old file left there (a game's shader compiled there before 0.26) no longer overwrites the game's own. A game's shader
named `kit_...` is refused (those names are the engine's).

### Brush solids, movers and Quake's movement (from a first-person game)
**Must:** nothing. Everything is new and optional; a game made on 0.27 builds and plays the same.

**May**
- `physics/brush3d.h`: convex solids of planes (`Brush3`, `Plane3`): `brush3_box`, `brush3_cut`, `brush3_prism`, `brush3_face`,
  `brush3_contains`, `brush3_polygon_area`, and Quake-style box traces (`Trace3`, `brush3_trace_begin` / `_clip` / `_finish`,
  `brush3_trace_may_touch`).
- `physics/mover3d.h`: brushes moved by an offset (doors, lifts), traced by shifting the move back, with a hit number of
  their own: `Mover3`, `mover3_init`, `mover3_clip`, `mover3_contains`, `mover3_trace`, `mover3_point_solid`,
  `mover3_index`, `mover3_slide_offset`. No door rules: who opens what stays the game's.
- `physics/brushgrid3d.h`: a grid so a trace tests only the brushes near its move, with the same results as testing all
  (`BrushGrid3`, `brushgrid3_build`, `brushgrid3_gather`, `brushgrid3_trace`, `BrushSet3`, `brushset3_near`, `brushset3_next`).
- `physics/pmove3d.h`: Quake's player movement for a box through a TRACE CALLBACK (`PmoveWorld`), its numbers in a
  `PmoveTuning` (`pmove3_default_tuning`): `PmoveBody`, `PmoveCmd`, `pmove3_spawn`, `pmove3_tick`, `pmove3_fly`,
  `pmove3_half`, `pmove3_centre`, `pmove3_box_fits`, `pmove3_ground_speed`.
- A recipe: `docs/guide/3d-solids-and-movement.md`. A test: `<id>.brush3d`. A first-person game is the worked example: it moved
  onto these with every tick of its bot's play, the player's and every monster's, the same to the bit.

## 0.27 (2026-11-29): the input between ticks, for drawing
**Must:** nothing. A game without the hook builds and plays the same.

**May**
- The hook `GAME_FRAME_INPUT(world, input)` (`game/game_info.h`): called every drawn frame of play before `world_draw`
  with the App's `Input`, so a first-person view can turn with the mouse's motion since the last tick
  (`mouse_dx_pending` / `mouse_dy_pending`) instead of lagging a tick behind it. A recipe, "Mouse-look between
  ticks" (docs/MAKING_A_GAME.md); a first-person game is the worked example.

## 0.26 (2026-11-29): a game's own GPU work
**Must:** nothing. Both are optional; a game made on 0.25 builds and plays the same.

**May**
- `NEON_GAME_SHADERS` in `game.cmake`: the game's own GLSL shaders, compiled to SPIR-V into its `shaders/` folder beside
  the engine's (so `shader_load` finds them, and a release takes them); a name of an engine shader is refused.
- The hook `GAME_GPU_SHUTDOWN(gpu)` (`game/game_info.h`): the game releases GPU objects of its own at shutdown, after
  `SDL_WaitForGPUIdle` and before the renderer and the device go (`core/app.c`).
- A recipe, "A GPU pass of your own" (docs/MAKING_A_GAME.md): a game's own render pass on the frame's command buffer, drawn
  into the scene as one picture. A first-person game's depth-buffered 3D pass is the worked example.
- `tools/check_games.sh` builds and tests that outside game too.

## 0.25.1 (2026-11-29): two fixes found by the release build
**Must:** nothing. A game made on 0.25 builds and plays the same.

**Fixed**
- `inventory_clear` sets every field again, as before 0.23. Since 0.23 it left `capacity` and `keep_in_hand` as they
  were, so clearing an `Inventory` just declared on the stack read whatever its memory held: an optimised build of
  GCC 11 then kept an item "in hand" after a removal (`<id>.physics` failed on the release build). A game with a
  capacity or a hand rule sets them with `inventory_setup`, after any clear.
- `tools/capture_media.py --dry-run` no longer asks for `ffmpeg`, which a dry run never starts (`kit.capture_media`
  failed where `ffmpeg` is not installed, as on the release build).

## 0.25 (2026-11-29): the 3D world pieces
**Fixed:** the launch screen's craft panel sits right of the middle, and a long line (the craft's numbers, its
description) ran off the screen's right edge at 1080p: each line is now drawn smaller when it would not fit
(`states/launch.c`, `fit_size`).

**Must:** nothing. Everything below is new and optional; a game made on 0.24 builds and plays the same. The orbit example
draws its radar, its lock sight and its fog through the new calls, vertex for vertex as before.

**May**
- `physics/heightmap.h`: a wrapping height map (`HeightMap`, up to 256 x 256 corners, a size in use; `HeightMapShape` for the
  numbers): `heightmap_generate` (fractal value noise stretched and shaped, a sea level, a flat home pad and outposts on dry
  land, far apart), `heightmap_corner`, `heightmap_height_at`, `heightmap_tile_is_sea`, `heightmap_pad_at`,
  `heightmap_near_pad`, `heightmap_world_size`, `heightmap_wrap`, `heightmap_delta`. An outside game's land generator: the
  same heights and pads, to the bit, for its numbers (`<id>.world3d` compares every corner for three seeds and its five worlds).
- `physics/scatter.h`: `scatter_plant` (props over a height map by a density noise, off the sea, steep ground, pads and a
  game's `avoid` callback, one per tile, into a caller-owned `ScatterSpot` array; an outside game's trees to the bit),
  `scatter_woods`, and `ScatterGrid` (`scatter_grid_build`, `scatter_grid_hit`: upright-cylinder hits round the wrapping
  world from the few buckets round a point, the same answer as `scatter_hit_scan` of every spot).
- `render3d/landdraw.h`: `landdraw_queue` (the visible tiles of a height map into a `Painter3`), `landdraw_tile` with a
  `LandTileStyle` callback filling a `LandTileLook`, `landdraw_project`, `landdraw_tile_look`, `landdraw_slope_light`,
  `landdraw_reach`, `landdraw_pack` / `unpack`, and on the ground `landdraw_ground_point`, `landdraw_ground_quad` (a
  shadow) and `landdraw_ground_marker` (an aim marker).
- `render3d/fog3d.h`: `fog3_linear(depth, start, end, floor)` (the orbit example's) and `fog3_linear_reach(depth, reach,
  start_share, end_share)` (an outside game's).
- `ui/blip.h` (`HudBlip`), `ui/minimap.h` (`minimap_place`, `_back`, `_cells` with a `MinimapCell` query, `_world`,
  `_corner`, `_blips`, `_frame`), `ui/radar.h` (`RadarStyle`, `radar_begin`, `radar_point`, `radar_segment`, `radar_blips`,
  `radar_marker`), `ui/reticle.h` (`ReticleStyle`, `reticle_progress`, `reticle_lead_point`, `reticle_brackets`,
  `reticle_lead`).

## 0.24 (2026-11-29): pieces that grew in one game
**Must:** nothing. A game made on 0.23 builds and plays the same: the new pieces are new files and new functions beside
the old ones, and nothing a game supplies or calls has changed (the outside games' replay fingerprints and
tests are as they were).

**May:** pieces that grew in one game, now the engine's, each tested in the new kit test `<id>.parts`
(`tests/test_parts.c`); docs/MAKING_A_GAME.md has a recipe for each.
- `physics/cellwall.h`: walls made of cells with hit points (a game's cover): built from rows of text, chipped by
  `cellwall_hit_box`, erased by `cellwall_erase_box` and `cellwall_erase_circle`, `cellwall_top_at`,
  `cellwall_covers_x`, growing back (`regen_time`), sliding (`cellwall_shift`). Cells are visited in a fixed order.
- `physics/shots2d.h`: a fixed pool of 2D shots (first free slot; `kind`, `user`, `last_hit`, `flags` for the game),
  drawn as a streak, a hot streak or a colour-aid arrow (a game's bullets).
- `physics/aim2d.h`: `aim2_x_at_y` and `aim2_arrival`, where and when a straight 2D flight reaches a height.
- `core/math.h`: `vec2_turn_towards`, a homing turn of at most an angle. `render3d/math3d.h`: `vec3_turn_towards`,
  `vec3_steer_keep_speed`, `vec3_steer_set_speed` (the orbit example's seekers and raiders, an outside game's seekers),
  each exactly the formula it replaces.
- `render/starfield.h`: a layered starfield (twinkle, warp streaks, shooting stars, comets, dust) with a
  `StarfieldStyle` and a `StarfieldView` the game owns.
- `render3d/sky3d.h`: hashed stars round a rolling 3D camera and dust in boxes round the eye (`sky3_sphere_point`).
- `render3d/chase3d.h`: a chase camera for a craft with a full orientation (`Chase3`, eased or rigid, blended between
  ticks).
- `render/atlas_clip.h`: a video clip from one atlas of frames (a game's video loops): `atlas_clip_parse / _load`,
  `atlas_clip_frame_at`, half-texel cells, a crossfade.
- `systems/lineparse.h`: the pieces of a text-file reader (a game's wave file): lines without `#` comments, words,
  comma items, whole and decimal numbers, keywords, the first mistake as "line N: ...".

**Changed in the example games:** `orbit/` draws its stars and dust with `render3d/sky3d.h`, follows the fighter with
`render3d/chase3d.h` (its World's camera is one `Chase3 cam` instead of four fields) and turns its seekers and raiders
with `render3d/math3d.h`'s steering: it plays exactly as before.

## 0.23 (2026-11-29): shared helpers
**Must:** nothing. A game made on 0.22 builds and plays the same: the example games' tests and the outside games'
replay fingerprints and tests are as they were. `Inventory` has two more fields (`capacity`,
`keep_in_hand`); a zeroed or cleared one behaves as before.

**Changed (no difference in what is drawn or played):** `parallax_hash01` is `core/hash.h`'s `hash_01` under its old name;
the engine's smoothsteps (title, ground ramps, parallax) call `smoothstepf`; the example games' menu backdrops are
`render/backdrop_lights.h` with their own style, and their HUDs use `hud_size`, `hud_bar` and `neon_ring_plain`. Every
moved sum is the original's, operation for operation: `tests/test_helpers.c` (`<id>.helpers`) checks most of them bit for
bit against a copy of the game code they came from.

**May**
- `core/hash.h`: `hash_01(a, b)` (the engine's and the example games' hash), `hash_mix_u32` / `hash_mix01` (a
  game's), `hash_lattice01(seed, salt, i, j)` (another game's).
- `core/noise.h`: value noise on a power-of-two grid that wraps: `noise_wrap_octave`, `noise_wrap`, `noise_wrap_fractal`,
  `noise_power_of_two_below` (a game's land noise, any grid size).
- `core/math.h`: `smoothstepf`, `approachf`, `ease_share(rate, dt)` (1 - e^(-rate dt)).
- `physics/wrap.h`: a world that wraps round: `wrap_floor`, `wrap_once`, `wrap_delta_round`, `wrap_delta_fmod` (right
  only above -1.5 widths), `wrap_near_round`, `wrap_shift_round`, `wrap_share`, `wrap_int_pow2`,
  `wrap_int_delta_pow2`, and the Vec3 forms `wrap_near_round_xz`, `wrap_shift_round_xz`.
- `render/neon.h`: `neon_ring`, `neon_ring_plain`, `neon_ngon`, `neon_arc` (a timer ring from the top), `neon_dome`.
  `render/color.h`: `color_lerp`.
- `ui/hud.h`: `hud_size(r, size, large_scale)`, `hud_size_scale`, `hud_grow`, and `hud_bar` with `HudBarStyle`.
- `ui/inventory.h`: `inventory_setup(inv, capacity, keep_in_hand)`, `inventory_set_capacity`, `inventory_capacity`,
  `inventory_cycle`, `inventory_selected_item`, `inventory_remove_selected`.
- `render/backdrop_lights.h`: the menus' drifting lights from a `BackdropLights` style: `backdrop_lights_draw`, or its
  parts `backdrop_lights_motes`, `_spores`, `_fireflies` with `backdrop_lights_time`; `backdrop_lights_defaults`.
- A game test must not be named `helpers` (the engine's new test, run for every game).

## 0.22 (2026-11-29): one README standard, one media tool
**Must:** nothing. A game made on 0.21 builds and plays the same; nothing it supplies or calls changed.

**May**
- **`docs/README_STANDARD.md`:** the layout every game's README follows (the sections in order, one hero clip, stills
  in tables with captions, controls and pitch copied from `ABOUT.md`, What's new from the game's changelog) and the
  engine README's variant. Recipe: MAKING_A_GAME.md, section 12.
- **`tools/capture_media.py`:** one media tool for every game, in place of each game's own `capture_media.sh`. A game
  lists its shots in `docs/media/shots.cfg` (stills, clips, side-by-side pairs, joined clips, each with its `NEON_`
  variables and save lines); the tool runs the game once per shot on a throwaway profile, several at once, and writes
  `docs/media/<game>-<shot>.jpg` (1280 wide) and `.webp` (800 wide, 30 fps; or MP4), checking each file. Stills are
  taken in game time now, so they are the same on every run. `tools/capture_media.py --check` reads a shots file
  without a game or a display; a game with `docs/media/shots.cfg` gets the test `<id>.shots`.
- **`-DNEON_MEDIA=ON`** (CMake, off by default): a Release build keeps the Debug scenes (`NEON_SCENE` and the rest,
  the game's `GAME_DEV_SCENE` hook) and the snapshot recorder, to record media at full speed without the sanitizers.
  `tools/release/package.sh` always builds with it off. In code, `NEON_DEV_SCENES` (`core/app.h`) marks what a
  Debug or media build compiles in.

**Changed:** `tools/capture_media.sh` (it named one game's files and scenes) is gone. The example games' shots are
`docs/media/shots-<game>.cfg`. New test: `kit.capture_media` (`tests/check_capture_media.py`), which also runs in a game's
build of the engine.

## 0.21 (2026-11-29): the run's rules and screen shake
**Must:** nothing. A game made on 0.24 builds and plays the same; the example games moved to the pieces below and play
exactly as before (`<id>.run` replays a long script through a copy of the old code and through the new and compares every
value, floats bit for bit, and every event).

**May**
- **`systems/run.h`: the run's rules** that every game repeated in its `world.c`: `run_points` (points times the
  difficulty's multiplier, rounded half up), `run_lives_due` and `run_life_won` (an extra life every N points, up to a
  most), `RunCombo` with `run_combo_reset`, `run_combo_hit` (one more per quick hit), `run_combo_hit_table` (a level
  from a table of hit counts), `run_combo_tick` and `run_combo_break`, and `run_speed_percent` and `run_cheat_switch`.
  Nothing there emits an event: each call returns what changed, and the game emits its own, with its own snapshot.
- **`render/shake.h`: screen shake.** A `Shake` (trauma, and two style fields: `wobble`, `SHAKE_WOBBLE_SINE` or
  `SHAKE_WOBBLE_LAYERED`, and `floor_zero`) with `shake_add` (the cap passed in), `shake_decay`, `shake_amount` and
  `shake_offset` (for `camera_begin` or `renderer_set_offset`); `render3d/shake3d.h`: `shake_offset3`, the same as a
  move of a 3D eye.
- **`input_autofire`** (`input/input.h`): holds an action for the player, pressed on the tick it goes down or on every tick.
- A new engine test, `<id>.run`, built for every game: a game must not name a test of its own `run`.

## 0.20.4 (2026-11-29): kit.release_files on CMake 3.x
**Must:** nothing.

**Fixed:** the `kit.release_files` test failed on CMake 3.x (the GitHub build has 3.31), so every release build there
stopped at its tests: `release_files.cmake` used `if(IN_LIST)`, which a CMake 3.x script run allows only with a policy
the test did not set. It uses `list(FIND)` now, and the test sets the build's policies. Checked with CMake 3.31.6.

## 0.20.3 (2026-11-29): release files keep their paths
**Must:** nothing. A game made on 0.20.2 builds and plays the same, and a release file listed by its bare name
(`LICENSE`) lands at the top as before.

**Changed:** each entry of `NEON_GAME_RELEASE_FILES` keeps its path from the game's folder: `assets/LICENSE` lands at
`<release>/assets/LICENSE` (it used to land at the top as `LICENSE`, over the game's own). An entry may be a folder
(`assets/licenses`). An entry outside the game's folder, missing, or in the place of the release's own parts
(`README.md`, `VERSION`, `game/`, `lib/`, `licenses/`, the launcher) stops the configure with a message. The rule is
`tools/release/release_files.cmake`, tested by `kit.release_files`.

**May:** a game that installed its art's licences with rules of its own can list them in
`NEON_GAME_RELEASE_FILES` instead.

## 0.20.2 (2026-11-29): a steadier release try
**Must:** nothing. A game made on 0.20.1 builds and plays the same.

**Fixed:** `tools/release/smoke.sh` starts Xvfb itself instead of through `xvfb-run`, whose own clean-up could fail
after the game had quit and replace the game's exit code with its own, failing a release that was right.

## 0.20.1 (2026-11-29): what a release tells the player
**Must:** nothing. A game made on 0.20 builds and plays the same.

**May**
- **`ABOUT.md`** beside a game's `game.cmake`: a paragraph about the game and its controls. A release's README (now
  `README.md`, from `tools/release/README.md`) starts with it, then says how to unpack and run the game, what the
  computer needs and what to install on each main distribution and version (Ubuntu, Mint, Debian, Fedora, Arch,
  openSUSE), what to do when it does not start, and where it keeps its files. `package.sh` also writes it beside the
  tarball as `<folder>.md`, and the GitHub workflow makes it the Release's notes.
- A tag with a suffix (`v1.0.0-alpha`, `v1.0.0-rc1`) is published as a pre-release. The example games here are
  published as one Release with four tarballs.

## 0.20 (2026-11-29): Linux releases
**Must:** nothing. A game made on 0.19.1 builds and plays the same: the example games' tests and the outside games'
replay fingerprints and tests are as they were.

**Changed:** a failed start exits with a code for its reason (10 to 16, `core/startup.h`) instead of 1, and says what
failed and what to try on stderr and in a message box. The program reads its command line: `--version`, `--check [N]`
(start, draw N frames, quit: exit code 0 means the computer runs it; unattended, like a snapshot run) and `--help`;
any other argument is refused with exit code 2. The shaders are compiled with `glslangValidator` where there is no
`glslc`.

**May**
- **A Linux release of the game:** `tools/release/package.sh <game folder>` makes the tarball (the program, its files,
  SDL 3, the licences, a launcher that checks the computer and explains a failure, a README); `smoke.sh` tries it.
  `.github/workflows/linux-release.yml` builds it on GitHub (Ubuntu 22.04: glibc 2.35 or newer), tries it on five
  distributions and attaches it to a tag's Release; a game calls it with a few lines (docs/MAKING_A_GAME.md, section 11).
- `NEON_GAME_VERSION` (the version `--version` prints and the release is named with; by default the top-level project's)
  and `NEON_GAME_RELEASE_FILES` (the game's files at the top of the release) in `game.cmake`.
- `cmake --install <build> --component <id> --prefix <folder>`: the game's program and files in `<folder>/game/`.

## 0.19.1 (2026-11-29): a mesh with no points, a wider gate
**Must:** nothing. A game made on 0.19 builds on 0.19.1 unchanged, and plays the same: the three example games' tests
and the outside games' replay fingerprints and tests are as they were.

**Fixed:** `mesh3_draw`, `mesh3_draw_oriented` and `mesh3_draw_oriented_roll` (`render3d/`) read the depth of a
mesh's first point to set the line width even when the mesh had no points, an uninitialised read. A mesh with no points
now draws nothing and reads nothing (`test_mesh_empty`).

**May**
- `tools/check_games.sh <build> [<before>]`: the example games and the games beside this folder that build on the engine,
  configured, built and tested in one build folder, with their replay fingerprints written and, given an earlier run,
  compared.
- The `tidy` target also analyses `src/render3d/`, and the headers of `render3d/` and `physics/`.

## 0.19 (2026-11-29): a bigger spreading grid
**Must:** nothing. A game made on 0.18 builds on 0.19 unchanged. A grid uses only its `w` x `h` cells, so a game's spread behaves as before.

**May:** `physics/spread.h`'s grid can be up to 256 x 256 cells (`SPREAD_MAX_W`, `SPREAD_MAX_H`; it was 128 x
128), for a game's lands of 256 x 256 tiles. A `Spread` is now about 128 KB: keep it in static memory, as
before.

## 0.18 (2026-11-29): marked high scores
**Must:** nothing. A game made on 0.17 builds on 0.18 unchanged, and its scores.cfg is read as before (an entry with no
mark has mark 0). Grown in a game built on the engine.

**May**
- **A mark on a high-score entry** (`systems/scores.h`): `ScoreEntry.mark` (0..99, 0: none) is stored with each entry,
  as the fifth number of its line in scores.cfg. A game sets it by naming `GAME_SCORE_MARK(world)` in
  `game/game_info.h` (called when a run enters a table), and the high-score screen prints the game's word for it,
  smaller and dimmer, after the craft's name: `GAME_SCORE_MARK_WORD(mark)` returns the word, or NULL for none. One
  table can then hold runs played in different ways and still tell them apart (for example ASSISTED, STEADY).

## 0.17 (2026-11-29): a campaign mode, records, the modes a game offers
**Must:** nothing. A game made on 0.16 builds on 0.17 unchanged: the three example games and the outside
games (the same replay fingerprints) do. A game whose `game/modes.def` has its three lines offers
exactly the three modes it did. Grown for a game's campaign.

**May**
- **A fourth mode, `MODE_CAMPAIGN`** (`core/game_mode.h`): a chain of missions the game makes by hand. It is offered
  only by a game whose `game/modes.def` has a `GAME_MODE(CAMPAIGN, "...", "...")` line; what a mission is, how one is
  chosen and what is kept of it are the game's (its `world.c`). The engine gives it what every mode has: a choice on
  the launch screen, its own high-score tables per difficulty (`campaign_<difficulty>_<n>` in the score file), the
  `mode = campaign` filter for achievements and `NEON_MODE=campaign` for snapshot runs.
- **The modes a game offers:** `game_mode_offered(mode)` is true for a mode the game's list names (`MODE_CLASSIC`
  always); `game_mode_step(mode, delta)` gives the next offered one, wrapping round. The launch and high-score screens
  step with it, so a mode a game leaves out is never shown; a saved mode the game no longer offers starts Classic.
  `game_mode_name` gives the engine's own word for a mode the list leaves out, never NULL.
- **Records** (`systems/stats.h`): a game stat labelled `""` in `game/stats.def` is kept and saved in `stats.cfg`
  like the others but left off the stats screen (`stats_shown`): a game's own memory of what the player has done
  (a campaign's best score for each mission), counted from events, so a cheated run counts nothing.
- **`GAME_READ_STATS(world, stats)`** (`game/game_info.h`): an optional hook the engine calls after `world_start`
  at the start of every played game (never the demo), with the player's stats read-only, for rules that depend on what
  was done before (which missions are open). The rules stay a function of the World and the input: the hook puts what
  they need into the World.

## 0.16 (2026-11-29): drawing through a camera that rolls, and a 3D example game
**Must:** nothing. A game made on 0.15 builds on 0.16 unchanged: the example games and the outside games
(the same replay fingerprints) do.

**May**
- **Clipping through a camera that rolls** (`render3d/clip3d.h`): `view3r_clip_segment`, `view3r_clip_triangle`,
  `view3r_line` and `view3r_triangle` are the `view3_` forms for a `View3R` (`render3d/orient3d.h`). Points are
  described from the rolled camera, so the near plane is still "ahead == near"; a point on it goes on the screen with
  `view3_project_camera(&view.base, ...)`. A game whose camera banks with its craft can now fly into big things (a
  station, a tunnel) and keep the part of each wall in front of the camera.
- **3D particles through a camera that rolls** (`render3d/particle3d.h`): `particle3_draw_roll`. Before, a rolled
  game had to draw its particles through the un-rolled `base`, where they land in the wrong place; add them to the
  painter with `&view.base` as before (its depths are exact).

**A new example game, `orbit/` (Neon Orbit, a working name)**, the engine's 3D example and the first in this
repository: a fighter that flies every way (yaw, pitch and roll, mouse-look) round a ring station in orbit round a gas
giant. It uses the rolling camera and the two additions above, oriented meshes with back-face culling, quaternions
(the fighter and tumbling rocks), 3D collisions (sliding along the station, swept shots, pushing rocks apart), aim3d
(raiders lead their shots; the target lock and its lead ring), the weapon rack, a spreading swarm on the ring's hull
(`physics/spread.h` on a torus: both edges wrap), the inventory (power cells carried to the dock), speech (the
station's radio), HUD anchors, the mouse wheel, analog triggers (thrust and brake), its own actions and settings,
`parallax_hash01` (stars and dust stored nowhere), and the menus' backdrop drawn in 3D. `cmake` builds it by default
(`NEON_GAMES` is now `sample;arena;rooms;orbit`).

## 0.15 (2026-11-28): scenery for side-view worlds
**Must:** nothing. A game made on 0.14 builds on 0.15 unchanged: the three example games and the outside
games (the same replay fingerprints) do.

**May**
- **Parallax ridges** (`render/parallax.h`): a `ParallaxRidge` is a line of far hills or peaks across the screen,
  filled below, that follows a share of the camera's movement (`factor`: 0 stands still, 1 moves with the world). Its
  shape is a pure function of its seed and the camera's place (value noise in octaves; `jagged` turns rounded hills
  into peaks), so nothing is stored and it never shimmers. `parallax_ridge_draw(r, &ridge, camera_x)`, in screen
  coordinates, the farthest layer first; `parallax_ridge_at` gives the crest's height at a place.
- **`parallax_hash01(a, b)`:** the repeatable "random" number behind them, for scattering looks-only things over a
  world by slot number (trees, grass, rocks) without storing any.

**The arena example** shows both, with vectors only: a sky in two blended bands, a ringed planet, three ridges,
three kinds of tree (pine, broad, bare), bushes, rocks, grass that leans in the wind, and layers under the land
(`arena/game/scenery.c`). Its figure is an armoured trooper with two-bone limbs that bend at the knee and the elbow
(`figure_draw`, which replaces `stickman_draw`; the muzzle is where it was, so the rules are unchanged). Its view is
zoomed in (`camera_zoom = 1.3`), and its demo bot walks towards an enemy that is still far off.

## 0.14 (2026-11-28): the mouse wheel, aiming a falling shot, a weapon rack, a faster tidy
**Must:** nothing. A game made on 0.13 builds on 0.14 unchanged: the three example games and the outside
games (the same replay fingerprints) do. Grown in a game, which had them game-side.

**May**
- **The mouse wheel** (`input/input.h`): `INPUT_MOUSE_WHEEL_UP` and `INPUT_MOUSE_WHEEL_DOWN` are two more mouse
  bindings (after the buttons; `INPUT_MOUSE_BINDINGS` counts them all). A notch presses the action bound to it for
  one tick, as a click would; it is never held. They go in `game/actions.def`'s mouse column, are rebound on the
  controls screen (turn the wheel when it asks), saved as `mouse_<name>` and shown as WHEEL UP / WHEEL DOWN.
  `Input.wheel` is the notches turned since the last tick (up positive, "natural" scrolling undone).
- **Aiming a falling shot** (`physics/aim3d.h`): `aim3_solution` gives the direction to fire a shot that falls
  (`Aim3Shot`: speed, gravity, life) and carries the shooter's velocity, so that it meets a moving target.
  `Aim3Lock` picks the candidate nearest the guns' line within a cone and a range, locks it after a time held, and
  solves for it each tick (`aim3_lock_update`); `aim3_fire_direction` turns a shot onto the solution by at most a
  given angle (none: the sight only).
- **A weapon rack** (`systems/rack.h`): up to `RACK_MAX` slots with rounds, a capacity, a level and an unlimited
  flag; one in hand; `rack_cycle` skips slots that cannot be used; `rack_spend` gives way to a fallback slot when
  the one in hand runs out. The bookkeeping only: what each weapon does is the game's.
- **A faster tidy:** the `tidy` target runs `NEON_TIDY_JOBS` clang-tidy processes side by side (default: the
  machine's threads less two), and still fails on any warning.

## 0.13 (2026-11-28): first person, any orientation, 3D collisions, drawing tests
**Must:** nothing. A game made on 0.12 builds on 0.13 unchanged: the three example games and the outside
games (the same replay fingerprints) do. Everything below is new files and new functions beside the
old ones; `View3`, `view3_project`, `mesh3_draw` and `Mesh3Style` are as they were.

**May**
- **Near-plane clipping** (`render3d/clip3d.h`). A line, triangle or mesh that reaches past the camera no longer has
  to be dropped whole. `view3_clip_segment` (and `view3_clip_segment_world`) shorten a segment to end on the near
  plane. `view3_clip_triangle` cuts a triangle to 0, 3 or 4 corners, blending texture coordinates along the cut.
  `view3_line`, `view3_triangle` and `view3_textured_triangle` clip, project and draw in one call and return whether
  anything was drawn. `mesh3_draw_clipped` takes the parameters of `mesh3_draw`, draws the identical picture when the
  mesh is wholly in front, and draws the part in front where `mesh3_draw` draws nothing.
- **Turn things any way round** (`render3d/orient3d.h`, `render3d/mesh3d_oriented.h`). An orientation is a `Quat`
  (kept in the game's state: combined with `quat_mul`, kept at length 1 with `quat_normalise`, blended with
  `quat_slerp` or `quat_nlerp`) or a `Basis3` (its right, up and forward in the world, for drawing: `quat_to_basis`,
  `basis3_from_yaw_pitch_roll`, `basis3_orthonormalise`). Yaw and pitch mean what `view3_init`'s do (yaw 0 north, a
  quarter turn east, pitch positive looking down); roll is positive banking right. `View3R` is a camera that can roll
  (`view3r_init` from an eye and a basis, `view3r_init_angles`, `view3r_from_view3`, then `view3r_project`,
  `view3r_from_camera`, `view3r_depth`, `view3r_sphere_visible`); with roll 0 it sees what a `View3` sees, and its
  `base` can be passed wherever a `View3` is wanted (depths are exact). `mesh3_draw_oriented` (through a `View3`) and
  `mesh3_draw_oriented_roll` (through a `View3R`) draw a `Mesh3` turned by a basis, with a `Mesh3OrientedStyle` that
  wraps `Mesh3Style` and adds `cull_back` (faces turned away from the camera are left out: closed shapes whose faces
  are all clockwise seen from outside) and `light_one_side`.
- **Collide in 3D** (`physics/collide3d.h`): pure functions on `Vec3` and small value types (`Sphere3`, `Aabb3`,
  `Ray3`, `Capsule3`, `Cylinder3`, and a `Hit3` result with time, point and normal). Overlap tests (point, ball, box,
  capsule, upright cylinder), closest points (segment, box, cylinder), rays (ball, box by the slab method, capsule,
  triangle one- or two-sided, level ground `y = h`), a ball swept over one tick against a ball, a box or a capsule
  (time of first contact 0..1 and the contact normal), and push-out of a ball sunk into a ball, a box or a cylinder,
  with `collide3_slide` for sliding along walls. Touching counts, a start already inside is a hit at time 0,
  degenerate input (zero-length rays and segments, parallel rays, triangles with no area) has a documented answer, and
  nothing divides by zero or returns NaN.
- **A renderer for tests** (`render/renderer.h`). `renderer_begin_collect(&r, buffer, capacity)` prepares a Renderer
  with no window and no GPU that writes its vertices and draw runs into an array of the caller's (borrowed; nothing to
  release), so a game's test can call its own drawing code and check the result. `renderer_collected` returns the
  vertices; `renderer_vertex_bounds`, `renderer_run_first`, `renderer_run_vertices` and `renderer_run_uses` answer
  where, how many and with which texture; `renderer_test_texture` makes a Texture that counts as loaded without a
  GPU. `renderer_begin_frame`, `renderer_end_frame` and `renderer_shutdown` are safe on such a renderer, and
  `renderer_stats` counts what did not fit the array in `dropped`. A normal renderer is unchanged (two fields at the
  end of `Renderer`, zero by default); a test that zeroed a Renderer and set `vertices` by hand keeps working.

## 0.12 (2026-11-28): a benchmark, craft opened by achievements, and what the second port needed
**Must:** nothing. A game made on 0.11.1 builds on 0.12 unchanged: the three example games and the outside games (the same replay
fingerprint) do. The second of the two games the engine grew from now
builds on it from its own repository with its rules unchanged (the same replay fingerprint); everything below is
what it needed that another game could use too.

**May**
- **A benchmark** (`core/bench.h`): start any build with `NEON_BENCH=1` and the game measures itself (fullscreen,
  vsync off, a list of scenes, each warmed up and then timed) and logs, per scene, the frame time (average,
  percentiles, worst), the cost of update, draw and submit, and the peak vertices and draw runs.
  `NEON_BENCH_SECONDS=n` measures each scene for n seconds; `NEON_BENCH_WINDOW=1` stays in a window. It is
  unattended like a snapshot run: no input read, no player file written. A game with no list of its own gets the
  title, its demo, and the demo with glow off, CRT on, vector graphics and RENDER 1080P. Its own scenes are two
  hooks in `game/game_info.h`: `GAME_BENCH_SCENES` (a function returning its table of `BenchScene`: a name, a
  mode, a difficulty, a wave to skip to, picture options) and `GAME_BENCH_FRAME(world, scene, seconds)`, called
  once a frame for whatever keeps a scene heavy.
- **Craft opened by achievements:** `GAME_SHIP_ACHIEVEMENT(ship)` (a hook) names the achievement that opens a
  craft, or NULL; the craft is then earned as soon as that achievement is unlocked, besides the event way
  (`ship_unlocked_by`). `achievements_is_unlocked(a, id)` asks by name.
- **Helpers shared by a game's tests:** `NEON_GAME_TEST_SOURCES` in `game.cmake` lists files of the game's own
  that are linked into every one of its tests.
- **A tuning list in parts:** `game/tuning_list.h` may hold `#include "game/tuning_list_<part>.h"` lines; the
  bake reads the parts in place and the build watches `game/tuning_list*.h`. For a game whose list would pass the
  800-line limit.
- **A snapshot run's picture options** (Debug builds, with `NEON_SNAP`): `NEON_VECTORS=1`, `NEON_CRT=1` and
  `NEON_COLOUR_AID=1` show the scene with GRAPHICS = VECTOR, the CRT filter and the colour aid, whatever the saved
  settings say. Nothing is saved.
- `demo_label_y` may be anywhere on the screen (its range was the top 400 units).

**Fixed**
- The engine's own tests named two numbers every game had to have (`wave_intro_time`, `grid_line_width`) and
  expected the engine's shot sound from every game: they now take the first numbers of the list, whatever they are
  called, and leave the shot's sound to a game that picks its sounds itself (`GAME_SOUND_FOR_EVENT`).

## 0.11.2 (2026-11-28): limits that say so
**Must:** nothing.

**May:** `renderer_stats(r)` (`render/renderer.h`): the vertices and draw runs in the frame's batch so far, and how
many vertices were refused because it was full. A 3D scene of many outlined tiles can fill the 65536 vertices; what
is lost is what was drawn last, the nearest things, so a game can watch `dropped` in a Debug build.

**Fixed**
- The save file's text was built in 4096 bytes, enough for about 27 actions: a game whose `game/actions.def` listed
  more could not save its settings. The room is now worked out from the game's action and settings lists.
- `angle_delta` (`render3d/math3d.h`) never returned for a difference that was infinite or too large for a float
  to take a turn off: it gives 0 for those. Every other result is unchanged, bit for bit.
- `painter3_add` refuses a depth that is not a number (counted in `dropped`): a NaN in the list made the order of
  the whole sort undefined.

## 0.11.1 (2026-11-28): crowded menus
**Must:** nothing.

**May:** `Menu.text_size` (smaller words for close rows), `Menu.gap_after` / `Menu.gap` (a space after one row) and
`menu_row_y` (where a row is drawn).

**Fixed:** with many actions the controls screen's column headings ran into the DEVICE row and RESET DEFAULTS into
BACK: the words now shrink with the rows and the headings have their own space. The settings screen's words shrink
with its rows too.

## 0.11 (2026-11-28): a game's own settings, analog triggers, 3D particles, spreading grids
**Must:** nothing. A game made on 0.10 builds on 0.11 unchanged (the three example games and an outside game do).

**May**
- **A game's own settings** in `game/settings.def` (systems/save.h has the format):
  `GAME_SETTING(ID, "save_name", "WORDS", count, default, "VALUE0|VALUE1|...")`, at most `SAVE_GAME_SETTINGS_MAX`
  (8). The settings screen shows them after RENDER, in the game's words or as a bar (`""`), with rows that tighten to
  fit; the save file keeps them as `game_<save_name>`; `Settings.game[GAME_SETTING_ID]` holds them, and the hook
  `GAME_APPLY_SETTINGS(world, values)` (game/game_info.h) receives them after every change and every start of a game.
  `save_game_settings`, `save_game_setting_name / label / count / default / word`. `NEON_SCENE=settings` opens
  the screen in a Debug build.
- **Analog triggers:** `input_amount(input, action)`, how far an action is pulled, 0..1. An action bound to a trigger
  gives the trigger's pull (even below the half way that makes it "down"); keys, buttons and the mouse give 1, and so
  does an action a bot or a test sets down by hand. (`Input.amount`.)
- **`render3d/particle3d.h`:** sparks, glows and smoke at points of a 3D world, in a caller-owned fixed pool with its
  own randomness, gravity, drag and an optional ground; drawn with shapes only (they share an atlas run), sorted with
  the scene through a Painter3 (`particles3_add_to_painter`, `particle3_draw`) or drawn over it. Ready-made:
  `particles3_explosion`, `particles3_exhaust`, `particles3_motes`.
- **`physics/spread.h`:** something spreading over a grid (a blight, fire, flood water): cells clear or taken,
  blocked cells, a seeded two-pass step, ages, clearing an area, wrapping or not. Moved from a game built on the engine.

## 0.10 (2026-11-28): the game decides its controls
**Must:** nothing. A game made on 0.9 builds on 0.10 unchanged: without a list of its own it gets the engine's default
list, the same actions, keys, pad buttons, words and save names as before (`GAME_NO_JUMP` included). The three example
games and an outside game pass unchanged, and its replay fingerprint is the same.

**May**
- **A game lists its own actions and axes** in `game/actions.def` (input/input.h has the format):
  `GAME_ACTION(ID, "save_name", "WORDS", flags, key1, key2, pad1, pad2, mouse)` and
  `GAME_AXIS(ID, NEGATIVE_ACTION, POSITIVE_ACTION, stick)`. The engine makes `ACTION_ID` and `AXIS_ID` from it, reads
  `Input.axis[AXIS_ID]` from the keys and sticks, and the controls screen shows the game's rows in the game's words. The
  first two axes are also `move_x` / `move_y`. The engine keeps only its own actions: pause, the fixed menu keys and
  the developer keys. Flags: `INPUT_ACTION_MOVES` (may share the menu directions' keys), `INPUT_ACTION_CONFIRMS` (also
  confirms in menus), `INPUT_ACTION_HIDDEN` (not on the controls screen), `INPUT_ACTION_FIXED` (not rebindable).
- **Mouse buttons are bindable** like keys and pad buttons (one per action; a third column on the keyboard page; saved
  as `mouse_<name>`). An action held by its mouse button never confirms in a menu (menus take clicks themselves).
- **The controls screen** is a table: the game's words, then KEY 1, KEY 2 and MOUSE (or BUTTON 1 and 2), with rows that
  fit however many actions the game lists. `NEON_SCENE=controls` (`NEON_CONTROLS_PAD=1`) opens it in a Debug build.
- `input_confirm_pressed`, `input_action_flags`, `input_action_save_name`, `input_axis_parts`, `input_bind_mouse`,
  `input_mouse_binding`, `input_mouse_name`.

**Fixed**
- **The controls screen could not be left** (BACK, Esc and the right mouse button saved but stayed): it now saves and
  goes back, in every game.

## 0.9 (2026-11-28): 3D games: pictures and mouse-look
**Must:** nothing. A game made on 0.8 builds on 0.9 unchanged (the three example games and an outside game do).

**May**
- **Textured triangles** (`render/renderer.h`): `renderer_textured_triangle` stretches part of a picture over any screen
  triangle (affine mapping), so a 3D game can lay generated textures on its projected surfaces.
- **The atlas mode** (`renderer_set_atlas`): with one picture holding all of a scene's textures and a white area, flat
  shapes take their white from the atlas, so a depth-sorted scene of textured surfaces and neon lines stays in one
  draw run instead of switching texture at every step (a frame allows `RENDERER_MAX_RUNS` switches). Reset each frame.
- **Billboards** (`render3d/billboard.h`): `billboard3_draw` stands a picture (or part of an atlas) upright at a 3D
  point, facing the camera and scaled by distance: trees, posts, anything that looks the same from every side.
- **Mouse-look** (`input/input.h`): `Input.mouse_dx` / `mouse_dy`, how far the mouse moved since the last tick (from SDL's
  motion events), and `#define GAME_MOUSE_LOOK 1` in `game/game_info.h` to have the engine capture the pointer while the
  game is played (free in every menu, the pause screen and the demo).
- **The right stick:** `Input.look_x` / `look_y`, -1..1 past the dead zone.
- All of these came from an outside game, which draws its land, sea, blight and pads as textured tiles and its trees as
  billboards, and is flown with mouse-look.

## 0.8 (2026-11-28)
**Must:** nothing. A game made on 0.7 builds on 0.8 unchanged (the three example games and an outside game do).

**May**
- **3D views** (`src/render3d/`), for a game that shows a world in perspective through the 2D renderer, drawn far to near as
  machines of the 1980s did, with no depth buffer. The parts came from a game built on the engine to find
  what it lacks:
  - `render3d/math3d.h`: `Vec3` and its helpers (`vec3_add`, `vec3_sub`, `vec3_scale`, `vec3_dot`, `vec3_cross`,
    `vec3_length`, `vec3_normalise`, `vec3_lerp`) and `angle_delta` (the short way between two angles).
  - `render3d/view3d.h`: a perspective camera with a yaw and a pitch (`view3_init`): `view3_project` (a point to the
    screen), `view3_depth`, `view3_from_camera`, `view3_forward_flat`, `view3_right`, and `view3_sphere_visible` to skip
    what cannot show.
  - `render3d/painter3d.h`: a fixed list of things to draw with their depths (`painter3_add`), sorted far to near
    (`painter3_sort`); the game draws them in that order.
  - `render3d/mesh3d.h`: 3D vector shapes as data (points, lines, triangle faces with chosen outlined edges and palette
    slots), drawn turned, scaled and lit (`mesh3_draw`).
- **A new engine test program** per game, `<game>.render3d`.

## 0.7 (2026-11-28)
**Must:** nothing. A game made on 0.6 builds on 0.7 unchanged (the three example games do).

Everything here is what a full-size game needed to move onto the engine: the game the engine was first taken
from, now builds on it from its own repository with its rules unchanged (the same replay fingerprint).

**May**
- **Streamed and 4K art** (`render/art.h`): `GAME_ART_STREAMED(ID, "file", "4K file")` in `game/art.def` lists a big image that is
  kept on the GPU only while wanted (a worker thread decodes it; it fades in); `art_stream`, `art_fade_in`, `art_is_streamed`.
  A sprite with a file beside it in a `4k/` folder is swapped for that one when the scene is drawn bigger than 1080p.
- **Hooks:** functions of the game's own that the engine calls when `game/game_info.h` names them:
  `GAME_ART_WANTED` (the streamed images wanted now), `GAME_DAILY_SEED` (its own seed for a date), `GAME_DEMO_MODE`,
  `GAME_SHIP_STATS` (the launch screen's line about a craft), `GAME_ACHIEVEMENT_ICON`, and in Debug builds `GAME_DEV_KEYS`,
  `GAME_DEV_SCENE` and `GAME_DEV_HELP` with four spare cheat keys (`ACTION_DEV_GAME_1..4`: F2, F3, F5, F11).
- **A game with no jump:** `#define GAME_NO_JUMP 1`: SPACE (and pad A) fires, JUMP has no key and no row on the controls screen.
- **In `game.cmake`:** `NEON_GAME_GENERATED` (files the game's own build steps make), `NEON_GAME_ASSET_FOLDERS` (more folders
  of `assets/` to copy), `NEON_GAME_DEFINITIONS`, `NEON_GAME_TOOLS` (`tools/<name>.c`, built on request as
  `neon_<id>_<name>`), and `NEON_GAME_DIR` to name the game's own folder.
- **A game in its own repository** can build the engine from its own `CMakeLists.txt` with `add_subdirectory`
  (docs/MAKING_A_GAME.md).

## 0.6 (2026-11-28)
**Must** (the three example games show each one)
- **Modes and difficulties are the engine's.** Delete the game's `game/mode.h`, `mode.c`, `difficulty.h` and `difficulty.c` and take
  them out of `game.cmake`; include `core/game_mode.h` and `core/difficulty.h` instead. Supply `game/modes.def`: one
  `GAME_MODE(CLASSIC, "CLASSIC", "one line about it")` for each of the three modes. The functions and types keep their names.
- **The engine's numbers leave the game's tuning list.** The numbers the engine's own code reads (the layout of its menus and
  screens, the difficulty rows, the screen shake: 251 of them) are now in `src/core/tuning_kit_list.h`, with defaults in
  `src/core/tuning_kit.cfg`. Remove them from `game/tuning_list.h` (the build names each one still there), and from
  `data/tuning.cfg` every line whose value is the default; a line that stays is that game's own value and wins. From now on a
  new engine number needs no line in any game.

**May**
- **The engine's nouns:** `GAME_WORD_WAVE`, `GAME_WORD_WAVES` and `GAME_WORD_CRAFT` in `game/game_info.h` replace "WAVE" and
  "CRAFT" on the launch screen, the score tables, the name entry, the statistics and the unlock message (`core/words.h`).

- **A game's own sounds and music** (all optional; a game without them is unchanged):
  - `game/sfx.def`: `GAME_SFX(ID, "name", { design })` adds a sound to the synth; `GAME_SFX_IMPORTANT(ID)` keeps it from being
    dropped. `game/music.def`: `GAME_MUSIC(ID, "stem")` lists the tracks (without it there is one, `MUSIC_GAME`).
  - In `game/game_info.h`, `#define GAME_MUSIC_WANTED my_function` lets the game choose the track by what is happening, and
    `#define GAME_SOUND_FOR_EVENT my_function` lets it change or silence an event's sound by the event's value.
  - `tune.music_gain` has 16 columns, one per track.
- **A stat fed by several events:** `GAME_STAT_ALSO(ID, EVENT, amount)` in `game/stats.def`.

**Fixed**
- The pointer in a menu no longer takes the selection from the keys: after a key is used, and when a menu opens, it selects
  nothing until it has moved `MENU_MOUSE_WAKE` (24) units. A click always counts.

## 0.5 (2026-11-28)
**Must:** no code to change. **Every game behaves differently in one way:** the engine's menus (title, launch, pause, settings,
accessibility, controls) take the mouse: moving the pointer onto a row selects it, a left click confirms it, the right button
goes back. (0.6 keeps a resting pointer from fighting the keys.)

**May**
- **Things carried:** `ui/inventory.h`: a small list of the game's own item numbers (`inventory_add`, `inventory_remove`,
  `inventory_count_of`), and a row of slots placed by a HUD anchor (`inventory_slot_center`, `inventory_slot_at` for the mouse,
  `inventory_draw_slots`). The game draws each item in its slot.
- **Words over things:** `ui/speech.h`: a line a character says for a few seconds (`speech_say`, `speech_update`, `speech_draw`),
  and `label_draw` for the name of the thing under the pointer.
- **The mouse in a menu of your own:** `menu_set_area` before `menu_update`; `menu_row_at`.

## 0.4 (2026-11-28)
**Must:** nothing. A game made on 0.3 builds on 0.4 unchanged (the sample and the arena do).

**May**
- **Bigger tile maps:** a `Tilemap` may be up to 128 x 72 cells (it was 48 x 27), so a top-down world can be several screens
  big. It is 9 KB now: keep it in the World or `static`, not on the stack. `tilemap_draw_view` draws only the part a camera sees.
- **Changing a map:** `tilemap_blank`, `tilemap_get`, `tilemap_set`, `tilemap_cell_at`: a door opened, a wall dug through, a chest
  taken. A cell may hold any character; only '#' is solid.
- **Generated maps:** `physics/mapgen.h`: rooms joined by corridors, a pure function of a seed and a few sizes; the game is told
  where the rooms are (`map_generate`, `map_room_center`). Every room can be reached from every other.
- A `FlowField` is 18 KB: like the `Tilemap`, keep it in the World or `static`, never a local variable.
- **Finding the way:** `physics/flow.h`: for one target, the number of steps to it from every cell (`flow_build`), and the way to
  go from anywhere (`flow_direction`, `flow_steps`). For enemies that come round the walls, and for click-to-walk.

## 0.3 (2026-11-28)
**Must:** nothing. A game made on 0.2 builds on 0.3 unchanged (the sample and the rooms game do).

**May**
- **Worlds bigger than the screen:** `render/camera.h`: a view with a place and a zoom, that follows something, stays inside the
  world's edges, and converts between world and screen (`camera_begin` / `camera_end` round the world's drawing; the HUD after).
- **Land you can build:** `physics/ground.h` gains kinds of ground: `ground_water` (a pool: a body falls in and `Body.in_water`
  says so) and `ground_bridge`; `ground_kind_at`; `ground_init` for a ground of any spacing and place; `ground_shift` to slide its
  window along a long world; `ground_draw_styled` (colours for land, water and bridges, a rippling water line, only the part in
  view). `ground_flat`, `ground_raise` and `ground_draw` work as before. The window is now 257 points (it was 97).
- **Land made up as the game moves:** `physics/landgen.h`: chunks of flat land, hills, plateaus, pools and bridged pools, each a pure
  function of a seed and the chunk's number (walk away and come back: the same land); `land_fill`, `land_follow`,
  `land_chunk_feature`. The game sets how tall and wide things may be, and how often each comes.
- **Objects from basic blocks:** `physics/blocks.h`: solid boxes placed in the world (`blocks_add`, `blocks_remove`): bodies stand on
  them, bump their heads, are stopped by their sides (`blocks_collide`); shots are stopped (`blocks_on_path`). `render/shape.h`: a
  picture made of lines, boxes, fills, rings and triangles, written as a table (`shape_draw`).
- **The mouse:** `Input.mouse_x / mouse_y` in game units, `mouse_down`, `mouse_pressed`, `mouse_moved`, `mouse_seen`;
  `renderer_window_to_game`; `camera_to_world` turns it into a place in the world.
- **A HUD that can be moved:** `ui/hud.h`: nine anchors (corners, edges, centre); `hud_place`, `hud_text`. Keep the anchors in
  the tuning file and the HUD is rearranged without a rebuild of the code.

## 0.2 (2026-11-28)
**Must**
- **Images are listed, not coded.** Delete the game's `game/art.h` and `game/art.c`; add `game/art.def` with one
  `GAME_ART(ID, "assets/...png")` line for each image; include `"render/art.h"` where `"game/art.h"` was; take `game/art.c` out of
  `game.cmake`. The ids keep their names (`ART_<ID>`), and `art_get` / `art_dot` are unchanged. The ten achievement icons and the
  dot are the engine's now (optional files `assets/sprites/icon_<name>.png`).
- **`game.cmake` sets `NEON_GAME_ID`** (a short id: the game's folder in the build tree and the prefix of its test names). The
  game's executable, data and assets are in `<build>/<id>/`.
- **The engine builds every folder in `NEON_GAMES`** (it was one folder, `NEON_GAME_DIR`).
- **Default keys:** Left Ctrl fires (it was Space), Space is the new JUMP action; gamepad: X fires, A jumps. A game's HOW TO PLAY
  text must say so. Players' saved bindings are kept.

**May**
- `NEON_GAME_NEEDS_KIT` in `game.cmake`: the oldest engine the game builds with.
- `physics/ground.h`: land as a height map, bodies with gravity, slopes, jumps.
- `physics/tilemap.h`: rooms of cells written as text, walls, sliding, line of sight.
- `core/math.h`: `segment_point_distance` (did a fast shot pass through that?).
- `render/art.h`: `art_strip_frame` and `art_strip_draw` for an animated image (frames side by side); `art_path`.
- `ACTION_JUMP` (`input_pressed(in, ACTION_JUMP)`); in menus it confirms, like FIRE.
- A snapshot run (`NEON_SNAP`) reads no keyboard or gamepad and writes no player files.

## 0.1 (2026-11-28)
The first version a game could be built on: the engine in `src/`, a game in its own folder with `game.cmake`, `game/`, `data/`,
`tests/`; the manifest `game_info.h`, `tuning_list.h`, `events.def`, `stats.def`, `sounds.def`; the contract in `ARCHITECTURE.md`.
