# Diagrams

Pictures of how PerDia Engine fits together, drawn in [Mermaid](https://mermaid.js.org/): GitLab and GitHub show them as
diagrams, and the source is plain text a person or a program can read. Each page has a few lines saying what the picture
shows and where the code is. [The guide's contents](../MAKING_A_GAME.md) and [ARCHITECTURE.md](../../ARCHITECTURE.md)
link here.

| Diagram | What it shows |
|---|---|
| [The layers](layers.md) | the folders of `src/` and which may include which |
| [The parts](parts.md) | the engine as parts (core, 2d, 3d, first-person part) and which game uses which |
| [A game and the engine](contract.md) | the contract: the lists and hooks a game supplies, what the engine calls |
| [One tick](tick.md) | input, `world_update`, events, and the listeners (sounds, stats, achievements, craft) |
| [One frame](frame.md) | `world_draw`: the 2D batch, the projected path, the depth path, post effects, the HUD |
| [The three drawing paths](drawing-paths.md) | 2D, projected and depth side by side |
| [Making a new game](new-game.md) | `tools/new_game.py`, the starter, a new repository |
