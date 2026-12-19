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
        game/world_desc.c
        game/combat.c
        game/respond.c
        game/level.c
        game/level_text.c
        game/world_draw.c
        game/scene_draw.c
        game/depth_demo.c
        game/lights_demo.c
        game/probes.c
        game/water_demo.c
        game/hud_draw.c
        game/demo_bot.c
        game/playtest.c
        game/dev.c
        game/backdrop.c
        game/ship.c
        game/howto_pages.c
)

# The level's living parts as text (data/halls.level), baked into the program:
# game/level_text.c reads the array halls_level_file ("baked/halls_level_file.h").
set(PERDIA_GAME_BAKE_TEXT
        data/halls.level halls_level_file
)

# The oldest engine version this game builds with: the world toolset
# (render3d/props3d.h, systems/doors3d.h, pickups3d.h, hazards3d.h,
# walker3d.h) comes with the version after 0.27.
set(PERDIA_GAME_NEEDS_ENGINE 0.28)

# The game's own tests (tests/test_<name>.c in this folder).
set(PERDIA_GAME_TESTS halls playtest)
# The playtests play minutes of the halls (about 7 s in a Debug build): the quick tier skips them (ctest label "slow").
set(PERDIA_GAME_SLOW_TESTS playtest)

# The playtest command as a person or an agent runs it (core/playtest.h): two
# short runs of the seeker towards the exit, their reports and tapes written;
# then one of the tapes replayed by the command, its fingerprint compared.
set(halls_playtest_out ${CMAKE_BINARY_DIR}/halls/playtest_smoke)
add_test(NAME ${PERDIA_GAME_ID}.playtest_command
         COMMAND ${PERDIA_GAME_EXE} --playtest --level halls --goal exit --agent seeker --seeds 2 --seconds 40 --out ${halls_playtest_out})
add_test(NAME ${PERDIA_GAME_ID}.replay_command COMMAND ${PERDIA_GAME_EXE} --replay ${halls_playtest_out}/exit-seeker-2.tape)
set_tests_properties(${PERDIA_GAME_ID}.playtest_command PROPERTIES FIXTURES_SETUP halls_playtest_tapes)
set_tests_properties(${PERDIA_GAME_ID}.replay_command PROPERTIES FIXTURES_REQUIRED halls_playtest_tapes)

# Views whose pictures are checked against approved ones (<id>.pictures, tests/picture_run.c). The approved
# pictures are test fixtures, kept outside the game's folder with the engine's tests.
set(PERDIA_GAME_PICTURES pictures.cfg)
set(PERDIA_GAME_APPROVED ../tests/approved/halls)

# The tidy target analyses this game's tests too (tests/*.c), not only game/.
set(PERDIA_GAME_TIDY_TESTS ON)
