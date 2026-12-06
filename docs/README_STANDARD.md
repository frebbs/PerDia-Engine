# The README standard

Every game on PerDia Engine presents itself the same way: one README layout, one set of picture and clip sizes, one tool
that makes them. A player who has read one of these READMEs finds the download, the controls and the pictures in the
same places in the next; a maintainer refreshes a game's media with one command at every milestone.

This page is the standard. [The README and its media](guide/10-releases.md) (a chapter of [MAKING_A_GAME.md](MAKING_A_GAME.md)) is the recipe that follows it.
It applies to the README of every game in its own repository and, in the variant at the end, to the engine's own.

## 1. What the README is built from

| Source | Where it goes in the README |
|---|---|
| `ABOUT.md` (beside `game.cmake`): a paragraph about the game, then a paragraph that starts `**Controls:**` | **One source.** The pitch under the hero clip is ABOUT.md's first paragraph, word for word; the Controls section starts with its controls paragraph, word for word. The release's README and the GitHub Release's notes start with the same file (`tools/release/README.md`), so the three never disagree. Change ABOUT.md, then copy. |
| `game/actions.def` | The controls table: every action, its default keys, mouse and pad buttons, in the game's own words. |
| `docs/media/shots.cfg` | Every picture and clip, made by `tools/capture_media.py` into `docs/media/<game>-<shot>.*` (section 4). |
| The game's `CHANGELOG.md` | "What's new": the newest one to three entries, shortened. |
| `game.cmake` (`PERDIA_GAME_NEEDS_ENGINE`) | The engine version named in "Build from source". |

## 2. The sections, in order

Headings are `## ▸ Name` (a level-2 heading starting with ▸ and a space, then the name in sentence case); the parts of
a section are plain `### Name`. No emoji, no badges from outside services. Sections a game has nothing for are left
out; the order of the others does not change.

| # | Section | What it holds |
|---|---|---|
| 1 | **Title block** (no heading) | `<h1 align="center">` with the name letter-spaced (`P E R D I A &nbsp; O R B I T`); a centred line with the tagline in bold and one sentence saying what kind of game it is. |
| 2 | **Hero clip** (no heading) | The `gameplay` clip, centred, 800 wide, with a one-line caption in `<sub>` (section 3). |
| 3 | **Tech line** (no heading) | One centred `<sub>` line: `C17 &middot; SDL3 &middot; SDL_GPU on Vulkan &middot; Linux &middot; built on PerDia Engine`, then `---`. |
| 4 | **The pitch** (no heading) | ABOUT.md's first paragraph. One more short paragraph at most (what makes the game itself). |
| 5 | `## ▸ Download and play` | The [Releases page](../../releases) link; the file name (`<slug>-<version>-linux-x86_64.tar.gz`); unpack, start `./<slug>`; nothing is installed. Requirements: a 64-bit (x86_64) PC, a Vulkan driver, a distribution from 2022 or newer (glibc 2.35: Ubuntu 22.04, Debian 12, Fedora 36 and later). `./<slug> --check` tests the computer without playing (exit code 0: it runs here); the README in the folder says what each distribution needs. Say plainly if the releases are alphas. |
| 6 | `## ▸ Controls` | ABOUT.md's controls paragraph, then a table `Action \| Keyboard and mouse \| Gamepad` with every action of `game/actions.def` and the menu keys; then one line: what can be rebound and where (Settings > Controls), and that HOW TO PLAY explains the rest in the game. |
| 7 | `## ▸ The game` | How it plays, one `###` part each (modes, the enemy, bosses or guardians, worlds, weapons, craft). A part may open with one clip or one table of stills (section 3). Rules a player needs, not the code. |
| 8 | `## ▸ Features` | A two-column table, `**Topic** \| what it has` (Play, Modes, Graphics, Sound, Accessibility, Settings...), or a short bullet list. |
| 9 | `## ▸ Screens` | One table of stills of the engine's screens as the game fills them: title, launch, HOW TO PLAY, achievements, high scores, settings or controls. |
| 10 | `## ▸ What's new` | The newest one to three entries of the game's CHANGELOG, each `**<version>** (<date>): <one or two sentences>`, then a link to CHANGELOG.md. |
| 11 | `## ▸ Build from source` | The engine it needs (`PerDia Engine <PERDIA_GAME_NEEDS_ENGINE> or later`, in a folder `perdia-engine` beside this one, or `-DPERDIA_ENGINE_DIR=`); the requirements (Linux, CMake 3.26+, a C17 compiler, SDL3, Python 3, `glslc` or `glslangValidator`, Ninja); one `sh` block that clones both, configures a Release build, builds and runs; where the program lands; Debug builds have ASan and UBSan (`-DPERDIA_SANITIZE=OFF`); CLion opens the folder. |
| 12 | `## ▸ For developers` | Tests (`ctest`, `tidy`, the replay fingerprint if the game has one); the tuning file and F7; the Debug cheat keys (a table); the scene variables, the engine's and the game's own (a table); the media (`tools/capture_media.py`, section 4); a table of the game's other documents (DESIGN, ARCHITECTURE, TECH_DEBT, CLAUDE). |
| 13 | `## ▸ How it is made` | The making, impersonally: a human director and an AI coding agent; how the art and music were made (models, `assets/SOURCES.md`). |
| 14 | `## ▸ Licence and credits` | Code: MIT (`LICENSE`). Art and music: their licence (`assets/LICENSE`), with prompts, seeds and models in `assets/SOURCES.md`. Third-party code: `THIRD-PARTY-NOTICES.md`. "Built on [PerDia Engine](https://github.com/frebbs/PerDia-Engine)." |

What stays out of a README: the history of a port (it belongs in the game's own documents), records of who asked for
what, and anything that describes approved work as untried.

## 3. How pictures and clips are laid out

**The hero clip** is the only thing above the pitch:
```html
<p align="center">
  <img src="docs/media/<game>-gameplay.webp" alt="What happens in the clip, in one sentence" width="800"><br>
  <sub>A caption: what to look at.</sub>
</p>
```

**Stills** are always in an HTML table of two or three columns, each picture with its caption under it in the same
cell. (A Markdown table puts the captions in a row of their own, where they drift away from their pictures on a narrow
screen.)
```html
<table>
  <tr>
    <td width="33%"><img src="docs/media/<game>-title.jpg" alt="The title screen"><br><sub><b>Title:</b> the menu over the game's backdrop.</sub></td>
    <td width="33%"><img src="docs/media/<game>-launch.jpg" alt="The launch screen"><br><sub><b>Launch:</b> mode, difficulty and craft.</sub></td>
    <td width="33%"><img src="docs/media/<game>-how-to-play.jpg" alt="A HOW TO PLAY page"><br><sub><b>How to play:</b> pages in the game.</sub></td>
  </tr>
</table>
```
Two columns use `width="50%"`. Every `<img>` has an `alt` that says what the picture shows. A caption starts with a
bold name and a colon.

**Further clips** (a boss, a mode, sprites against vectors) open the part of "The game" they belong to, in the same
block as the hero clip, at most one a part.

**Budget:** the hero clip and at most three more; at most 24 stills. A clip is 6 to 10 seconds and under about 6 MB.

**Names:** `docs/media/<game>-<shot>.jpg` and `.webp` (or `.mp4`), where `<game>` is the `game =` line of the
shots file. The prefix keeps the files of several games apart when the engine's README shows them side by side.
Every file in `docs/media/` is made by the tool from the shots file; none is edited by hand, and a file no shot makes
any more is deleted.

**The shots every game lists** (more as the game needs): `gameplay` (clip, the hero), `title`, `launch`,
`how-to-play`, `achievements`, `high-scores`; and where the game has them, `settings` or `controls`, one still per
world, boss or mode, and a `sprites-vs-vectors` pair.

## 4. Making the media: `tools/capture_media.py`

The engine's one media tool, for every game. A game lists its shots in `docs/media/shots.cfg` (the engine's example
games: `docs/media/shots-<game>.cfg` here, each started from its own
`profile-<game>/` folder); the tool runs the game once per shot, unattended, and writes:

| Kind | Made as | Size |
|---|---|---|
| still | JPEG (quality 3 in ffmpeg's scale) | 1280 wide (`still_width`); a `crop:` still at its own size |
| clip | animated WebP, lossy, quality 75, looping (`clip_format = mp4`: H.264, for a page that plays video) | 800 wide, 30 frames a second (`clip_width`, `clip_fps`, `clip_quality`) |
| pair | two runs side by side in one clip (the right one with extra tokens: `PERDIA_VECTORS=1`) | two halves of 500 |
| join | clips one after another (five worlds in one clip; parts from several programs of one build with `exe:`, as the engine's showreel) | 800 wide |

Change the sizes only with a reason, and say it in the shots file: the standard's sizes fit GitHub's README column.

**Times are game time.** The recorder fixes the game's clock at 1/30 s a frame (`core/snap.h`), so a shots file gives
the same pictures on every run; a still is the first frame of a recording that starts at its moment. A shots file's
`rec_fps = 25` records at another rate (`PERDIA_SNAP_FPS`; clips follow it unless `clip_fps` is set). A game with a
`GAME_SNAP_READY` hook starts every run's times at the frame its moment comes ([the guide](guide/10-releases.md)).

**The world alone, unless a shot says otherwise.** A saved frame takes the scene and none of the interface's layers
(`render/layer.h`): a HUD made of the interface's pieces in the clean style is left out, and a HUD drawn in the scene
(the arcade one) is in the picture as always. A shot that should show the interface adds the token
`PERDIA_SNAP_HUD=ui` (the working interface), `show` (one made for showing) or `all` (`core/snap.h`). The shots file
has no header line for it: the token goes on each shot that wants it.

**Every run is safe beside other work:** a throwaway profile (`PERDIA_SAVE_DIR` and `XDG_DATA_HOME` in a temporary folder, started from the
shots file's `profile` folder and `save:` lines: made-up scores and settings), no keyboard or gamepad read, no player
file written, an unfocusable window. Raw frames (about 250 MB a second) go to `CAPTURE_TMP` (default
`~/.cache/perdia_capture`) and are deleted once encoded. Every output is checked: a JPEG of the right width, a WebP of the
right width with about the right number of frames, an MP4 by `ffprobe`. A run that records nothing (a build without the
scenes) or too few frames fails with the game's log.

A shots file, the halls':
```
game = halls                  # the files are halls-<shot>.*
#     name       start  secs  tokens
clip  gameplay   4      8     PERDIA_SCENE=bot PERDIA_NO_DEMO_LABEL=1
#      name      at     tokens
still  world     6      PERDIA_SCENE=bot PERDIA_NO_DEMO_LABEL=1
still  launch    2      PERDIA_SCENE=launch
```
The format, with every token (`VAR=value`, `save:key=value`, `crop:WxH+X+Y`, `still:T`, `part`, `exe:PATH`, `args:A,B`) and setting
(`save`, `profile`, the sizes, `rec_fps`), is at the top of `tools/capture_media.py`.

```sh
cmake -S . -B build-media -G Ninja -DCMAKE_BUILD_TYPE=Release -DPERDIA_MEDIA=ON   # scenes and recorder, no sanitizers
cmake --build build-media
tools/capture_media.py docs/media/shots.cfg build-media/engine/<id>/<exe>          # all of them (--only a,b: some)
tools/capture_media.py --check docs/media/shots.cfg                             # read it only: no game, no display
```
A Debug build works too (slower, under the sanitizers). `-DPERDIA_MEDIA=ON` is for recording only: a release is never
built with it (`tools/release/package.sh` turns it off). `--jobs N` (default 4) runs that many games at once; their
windows open on the desktop for a few seconds (`PERDIA_DISPLAY` picks the monitor). A game whose folder has
`docs/media/shots.cfg` gets a test, `<id>.shots`, that reads it.

Check a clip with a decoder other than ImageMagick, which shows animated WebP frames wrongly
(`ffmpeg -i x.webp -vf "select=eq(n\,60)" -frames:v 1 frame.png`), and look at every still before committing.

## 5. The engine's README

Decided 2026-12-02 (it replaces the layout of 2026-11-30) and changed 2026-12-04: the engine's README is not a game's
and does not follow the layout above. The two engines (PerDia Engine, lit 3D, and PerDia Arcade Engine, 2D and projected
3D) have READMEs of one layout and one tone, each naming the other as its sibling and saying which kinds of game it is
for. The layout is a showcase, in this order, under the same headings as a game's (`## ▸ Name`): the title block and
the hero clip (one clip, 800 wide, cut from the engine's best footage) and the tech line; the pitch, with the
sibling and the split; **See it** (a few clips and a table of three columns of stills); **What it can do** (one `###`
part for each major capability, each with one clip or still, two to five sentences naming the real headers, and a
"How to use it" line pointing at the guide chapter or the lab that teaches it; a part for a game built on the engine
when there is one); **In the box** (the examples and hosts, the labs by group with a few as stills, the tools, the
test tiers); **Make a game** (the shortest true path and a code taste copied from the repository, marked
`<!-- from: path -->` so the docs check keeps it verbatim); **How it is organised** (the parts and their include rules,
the frame and tick contract, determinism); **Build and run**; **Status and roadmap** (what is solid and what is not,
read from HANDOVER.md and TECH_DEBT.md); **Licence and credits**. A section with nothing true to say is left out. No
numbers about speed unless measured on the reference machine with the engine's own overlay or benchmark and given
with their conditions. [DEVELOPERS.md](../DEVELOPERS.md) holds everything for builders.

**Its media** are the files `docs/media/<name>-*` made by `tools/capture_media.py` from `docs/media/shots-<name>.cfg`,
like a game's (section 4), with these departures, decided 2026-12-04: more than the game budget (about ten clips and
thirty stills, `docs/media` under about 40 MB), because the README shows an engine and not one game; clips encoded
at quality 40 to 50 where the standard says 75, to stay under about 6 MB; the hero is a `join` of parts from several
programs (`exe:`), including programs of another repository (a game built on the engine, with its own build folder
beside this one) and a host program (`args:`, recorded through its own `--rec`). The old intro tool
(`make_intro.py`) is gone: one tool makes all the media. A shots file names the build folders it expects in its header.

What still holds from the standard: HTML tables for stills, alt text on every picture, a caption that starts with a
bold name, and every file in `docs/media/` shown by a page or deleted.

The shots files are `docs/media/shots-<name>.cfg` (`halls`, `labs`, `view`, `showreel`, `new-game`);
`engine.capture_media` reads them all.
