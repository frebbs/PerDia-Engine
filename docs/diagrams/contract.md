# A game and the engine

What a game supplies and what the engine calls (ARCHITECTURE.md, "The contract"). The **lists** are headers the engine
includes when it is compiled with the game; the **World** is the game's state and rules, called by the play and demo
screens; the **hooks** are optional functions a game names in `game/game_info.h`.

```mermaid
flowchart LR
    subgraph game["the game's folder"]
        lists["lists: game_info.h, tuning_list.h, events.def, sounds.def, stats.def, art.def, modes.def, optional actions.def, settings.def, sfx.def, music.def"]
        data["data/tuning.cfg, data/achievements.txt"]
        world["world.h / world.c: World, world_start, world_update, world_draw, world_set_speed..."]
        others["ship.h, demo_bot.h, backdrop.h, howto_pages.c"]
        hooks["hooks in game_info.h: GAME_MOUSE_LOOK, GAME_FRAME_INPUT, GAME_APPLY_SETTINGS, GAME_UI_THEME, GAME_SCREEN_LAYOUT, GAME_SCREEN_DRAW, GAME_SCREEN_ROW_DRAW, GAME_SCREEN_TICK, GAME_GPU_SHUTDOWN, GAME_DEV_SCENE..."]
    end
    subgraph engine["the engine (src/), compiled with the game"]
        build["the build: bake_tuning.py, include path src, game, src/defaults"]
        app["core/app.c: the App, the event bus (core/events.c)"]
        others_eng["other engine files: states/play.c, ui/theme.c, core/bench.c..."]
        play["states/play.c, states/demo.c"]
        screens["the other screens, each a table of parts (ui/screen_layout.h): title, launch, pause, settings, accessibility, controls, how to play, scores, achievements, name entry"]
        listeners["listeners: sounds, achievements, stats, craft unlocks"]
    end
    lists --> build
    data --> build
    play -- "world_start, world_update, world_draw" --> world
    play -- "demo_bot_input (demo)" --> others
    screens -- "ship_def, ship_draw, game_howto_pages, backdrop_draw" --> others
    screens -- "GAME_SCREEN_LAYOUT (the screen's table, each time it opens), GAME_SCREEN_DRAW (a part of the game's own), GAME_SCREEN_ROW_DRAW (a menu row's words), GAME_SCREEN_TICK (a screen's own sounds, each tick), if named" --> hooks
    app -- "GAME_MOUSE_LOOK, GAME_APPLY_SETTINGS, GAME_GPU_SHUTDOWN, GAME_DEV_SCENE... if named" --> hooks
    others_eng -- "GAME_FRAME_INPUT, GAME_UI_THEME, GAME_BENCH_FRAME... if named" --> hooks
    world -- "events (its EventQueue, read by app_dispatch_events)" --> app
    app --> listeners
```

The engine never names a game: its words come from the lists (`engine.words` checks). A list a game leaves out comes
from `src/defaults/game/`. The two screen hooks go through `core/app_front.c` (`app_screen_layout`,
`app_screen_draw_part`): the first is handed every screen's default table, filled, so it looks at which screen it
is; a game naming neither has every screen as it was.
