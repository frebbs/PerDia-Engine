# Releasing a game, and its README

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game: packing a Linux release of a finished game,
and the README with its pictures and clips.

## Releasing a game for Linux
A release is a tarball the player unpacks and runs, `<name>-<version>-linux-x86_64.tar.gz`: a launcher script, the
program with its files in `game/`, SDL 3 in `lib/`, the licences and a README. It runs on any x86_64 distribution with
glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 and newer) and a Vulkan driver; when it cannot, it says why and
what to try (`core/startup.h`, `tools/release/launcher.sh`).

1. **`ABOUT.md`** beside `game.cmake`: a paragraph saying what the game is, then its controls (`halls/ABOUT.md` is an
   example). The release's README starts with it and goes on with how to run the game and what each distribution
   needs to install (`tools/release/README.md`); the same text is the GitHub Release's notes.
   **In `game.cmake`** (both optional): `set(PERDIA_GAME_VERSION 1.0.0)` if the game's version is not its top-level
   `project(... VERSION ...)`, and `set(PERDIA_GAME_RELEASE_FILES LICENSE THIRD-PARTY-NOTICES.md assets/LICENSE assets/licenses)`
   for the files and folders of the game's own that travel with it. Each keeps its path from the game's folder
   (`assets/LICENSE` lands at `assets/LICENSE` in the release, beside the top `LICENSE`, not over it); a path outside
   the game's folder, or one that would replace the release's own `README.md`, `VERSION`, `game/`, `lib/`, `licenses/`
   or launcher, stops the configure. Every file the game loads must be in `data/` or an `assets/` folder the build
   copies (`PERDIA_GAME_ASSET_FOLDERS`): the release has what the build folder has beside the program, nothing more.
2. **Try it here:** `tools/release/package.sh <game folder>` (from this folder; `--out` says where) builds, tests and
   packs it, then `tools/release/smoke.sh <tarball>` unpacks it in a fresh folder and runs `--check`. Made here, it needs
   this computer's glibc; the GitHub build is the one to hand out.
3. **On GitHub:** a game in its own repository adds `.github/workflows/release.yml`, with the engine's public repository
   for `<owner>/<repo>`:
   ```yaml
   name: release
   on:
     push:
       tags: ["v*"]
     workflow_dispatch:
   jobs:
     linux:
       uses: <owner>/<repo>/.github/workflows/linux-release.yml@main
       permissions:
         contents: write
       with:
         game: "."
         engine-repository: <owner>/<repo>
         publish: ${{ startsWith(github.ref, 'refs/tags/') }}
   ```
   "Run workflow" on the Actions page builds and tries it (the tarball is in the run's Artifacts); pushing a tag
   `v1.0.0` also publishes it with that tag's Release. A tag with a suffix (`v1.0.0-alpha`) makes a pre-release. The engine is its newest `main` (`engine-ref` names another), and
   the game's `PERDIA_GAME_NEEDS_ENGINE` refuses an older one.
4. **What the player can run:** `./<name>` plays, `./<name> --check` tests the computer (exit code 0: it runs),
   `./<name> --version` prints the game's and the engine's versions. Each run's log is
   `~/.local/state/<name>/last-run.log`.

## The README and its media
Every game's README follows [README_STANDARD.md](../README_STANDARD.md): the same sections in the same order, one hero
clip on top, stills in tables with their captions, and every picture made by one tool from a list of shots.

1. **ABOUT.md first** (the section above): its first paragraph is the README's pitch and its controls paragraph opens the
   README's Controls section, word for word. Change ABOUT.md, then copy.
2. **List the shots** in `docs/media/shots.cfg`:
   ```
   game = mygame                       # the files are docs/media/mygame-<shot>.*
   save = myorg/my-game                # GAME_SAVE_ORG/GAME_SAVE_APP (for profile and save: lines)
   profile = profile                   # optional: docs/media/profile/ holds a made-up save.cfg, scores.cfg...
   clip  gameplay  4  8  PERDIA_SCENE=bot PERDIA_NO_DEMO_LABEL=1
   still title     3
   still launch    2     PERDIA_SCENE=launch
   still how-to-play 2   PERDIA_SCENE=howto
   still achievements 2  PERDIA_SCENE=achievements
   still high-scores 2   PERDIA_SCENE=scores
   pair  sprites-vs-vectors 3 6  PERDIA_SCENE=bot PERDIA_NO_DEMO_LABEL=1 | PERDIA_VECTORS=1
   ```
   Times are seconds of game time; tokens are the run's `PERDIA_` variables (the engine's and the game's own, from its
   `GAME_DEV_SCENE` hook), `save:key=value` lines for the throwaway profile, `crop:`, `still:`, `part` and `exe:` (another
   program of the same build for one run, so a `join` can cut between games; the format is at the top of
   `tools/capture_media.py`). The game's build then has a test, `<id>.shots`, that reads the file. A saved frame takes
   the scene alone: a HUD drawn in the interface's layers (`ui/ui.h` in the clean style) is in a shot only when the
   shot's tokens say so, `PERDIA_SNAP_HUD=ui` (or `show`, `all`: [screens and HUD](05-screens-and-hud.md), "Recording
   with and without the interface"); a HUD drawn in the scene (`ui/hud.h`) is always in it.
3. **Make them:** configure a media build and run the tool (its windows open on the desktop for a few seconds):
   ```sh
   cmake -S . -B build-media -G Ninja -DCMAKE_BUILD_TYPE=Release -DPERDIA_MEDIA=ON && cmake --build build-media
   tools/capture_media.py docs/media/shots.cfg build-media/engine/<id>/<exe>        # --only gameplay,title for some
   ```
   (From a game's own repository the tool is `../perdia-engine/tools/capture_media.py`.) Stills are 1280-wide JPEGs, clips
   800-wide animated WebPs at 30 frames a second (`rec_fps = 25` in the shots file records at 25 instead, exact for a
   GIF, and the clips follow it unless `clip_fps` is set too); each file is checked after it is written. Look at every still, and
   at a clip's frames with ffmpeg rather than ImageMagick.
   **Waiting for the moment.** When the moment worth filming comes after an unknown time (a bonus stage after a
   boss, a guardian's arrival), let the game say when, instead of guessing a start time or playing the wait unseen in a
   scene hook. Name a function in `game/game_info.h`:
   ```c
   #define GAME_SNAP_READY(w) mygame_snap_ready(w)   /* bool mygame_snap_ready(const World *w) */
   ```
   and return true once the World shows it (`return w->phase == PHASE_BONUS;`). It is asked after every frame of a
   snapshot run, only in a Debug or media build; from the first yes, a still's moment and a clip's start count from
   that frame, and nothing before it is saved. A moment that has not come after 120 s starts the run anyway, with a
   line in the log. The hook should be quick and change nothing (it gets a const World). A game's own scene
   variables (`GAME_DEV_SCENE`) are read only with `PERDIA_SCENE` set; `#define GAME_DEV_SCENE_ALWAYS 1` reads them
   without one too (a title screen of the game's own, say: the hook sees the title's World).
4. **Write the README** in the standard's order, with the layouts it shows; refresh the pictures, the clip and
   "What's new" at every milestone.
