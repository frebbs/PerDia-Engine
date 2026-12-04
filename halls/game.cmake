# =============================================================================
# halls/game.cmake: what PERDIA HALLS adds to the build
#
# The engine's CMakeLists.txt includes this file from every game folder it
# builds (PERDIA_GAMES). PerDia Halls is the engine's example of the 3D WORLD
# ENGINE: a short first-person walk through brush rooms and a courtyard, with
# a locked door and its key, pickups, explosive barrels, walkers and trees,
# lit by render3d/depth3d.h. See docs/guide/3d-world-toolset.md.
# =============================================================================

set(PERDIA_GAME_ID halls)
set(PERDIA_GAME_EXE perdia_halls)

set(PERDIA_GAME_SOURCES
        game/world.c
        game/combat.c
        game/level.c
        game/world_draw.c
        game/scene_draw.c
        game/depth_demo.c
        game/lights_demo.c
        game/water_demo.c
        game/hud_draw.c
        game/demo_bot.c
        game/dev.c
        game/backdrop.c
        game/ship.c
        game/howto_pages.c
)

# The oldest engine version this game builds with: the world toolset
# (render3d/props3d.h, systems/doors3d.h, pickups3d.h, hazards3d.h,
# walker3d.h) comes with the version after 0.27.
set(PERDIA_GAME_NEEDS_ENGINE 0.28)

# The game's own tests (tests/test_<name>.c in this folder).
set(PERDIA_GAME_TESTS halls)

# The tidy target analyses this game's tests too (tests/*.c), not only game/.
set(PERDIA_GAME_TIDY_TESTS ON)
