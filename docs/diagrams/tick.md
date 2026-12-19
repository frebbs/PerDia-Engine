# One tick

The rules run 60 times a second with a fixed `dt` (`states/play.c`, `play_update`; the demo screen does the same, its input coming from the bot). `world_update` reads the input and the World, changes the World and queues events; it never draws,
plays a sound, reads a file or allocates. The App then hands the events to the listeners subscribed in `core/app.c`.

```mermaid
sequenceDiagram
    participant In as input/input.h
    participant Play as states/play.c
    participant W as world_update (the game)
    participant Bus as core/events.c (event bus)
    participant L as listeners
    In->>Play: Input (actions, axes, mouse) for this tick
    Play->>Play: world_set_speed, players_tick (each player's agent fills its Input; the person's adds autofire)
    Play->>W: world_update(world, inputs, players, dt)
    W->>W: events_clear, move, collide, score (systems/run.h)
    W->>W: events_push(GameEvent) for what happened
    Play->>Bus: app_dispatch_events
    Bus->>L: sound_events_listener (game/sounds.def)
    Bus->>L: achievements_listener (data/achievements.txt)
    Bus->>L: stats_listener (game/stats.def)
    Bus->>L: ships_listener (ship_unlocked_by)
    Play->>Play: music and its intensity (world_music_intensity)
```

Because the World is a pure function of the seed and the inputs, the tests run it headless and a demo replays; see
[the files of a game, and how a tick works](../guide/02-files-and-tick.md).
