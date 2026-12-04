# Making a new game

[`tools/new_game.py`](../../tools/new_game.py) makes a new game's repository from the starter (`starter/`, a blank start: one shape moving round an empty field, with the
engine's menus round it): it copies the starter's game folder with the new names, writes the files a game repository has
round it (and the Claude Code subagents in `.claude/agents/`), and starts a git repository. The new game then builds on the
engine found beside it (or at `--engine`), as the games in their own repositories do.

```mermaid
flowchart LR
    name["a name"] --> script["tools/new_game.py 'My Game'"]
    starter["starter/: starter.cfg, game.cmake, game/, data/, tests/, ABOUT.md"] --> script
    script --> repo["../my-game: game.cmake, game/, data/, tests/ with the new id, exe, names and save folder"]
    script --> files["CMakeLists.txt, CMakePresets.json, .gitignore, CLAUDE.md, .claude/agents/, HANDOVER.md, README, CHANGELOG, DESIGN, TECH_DEBT, ENGINE_CANDIDATES"]
    script --> git["git init<br/>(skipped with<br/>--no-git)"]
    repo --> build["cmake -S . -B build<br/>cmake --build build<br/>ctest --test-dir build"]
    files --> build
    build --> design["design in conversation:<br/>2D or 3D, written in DESIGN.md"]
    design --> next["build from the starter,<br/>borrowing from the closest example and its cookbook"]
```

The starter's `starter.cfg` names its id, executable, names and save folder; the script replaces each of those
words wherever it stands for that thing and renames paths holding the id. Steps by hand, and the build model, are in
[starting a game](../guide/01-start.md).
