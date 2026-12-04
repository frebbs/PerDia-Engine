# =============================================================================
# tests/check_tuning_override.cmake: a game's value for an engine number wins
#
# The rule of the tuning split (tools/bake_tuning.py): a game's data file may
# give any of the engine's numbers, and its value replaces the default for
# that game. This script bakes a test list whose file sets player_shots (the
# engine's default is 1) to 7, and fails unless the baked header says 7.
# Run by ctest as engine.tuning_override (CMakeLists.txt), in script mode:
#     cmake -DPYTHON=... -DBAKE=... -DLIST=... -DCFG=... -DOUT=...
#           -DENGINE_LIST=... -DENGINE_CFG=... -P check_tuning_override.cmake
# =============================================================================
execute_process(COMMAND ${PYTHON} ${BAKE} ${LIST} ${CFG} ${OUT} ${ENGINE_LIST} ${ENGINE_CFG}
                RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the bake refused a game's value for an engine number:\n${errors}")
endif()
file(READ ${OUT} baked)
if(NOT baked MATCHES "TV\\(player_shots, 7\\)")
    message(FATAL_ERROR "player_shots is not the game's 7 in ${OUT}: the engine's default won")
endif()
if(NOT baked MATCHES "TV\\(first_number, 2\\.5f\\)")
    message(FATAL_ERROR "the game's own number first_number is missing from ${OUT}")
endif()
