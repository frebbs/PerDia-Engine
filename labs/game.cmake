# =============================================================================
# game.cmake: what the labs add to the build
#
# The engine's CMakeLists.txt includes this file from every game folder it
# builds (PERDIA_GAMES). PerDia Labs is one program of many small labs, one per
# engine feature; each lab is one file, game/lab_<name>.c, found below. See
# labs/README.md and docs/guide/09-engine-work.md ("An engine feature's lab").
# =============================================================================

# The id (the build folder <build>/labs/, the tests' prefix labs.) and the program.
set(PERDIA_GAME_ID labs)
set(PERDIA_GAME_EXE perdia_labs)

# The program's code, relative to this folder: the framework's files here, and
# the labs, which are NOT listed: every game/lab_*.c is a lab (below).
set(PERDIA_GAME_SOURCES
        game/world.c
        game/scene_draw.c
        game/demo_bot.c
        game/backdrop.c
        game/ship.c
        game/howto_pages.c
        game/dev.c
        game/lab.c
        game/labs_run.c
        game/labs_gpu.c
)

# THE LABS. A lab is one file, game/lab_<name>.c, ending in its LAB_DEFINE
# (game/lab.h). This file finds them with a glob, and writes the table that
# names each lab's LabDef (game/lab_table.h) into the build folder. CONFIGURE_DEPENDS
# makes the build check the glob again every time, and run CMake when a lab
# file has appeared or gone: adding a lab touches no list. (The framework's
# files are named lab.c, labs_*.c: not lab_*.c.)
#
# The groups a lab may name (its LAB_DEFINE's group), in the order of the list's headings.
# Each is a ctest of its own, <id>.<group> (tests/test_labs.c): "ctest -R labs.ui".
set(PERDIA_LAB_GROUPS basics ui controls save sound lit world)

file(GLOB lab_files CONFIGURE_DEPENDS RELATIVE ${PERDIA_GAME_DIR} ${PERDIA_GAME_DIR}/game/lab_*.c)
set(lab_names "")
foreach(f ${lab_files})
    get_filename_component(lab_name ${f} NAME_WE)
    string(REGEX REPLACE "^lab_" "" lab_name ${lab_name})
    list(APPEND lab_names ${lab_name})
endforeach()
list(SORT lab_names)                  # alphabetical; HELLO goes first, below
list(REMOVE_ITEM lab_names hello)
list(PREPEND lab_names hello)
set(lab_declarations "")
set(lab_pointers "")
set(lab_count 0)
foreach(lab_name ${lab_names})
    string(APPEND lab_declarations "extern const LabDef lab_def_${lab_name};\n")
    string(APPEND lab_pointers "    &lab_def_${lab_name},\n")
    math(EXPR lab_count "${lab_count} + 1")
    list(APPEND PERDIA_GAME_SOURCES game/lab_${lab_name}.c)
endforeach()
set(group_names "")
set(group_count 0)
foreach(g ${PERDIA_LAB_GROUPS})
    string(APPEND group_names "    \"${g}\",\n")
    math(EXPR group_count "${group_count} + 1")
endforeach()
# file(CONFIGURE) rewrites the file only when its text changes, so a configure that
# found the same labs does not compile the table again.
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${PERDIA_GAME_ID}/generated/lab_table.c CONTENT
"/* Written by CMake (labs/game.cmake): every game/lab_*.c's LabDef, HELLO first and then in alphabetical order, and the groups. */
#include \"game/lab_table.h\"

${lab_declarations}
const LabDef *const LAB_TABLE[] = {
${lab_pointers}};
const int LAB_TABLE_COUNT = ${lab_count};

const char *const LAB_GROUP_NAMES[] = {
${group_names}};
const int LAB_GROUP_COUNT = ${group_count};
" @ONLY)
set(PERDIA_GAME_GENERATED ${CMAKE_CURRENT_BINARY_DIR}/${PERDIA_GAME_ID}/generated/lab_table.c)

# Text files baked into the program (perdia_bake_text): "<file> <C name>" pairs.
# The BAKE TEXT lab shows its file as the array lab_bake_text ("baked/lab_bake_text.h").
# The UI SCREEN lab bakes four interface styles (ui/ui.h: ui_style_parse): the
# three the engine ships as text, and one of the labs' own. The LEVEL TEXT lab
# bakes its level (it reads the copy beside the program first, and watches it).
# The ITEMS lab bakes its recipe file (systems/recipes.h).
set(PERDIA_GAME_BAKE_TEXT
        data/bake_lab.txt lab_bake_text
        ../assets/styles/neon.style lab_style_neon
        ../assets/styles/clean.style lab_style_clean
        data/dusk.style lab_style_dusk
        ../assets/styles/round.style lab_style_round
        data/lab_level.level lab_level_file
        data/lab_items.recipes lab_items_recipes
)

# The labs' own shaders (labs/shaders/), compiled into <build>/labs/shaders/ like
# the engine's: the COMPUTE lab's compute shaders (render/gpu_compute.h), the FFT lab's and NEIGHBOURS'.
set(PERDIA_GAME_SHADERS
        shaders/lab_gray_scott.comp
        shaders/lab_gray_scott_show.comp
        shaders/lab_cloud_points.comp
        shaders/lab_cloud_fill.comp
        shaders/lab_cloud_march.comp
        shaders/lab_fft_fill.comp
        shaders/lab_fft_show.comp
        shaders/lab_neighbours_step.comp
        shaders/lab_gpu_written_sea.comp
        shaders/lab_gpu_written_floats.comp
        shaders/lab_volume_light_orbital.comp
)

# The engine version these labs were last built with (CMakeLists.txt's VERSION).
set(PERDIA_GAME_NEEDS_ENGINE 0.54)

# The tests: tests/test_labs.c with no argument checks the framework (the list, the
# World, the demo, that the groups cover every lab) as <id>.labs; with a group's
# name it plays and replays only that group's labs and runs their own checks:
# <id>.<group>, one ctest each (added below). tests/test_labs_interface.c: the interface's
# sounds and hooks (<id>.labs_interface).
set(PERDIA_GAME_TESTS labs labs_interface)
# The program of a test is named test_<id>_<test> (perdia_add_game).
foreach(g ${PERDIA_LAB_GROUPS})
    add_test(NAME ${PERDIA_GAME_ID}.${g} COMMAND test_${PERDIA_GAME_ID}_labs ${g})
endforeach()

# Every lab, built and run (4 s): the quick tier skips it (ctest label "slow").
set(PERDIA_GAME_SLOW_TESTS labs)

# Views whose pictures are checked against approved ones (<id>.pictures, tests/picture_run.c). The approved
# pictures are test fixtures, kept outside the game's folder with the engine's tests.
set(PERDIA_GAME_PICTURES pictures.cfg)
set(PERDIA_GAME_APPROVED ../tests/approved/labs)

# The tidy target analyses the tests too (tests/*.c), not only game/.
set(PERDIA_GAME_TIDY_TESTS ON)

# `perdia_labs --labs` (game/dev.c) prints the labs headless, one a line: name, group,
# title, tab-separated. The test checks it against the lab files and the groups above.
add_test(NAME ${PERDIA_GAME_ID}.lab_list COMMAND ${Python3_EXECUTABLE} ${PERDIA_GAME_DIR}/tests/check_lab_list.py
         $<TARGET_FILE:${PERDIA_GAME_EXE}> ${PERDIA_GAME_DIR})
