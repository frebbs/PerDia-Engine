# K1: what was imported, and where the seam is

> This is the record of K1. The seam described at the end was opened in K2: the layout and the contract as they are now are in
> [ARCHITECTURE.md](../ARCHITECTURE.md).

**Source:** the earlier arcade game the engine grew from (its own repository), at `main` (2026-11-28), copied with `git archive`: `src/`, `tests/`, `tools/`, `CMakeLists.txt`, `.clang-tidy`,
`data/tuning.cfg`, `data/achievements.txt`, `data/groves/`, the shaders and the pinned model licences. **Not imported:** the art, music and
video (`assets/sprites`, `backgrounds`, `groves`, `music`, `video`: hundreds of MB), the game's documents, the media.

**Changes made so far:** the project and executable are named `perdia_sample`; `test_video` and `test_audio` are not built (they check that
game's real assets). Nothing else: the code is that game's. Result: zero warnings, 15 / 15 tests pass, the game starts and plays its demo in
vector graphics (it logs every missing sprite and music file and carries on).

## The layers
| Folder | Job | Game words inside? |
|---|---|---|
| `src/render` | SDL_GPU renderer, post-effects (bloom, CRT), shaders, textures, vector font, neon line drawing | none |
| `src/input` | keyboard and gamepad, actions, rebinding | the list of actions (fire, dash, use...) |
| `src/audio` | mixer, WAV and OGG music, the synth, sound sets | `sfx.h` (the list of sounds), `sound_events.c` (event to sound), `music_stream.h` (the tracks) |
| `src/ui` | menus and toasts | none |
| `src/core` | the app and main loop, the event bus, RNG, paths, snapshots and recording | `events.h` (the event list), parts of `app.c` (music choice, dev scenes, the game start) |
| `src/systems` | save files, key-value files, scores, achievements, stats | `stats.h` (the stat list), `scores` and `save` know the modes, difficulties and craft |
| `src/states` | title, launch, play, pause, settings, access, controls, achievements, high scores, name entry, demo, how to play | `play`, `launch`, `demo`, `howto`, `title` talk to the game |
| `src/game` | **everything of the game**: world, rules, drawing, art ids, tuning list | all of it; the exceptions are `tuning.c`, `particle.c`, `difficulty.c`, `mode.c` |
| `tools` | asset pipeline, tuning and size checks, sfx dump, media capture | `replay.c`, `bake_waves.py`, `grove_layer.py` are the game's |

## The seam (what K2 has to open)
The engine layers include only these game headers (found by reading the includes):
- `core/app.h`: `world.h`, `art.h`, `backdrop.h`, `demo_bot.h`
- `audio/sound_events.c`: `boss.h`, `rewards.h`
- `systems/*` and `states/screens.h`: `difficulty.h`, `mode.h`, `ship.h`
- almost everything: `tuning.h` (the tuned numbers; the list is `game/tuning_list.h`)

and call these game functions: `world_start`, `world_update`, `world_draw`, `world_art_wanted`, `world_hiscore_counts`, `world_set_speed`,
`world_music_intensity`, `world_apply_autofire`, the `world_cheat_*` keys, `art_load / art_stream / art_get / art_release`, `backdrop_draw`,
`demo_bot_input`, `app_music_for_world`, `app_music_wanted`, `ship_def`, `game_mode_name`, `difficulty_profile`.
That list is the contract K2 turns into a real interface plus the manifest headers (events, stats, art, sounds, music, tuning).
