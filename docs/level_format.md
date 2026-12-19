# The level text format

How a first-person level is written as data for `systems/level3d_text.h`. The reader is `src/systems/level3d_text.c`
(the game's tables, the two passes, `repeat`, `define`, `place`), `level3d_text_values.c` (things, lights, records,
places, settings), `level3d_text_solids.c` (the single solids) and `level3d_text_rooms.c` (rooms and walls); the tests
are `tests/test_level3d_text.c` and `tests/test_level3d_format.c`; the LEVEL TEXT lab (`labs/game/lab_level_text.c`,
its level `labs/data/lab_level.level`) draws a level that uses every statement and reads it again each time its file is
saved (`core/filewatch.h`).

The engine owns the **statements** (solids, rooms, walls, lights, the spawn, named places, settings, repetition).
Everything else is a **word of the game's own**, listed when the game reads the file (below): what a solid is made of,
what kinds of thing stand in the level and the named values each carries, a light's extra values, the kinds of record
that are not at a place, and the level-wide settings.

## A file
One statement per line. Words are cut at spaces; a text is in `"double quotes"` (inside them `\"` is a quote and `\\`
a backslash). `#` starts a comment, to the end of the line (a `#` inside quotes is text). Indentation means nothing to
the reader: it is for the person reading (a room's gaps under their `room`). A line is at most 511 bytes; a name at
most 31, of letters, digits and `_ . -`; a text at most 95. A number is a decimal between -1000000 and 1000000.

Metres; x east, y up, z north. A yaw or a turn is in **degrees** in the file, 0 facing north (+z), 90 facing east; the
reader hands the game radians. Two corners of a box may be given in any order.

```
set   title "CRASH SITE"                      # the game's settings
set   fog   0.02
default thick 0.25  lintel 0.3  walls panel  floor plate  ceil plain  trim hull

room  -8 0 -28   8 4 -12   north concrete  roof hull   # the entry hall: the space walked in
  gap north  0 2.5 3                          # a doorway: centre, width, height
  gap ceil  -4 -20  2 2                       # a skylight: its middle (x z), its size
room  -8 0 -11.75   8 4 2                     # the store, set against the hall's north wall
  open south                                  # ... which is the wall between them
wall  -8 0 10   8 4 10   mat concrete  floor plate     # a wall of its own
  gap 0 2.5 3

block -3 0 -5   0.9 4 0.9   mat stone  turn 30         # a pillar: the middle of its foot, its size; turned
ramp  10 0 9   14 2 12  east   mat stone  top sand     # a slope climbing east
steps  0 0 7    2 1 10  4 east  mat hull
repeat 4 step 1.5 0 0   crate 2 0 5  size 1            # a row of four crates

door    0 0 -11.9   size 2.5 3 0.2  slide 0 2.9 0  lock red   # 'door', 'size', 'slide', 'lock', 'red': the game's
switch  5.9 0 0     yaw 270  name lift_terminal  needs power_cell
item    3 0 -20     kind mission  name power_cell  "POWER CELL"
light   0 3.5 -24   radius 11  color 1 0.86 0.66  strength 1.3  flicker 0.3  group hall_lamps
spot    0 3.8 -4    aim 0 0 -4  radius 9  cone 25 40  name gen_light

objective cell collect power_cell               "FIND THE POWER CELL"
objective lift use     lift_terminal after cell "POWER THE LIFT"
link      lift_terminal used gate_a open

spawn   0 0 -24  yaw 0
point   overlook  14 0 -6  yaw 270
area    exit      -2 0 24   2 2 27
```

## The statements
| Statement | Form | What it makes |
|---|---|---|
| `box` | `box <x0 y0 z0> <x1 y1 z1> [mat <m>] [top <m>] [bottom <m>] [turn <degrees>]` | One brush (`brush3_box`) between two corners. `mat` is what it is made of; `top` and `bottom` give its faces looking up and down another material. Without `mat`, the `default mat`. `turn`: below. |
| `block` | `block <x y z> <sx sy sz> [mat ...] [turn <d>]` | The same from the middle of its FOOT and its size: `block 3 0 5  1 2 1` stands on (3, 0, 5), 1 wide, 2 tall, 1 deep. |
| `prism` | `prism <x y z> <radius> <height> <sides> [mat ...] [turn <d>]` | An upright prism (`brush3_prism`) on the middle of its foot: 3 to 22 sides round a circle of that radius. A column, a tank. |
| `ramp` | `ramp <x0 y0 z0> <x1 y1 z1> <north\|south\|east\|west> [mat ...] [turn <d>]` | The box between the corners with everything above a slope cut away: the slope climbs from the box's bottom edge to its top edge on the side named. `top` is the slope's material while it is no steeper than about 45 degrees. |
| `cut` | `cut <px py pz> <nx ny nz>` | Cuts the `box`, `block`, `prism` or `ramp` on the line before it by the plane through the point: everything on the side the direction points to goes (`brush3_cut`). Several `cut` lines may follow one solid: a wedge, a bevelled corner, a leaning rock. |
| `steps` | `steps <x0 y0 z0> <x1 y1 z1> <count> <north\|south\|east\|west> [mat ...] [turn <d>]` | A staircase filling the box: `count` steps (1 to 64) climbing towards the side named, each a brush from the bottom up to its tread. |
| `room` | `room <x0 y0 z0> <x1 y1 z1> [thick <t>] [lintel <d>] [mat <m>] [walls <m>] [north <m>] [south <m>] [east <m>] [west <m>] [floor <m>] [ceil <m>] [roof <m>] [trim <m>]` | A floor, a ceiling and four walls round the SPACE given (below). |
| `wall` | `wall <x0 y0 z0> <x1 y1 z1> [thick <t>] [lintel <d>] [mat <m>] [trim <m>] [floor <m>]` | A wall of its own (below). |
| `gap` | `gap <north\|south\|east\|west> <centre> <width> [<height> [<sill>]] [lintel <d>] [trim <m>]`, `gap <floor\|ceil> <x> <z> <size x> <size z>`, and under a `wall`: `gap <centre> <width> [<height> [<sill>]] [lintel <d>] [trim <m>]` | A doorway or a window in a wall of the `room` above it; a hole in its floor or its ceiling; a doorway or a window in the `wall` above it. |
| `open` | `open <side>...` | Leaves sides of the `room` above it out: `north`, `south`, `east`, `west`, `floor`, `ceil`. |
| `default` | `default [thick <t>] [lintel <d>] [mat <m>] [walls <m>] [floor <m>] [ceil <m>] [roof <m>] [trim <m>]` | What the lines after it use when they do not say. A later `default` changes only what it names. |
| `origin` | `origin <x y z>` | Added to every place on the lines after it, so a group of rooms is moved by changing one line. Not added to the origin before: `origin 0 0 0` is the world's own again. |
| `repeat` | `repeat <count> step <dx dy dz> <statement>` | The statement after the step `count` times (1 to 256), each one `step` on from the one before (below). |
| `define`, `end` | `define <name>` ... `end` | Keeps the lines between them under a name; they make nothing where they stand (below). |
| `place` | `place <name> <x y z>` | The lines of that group, with (x y z) as their origin. |
| `light` | `light <x y z> radius <metres> [color <r g b>] [strength <s>] [name <word>] [<key> <value>]...` | A point light. White at strength 1 when not said. A name, and the game's own keys for a light (`flicker 0.3`, `group yard_lamps`). |
| `spot` | `spot <x y z> radius <metres> [dir <dx dy dz>] [aim <x y z>] [cone <inner> <outer>] [color ...] [strength ...] [name ...] [<key> <value>]...` | A spot light: along `dir`, or towards the place `aim` names; straight down when neither is given. The cone is in degrees from its axis: full strength inside `inner`, nothing beyond `outer` (20 and 35 when not said). |
| `spawn` | `spawn <x y z> [yaw <degrees>]` | Where the player starts (the feet). Once in a file. |
| `point` | `point <name> <x y z> [yaw <degrees>]` | A named place the game looks up: a marker, a route's corner, a camera. |
| `area` | `area <name> <x0 y0 z0> <x1 y1 z1>` | A named box the game looks up: a trigger, a mission area, the exit. |
| `set` | `set <setting> <value>` | A level-wide value of the game's. Each setting once in a file (what repeats is a record). |
| (a kind) | `<kind> <x y z> [yaw <degrees>] [name <word>] [<key> <value>]...` | A THING: one of the game's kinds, where it stands, the way it faces, a name to find it by, and its named values. |
| (a record) | `<record> <field>... [<key> <value>]...` | A RECORD without a place: one of the game's record kinds, its fields in their fixed order, then its keys (`objective cell collect power_cell after start "FIND THE POWER CELL"`). |

Several points, areas, things or lights may share a name: a patrol's corners, two boxes that are one trigger. The game
asks for the first and then for the next (`level3_find_point(level, "patrol", found + 1)`).

**A value after a key** is what the game's table says the key takes: numbers (as many as the key allows: `size 0.8`
or `size 2.5 3 0.2`), ONE word of the key's own list (`lock red`), a name of the level's (`needs power_cell`: the
reader keeps the word, the game finds what has that name), a text in quotes (`label "POWER CELL"`), or nothing (a flag:
`optional`). A key stands once on a line; a thing, a light or a record carries at most 8. **A text with no key before
it** is the value of the first text key its line may take: `item 3 0 -20 "POWER CELL"`.

## Rooms
`room` is given the space that is walked in. Its walls, floor and ceiling are built **outside** that space, `thick`
metres deep (0.25 when nothing says), so the numbers in the file are the numbers a player can stand on:

```
room -6 0 -12   6 4 0          # 12 m by 12 m inside, 4 m tall
```

makes six brushes: a floor from y = -0.25 to 0 and a ceiling from 4 to 4.25 (both covering the walls too), a north
wall from z = 0 to 0.25 and a south one from -12.25 to -12 (both with the corners), and an east and a west wall
between them. Each side takes its material from the first of: the line's own word for it (`north`, `south`, `east`,
`west` for one wall; `walls` for all four; `floor`, `ceil`), the line's `mat`, the `default` of that side, the
`default mat`. A room with no material for a side is a mistake. `roof` is the material of the ceiling brush's TOP
face (a roof that is walked on or seen from above); without it the ceiling's.

`gap` cuts a wall of the room on the lines above it. Its centre is measured **along the wall** in the file's own
coordinates: x for the north and south walls, z for the east and west ones. With a height the wall goes on above the
gap; with a sill it goes on below it too:

```
room -6 0 -12   6 6 0   trim hull
  gap north  0 2.5 3  lintel 0.3   # a doorway at x = 0: 2.5 m wide, 3 m tall; 0.3 m of trim over it, then the wall
  gap west  -6 3 1.5 1.2           # a window at z = -6: 3 m wide, 1.5 m tall, its sill 1.2 m up
  gap south  3 2                   # the wall's full height: nothing over it
  gap east  -3 2 3  trim concrete  # this gap's own trim
```

**The lintel** over a gap is made of `trim` (the gap's own, else the room's or the default's, else the wall's
material). `lintel <d>` says how deep it is; the wall's own material goes on above it. `lintel 0`, or no `lintel`
anywhere (on the gap, the room or a `default` line), makes the trim reach the top of the wall.

**Gaps in a floor or a ceiling** (a shaft, a hatch, a skylight) are given by their middle and their size, inside the
room's space: `gap floor 4.5 -2  1.5 1.5`. The floor or the ceiling is built in pieces round them.

A gap must lie inside its wall (or the room's space) and may not overlap another of the same side; a room takes at
most 16.

**`open` builds nothing outside the space on that side:** no wall, and the floor, the ceiling and the corner pieces
end at the space's own edge there. `open ceil` makes a courtyard; `open floor` a room over a pit.

**Two rooms side by side** share one wall when the second is set against the first's and opens that side:

```
room -6 0 -12    6 4 0  floor plate
  gap east -6 2 3                # the doorway is in the FIRST room's wall
room 6.25 0 -12  14 4 0  floor concrete
  open west                      # its west wall is the first room's east wall (6 to 6.25)
```

The first room owns the wall, the floor under it and the doorway's floor; the second starts where the wall ends and
its north and south walls end against it. Nothing of the two lies in the same place, so nothing flickers, whatever
their materials. (The other way, as before: leave twice the thickness between the two spaces and give each its own
wall with a `gap` at the same place; the doorway is then two walls deep.)

## A wall of its own
`wall` runs from one corner to the other along x or along z (the two corners share their z or their x; a slanted wall
is a `box` with `turn`), from the lower y to the higher, `thick` metres deep (the default thickness), half to each
side of the line. Its material is `mat`, else the `default walls`, else the `default mat`. It takes `gap` lines as a
room's wall does, without a side: the centre along the wall (x or z, in the file's coordinates), the width, and
optionally the height, the sill, `lintel` and `trim`.

```
wall 6.5 0 3   12 3 3   thick 0.4  mat stone  trim hull  floor plate
  gap 9 2 2.4                    # a gateway at x = 9: 2 m wide, 2.4 m tall
```

`floor <m>` lays a slab of that material under every gap that reaches the wall's foot (a doorway, not a window), as
deep as a room's floor: the rooms either side, `open` towards the wall, end at their own space, and the doorway
between them has a floor of its own. Without `floor` nothing is laid.

## Turned and sloped solids
`turn <degrees>` on a `box`, a `block`, a `prism`, a `ramp` or `steps` turns the solid about the upright line through
its middle (a block's and a prism's foot), north towards east. The solid is shaped first, **square to the axes**,
`cut` lines and all, and turned when it is written: a cut's numbers are those of the unturned solid.

```
ramp  15 0 9   17 1.5 11  north  mat stone  turn 25    # a slab of rock, leaning and turned
cut   15 0 9   -1 0 -1                                 # ... with a corner cut off
```

A turned box is no longer a box to the game: its brush has the turned planes and the box round them
(`brush3_turn`). Rooms and walls are not turned.

## Repetition
`repeat <count> step <dx dy dz>` stands before a statement on the same line and runs it `count` times, the origin
moved by one more `step` each time: a row of crates, lamps along a corridor. It repeats what makes something at a
place and waits for no line after it: a solid, `steps`, `light`, `spot`, `point`, `area`, a thing, `place`.

```
repeat 4 step 1.5 0 0   prism 13 0 1.5   0.2 1.1 6   mat hull
```

`define <name>` keeps the lines up to `end` under a name; `place <name> <x y z>` runs them with that place as their
origin, as often as it is written (and under a `repeat`):

```
define crate_stack
  block 0 0 0      0.9 0.9 0.9   mat hull
  block 0.1 0.9 0  0.6 0.6 0.6   mat hull  turn 20
  barrel 0.9 0 0.2
end
place crate_stack  -4.5 0 6
repeat 3 step 0 0 2.2   place crate_stack 18.5 0 2
```

A group may hold any statement but `origin`, `define` and `place`; a `default` inside it ends with it; a room at its
end is written with it. A group is defined above the lines that place it; a file takes at most 32. A mistake inside a
group is reported on ITS line, whether or not anything places it; one that only placing brings out (a second `spawn`)
names both: `line 2: a second 'spawn': a level has one (placed on line 5)`. A thing made by a group or a `repeat`
carries the line of the statement that made it.

## The game's words
A game lists its words in tables handed to `level3_parse` or `level3_load`, each word with the game's own number:

```c
enum { MAT_PANEL, MAT_PLATE, MAT_STONE, MAT_COUNT };
static const Level3Word MATERIALS[] = { { "panel", MAT_PANEL }, { "plate", MAT_PLATE }, { "stone", MAT_STONE } };

static const Level3Word LOCKS[]   = { { "red", 1 }, { "blue", 2 } };          /* a WORD key's own list */
static const Level3Word WEAPONS[] = { { "pistol", 1 }, { "shotgun", 2 } }, BARRELS[] = { { "fuel", 1 }, { "toxin", 2 } };
static const Level3Key DOOR_KEYS[]   = { LEVEL3_KEY_NUMBERS("slide", KEY_SLIDE, 3, 3), LEVEL3_KEY_WORD("lock", KEY_LOCK, LOCKS) };
static const Level3Key WEAPON_KEYS[] = { LEVEL3_KEY_WORD("kind", KEY_KIND, WEAPONS) };   /* 'kind' on a weapon ... */
static const Level3Key BARREL_KEYS[] = { LEVEL3_KEY_WORD("kind", KEY_KIND, BARRELS) };   /* ... and on a barrel */
static const Level3Key SWITCH_KEYS[] = { LEVEL3_KEY_NAME("needs", KEY_NEEDS) };
static const Level3Kind KINDS[] = { { "door", THING_DOOR, DOOR_KEYS, 2 }, { "weapon", THING_WEAPON, WEAPON_KEYS, 1 },
                                    { "barrel", THING_BARREL, BARREL_KEYS, 1 }, { "switch", THING_SWITCH, SWITCH_KEYS, 1 },
                                    { "crate", THING_CRATE, NULL, 0 } };
static const Level3Key KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 1, 3), LEVEL3_KEY_TEXT("label", KEY_LABEL) };   /* every kind */
static const Level3Key LIGHT_KEYS[] = { LEVEL3_KEY_NUMBERS("flicker", KEY_FLICKER, 1, 1), LEVEL3_KEY_NAME("group", KEY_GROUP) };

static const Level3Word VERBS[] = { { "reach", 1 }, { "collect", 2 }, { "use", 3 } };
static const Level3Key OBJ_FIELDS[] = { LEVEL3_KEY_NAME("its-name", OBJ_ID), LEVEL3_KEY_WORD("what-to-do", OBJ_VERB, VERBS), LEVEL3_KEY_NAME("the-target", OBJ_TARGET) };
static const Level3Key OBJ_KEYS[]   = { LEVEL3_KEY_NAME("after", OBJ_AFTER), LEVEL3_KEY_FLAG("optional", OBJ_OPTIONAL), LEVEL3_KEY_TEXT("text", OBJ_TEXT) };
static const Level3RecordKind RECORDS[] = { { "objective", REC_OBJECTIVE, OBJ_FIELDS, 3, OBJ_KEYS, 3 } };

static const Level3Key SETTINGS[] = { LEVEL3_KEY_NUMBERS("fog", SET_FOG, 1, 1), LEVEL3_KEY_NUMBERS("sun", SET_SUN, 3, 3), LEVEL3_KEY_TEXT("title", SET_TITLE) };
static const Level3Words WORDS = { .materials = MATERIALS, .material_count = 3, .kinds = KINDS, .kind_count = 5, .keys = KEYS, .key_count = 2,
                                   .light_keys = LIGHT_KEYS, .light_key_count = 2, .records = RECORDS, .record_count = 1,
                                   .settings = SETTINGS, .setting_count = 3, .check = my_check };
```

- **materials**: the words after `mat`, `walls`, `north` ... `west`, `floor`, `ceil`, `roof`, `trim`, `top` and
  `bottom`. The number lands in `Brush3.material` and in the brush's `Level3Surface` (`side`, `top`, `bottom`);
  `level3_surface_material` picks one by a face's normal when the game draws.
- **kinds** (`Level3Kind`): a line that starts with one is a thing of that kind. Each may have **keys of its own**,
  looked at before the shared ones: two kinds may give one word different lists (`weapon ... kind shield` is then a
  mistake on its line: `'kind': 'shield' is not one of: pistol, shotgun`), and a key of one kind on another is
  refused. A kind may not take a statement's word.
- **keys** (`Level3Key`): the named values every kind takes. A key is written with one of five macros:
  `LEVEL3_KEY_NUMBERS(word, id, min, max)` (`min` to `max` numbers, 1 to 4: the record says how many were given),
  `LEVEL3_KEY_WORD(word, id, list)` (one word of `list`, an array of `Level3Word`: its number is the value),
  `LEVEL3_KEY_NAME(word, id)` (a name, kept as text), `LEVEL3_KEY_TEXT(word, id)` (a quoted text, at most 95 bytes),
  `LEVEL3_KEY_FLAG(word, id)` (nothing after it). `yaw` and `name` are the reader's.
- **light_keys**: the same for `light` and `spot` lines. `radius`, `color`, `strength`, `dir`, `aim`, `cone` and
  `name` are the reader's.
- **records** (`Level3RecordKind`): lines that are not at a place. After the record's word stand its **fields**, all
  of them, in the table's order, with no word before them (a field's `word` only names it in a message); then its
  **keys** in any order. A record's word may be neither a statement's nor a kind's. Records come out in the file's
  order with their lines: a list (objectives, links) is as many lines as it has entries.
- **settings**: the names `set` takes, each a key of any of the five sorts. At most 64.
- **check**: the game's own check (below), or `NULL`.

A table a game has no use for is `NULL` with a count of 0. The reader knows nothing about any of these words: what a
`door` with a `slide` is, is the game's business (`doors3_add`, here).

## Things that respond: lights, switches, lifts, areas and links
Some of these lines are the engine's and some are a game's own; the code says which.
- **`light` and `area` are the engine's statements** (table above). A light becomes a living lamp (`systems/lamps3d.h`) when the
  game puts the engine's keys into its light table, `LAMPS3_LEVEL_LIGHT_KEYS` (`systems/links3d_level.h`), and calls
  `lamps3_add_level` for each light in the file's order (light *i* is lamp *i*): `off` (it starts dark), `pattern
  steady|flicker|pulse|strobe`, `rate <n>`, `depth <0..1>`, `fade <s>` (the time it takes to change state) and `group <word>`
  (lamps that share a word are switched together). `light 0 3.5 -15 radius 10 name closet_lamp off fade 0.3 pattern flicker
  rate 7 depth 0.35`. A named area becomes an `Areas3` box when the game adds the level's areas in the file's order (area *i* is
  area *i*); a link's source or target may then name it.
- **`switch` and `lift` are a game's own kinds** (a `Level3Kind` of its own, here halls', `halls/game/level_text.c`): the
  engine's pools (`systems/switches3d.h`, `lifts3d.h`) are what the game builds from them. halls writes
  `switch -7.8 1.2 -18 yaw 90 name closet_switch` (a lever on a wall; the flag `button` draws a button) and `lift 12.6 -0.25
  22.9 size 2 0.3 2 rise 3 mode ride name lookout_lift` (a platform from its foot's middle and `size`, one stop `rise` metres
  up, `mode called|ride|loop`). The names are what a link finds them by.
- **`link` is the engine's record** (`systems/links3d_level.h`): the game names it with `LINKS3_LEVEL_RECORD("link", id)` in
  its records table and, after a good read, calls `links3_from_level`, which resolves every name and adds a link for each line in
  the file's order. The line is four fields, then keys in any order:

  `link <source> <event> <target> <act> [repeat|toggles] [delay s] [every s] [wait s] [count n] [value n] [name word]`

  Events: `used`, `on`, `off` (a switch); `entered`, `left` (an area); `opened`, `closed` (a door); `killed` (walkers); `taken`
  (pickups); `arrived` (a lift); `start`, `every` (the source name `level`: the first tick, a timer); `signal` (a game's own).
  Acts: `on`, `open`, `go`, `wake`, `fire`; `off`, `close`, `lock`, `home`, `hold`, `disarm`; `toggle`; `free`, `unlock`,
  `release`, `arm`; `set`. A link fires once unless it says `repeat` or `toggles`. Names are looked up as `level`, another
  link's `name`, the level's areas, its lights (by `name` or `group`), then the game's own callback (its doors, switches,
  lifts, walkers, pickups). A name nothing knows, or an event or act its thing cannot take, is a mistake on that line.

```
light  -4 3.5 -8  radius 10  group store_lamps  off  fade 0.6
switch -7.8 1.2 -18  yaw 90  name closet_switch
area   store  -8 0 -12   8 4 2
link store          entered  store_lamps  on                   # walking in lights the store
link closet_switch  used     closet_door  open                 # a lever opens a door
link closet_switch  used     closet_lamp  on   delay 0.4
link level          start    closet_door  lock                 # shut at the start
```

The LINKS lab has every source and target kind; halls reads its own from `halls/data/halls.level`.

## How the game reads a level
The game owns the arrays (static, as large as its levels need) and lends them to a `Level3`: a pointer, how many
records it has room for, and the count the reader fills, for brushes (with an optional array of `Level3Surface`
beside them), things, lights, points, areas, settings and records. `level3_parse` reads a string, `level3_load` a
file. What does not fit an array is counted in its `_dropped` (the level is still read: make the array larger).
Then the game builds what it plays from the records: its brushes are ready as they are; a thing of the kind
`walker` becomes a `walkers3_spawn`, a `door` a `doors3_add`, a `Level3Light` a `Depth3Lamp`; `level3_find_area`,
`level3_find_point`, `level3_find_thing` and `level3_find_light` find what has a name, `level3_find_record` the
records of a kind, `level3_setting` the settings.

A value is a `Level3Value` (`kind`, `count`, `v[]`, `text`) in the `values` of a thing, a light or a record:

```c
const float wide = level3_thing_number(t, KEY_SIZE, 0, 1.0f);            /* 'size 2.5' or 'size 2.5 3 0.2' */
const float tall = level3_thing_number(t, KEY_SIZE, 1, wide);            /* the fallback when one number was given */
const char *needs = level3_thing_text(t, KEY_NEEDS);                     /* "power_cell", or "" */
const bool optional = level3_value(r->values, r->value_count, OBJ_OPTIONAL) != NULL;     /* a flag */
const char *group = level3_value_text(light->values, light->value_count, KEY_GROUP);
for (int i = level3_find_record(l, REC_OBJECTIVE, 0); i >= 0; i = level3_find_record(l, REC_OBJECTIVE, i + 1)) { ... }
```

To see a level change as it is written, the DRAW side of the game (never its World) keeps a `FileWatch` on the file
and reads it again when `filewatch_poll` says it was saved; the World is then handed the new level as it is handed
one at the start. The hook `GAME_FRAME_INPUT` is called on every drawn frame of play and of the attract demo, so a
watch polled there runs in both.

## The game's own check
What the reader cannot know (does `needs power_cell` name a thing? does every objective's target exist?) the game
checks in a function it names in `Level3Words.check`. The reader calls it after the text has read well and **before
anything of the caller's is replaced**, with the whole level to be (every lookup works on it); the function refuses
with the line of the record at fault:

```c
static bool my_check(const Level3 *l, Level3Error *err, void *user)
{
    for (int i = 0; i < l->thing_count; i++) {
        const char *needs = level3_thing_text(&l->things[i], KEY_NEEDS);
        if (needs[0] != '\0' && level3_find_thing(l, needs, 0) < 0) {
            return level3_refuse(err, l->things[i].line, "'needs %s': no thing has that name", needs);
        }
    }
    return true;
}
```

The refusal reads as the reader's own mistakes do (`crash.level: line 52: 'needs power_cel': no thing has that
name`) and leaves the level that was loaded untouched. With a check, the reader holds the level to be in memory of
its own for the length of the call (`SDL_malloc`; a load, never a tick); without one it allocates nothing but the
file.

## Errors
The first mistake stops the reader: `Level3Error` holds its line (from 1) and the message, such as
`"line 12: unknown material 'marble'"`; `level3_load` puts the file's name before it
(`"crash.level: line 12: ..."`). A mistake in the game's tables or arrays, a file that cannot be read, and a text
with no statement in it (an editor that empties a file before writing it) have line 0.

**A mistake changes nothing.** The text is read twice: once writing nothing, then, only if that found no mistake (and
the game's check passed), into the game's arrays. After a refusal the `Level3` and its arrays are exactly as they
were, so a game shows the message, keeps playing the level it had, and reads again at the next save. Nothing in the
input can make the reader write past an array.

## Sizes
The arrays are the game's, so a level is as large as the game allows. Fixed (`src/systems/level3d_text.h`): a line 511
bytes, a name 31, a text 95, 4 numbers for a key or a setting, 8 named values for a thing, a light or a record, 16
gaps in a room or a wall, 64 steps in a `steps` line, 256 turns of a `repeat`, 32 `define` groups, 64 settings in the
game's table, a file of 4 MB.

## Whether everything can be walked to
The text reader does not know who walks. A level's test builds the walking map (`systems/nav3d.h`) from the brushes
and asks `nav3d_why_unreached(map, world, from_node, place, &reason)` for each thing that must be reached: where the
map stops short of it and why, with the measure (`nav3d_reason_text`: `at (0.25, 0.00, 3.25) towards (0.75, 0.00,
3.25): the headroom is too low (1.50 m, a body needs 1.82 m)`; a step too high, a drop too deep, a wall, a barrier).
