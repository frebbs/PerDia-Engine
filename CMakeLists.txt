# =============================================================================
# CMakeLists.txt: build description for PerDia Engine and the games built with it
#
# CMake doesn't compile anything itself. It generates build files (Ninja
# files) that do the compiling. CLion reads this file directly, so the
# targets and build types below appear in CLion's run configurations.
# =============================================================================

# 3.26: the first CMake with "cmake -E copy_directory_if_different", which copies
# each game's data and assets beside its program (perdia_add_game below). An
# older CMake would configure and then fail at that copy, so it is refused here.
cmake_minimum_required(VERSION 3.26)

# VERSION is the ENGINE's version. A game names the one it needs
# (PERDIA_GAME_NEEDS_ENGINE in its game.cmake): a newer one than this stops the
# configure (perdia_add_game). CHANGELOG.md says what each version changed for
# a game.
project(PerDiaEngine
        VERSION 0.192
        DESCRIPTION "An engine for building worlds and games in code"
        LANGUAGES C)

# --- ccache ----------------------------------------------------------------
# A compiler cache makes a second build of the same code almost free (a branch
# switch, a clean build folder). Used when the machine has it; a machine
# without ccache builds as before. -DPERDIA_CCACHE=OFF turns it off. It is set
# here, before any target exists, so a game built through this file (its own
# repository adds the engine as a subdirectory) is compiled through it too.
option(PERDIA_CCACHE "Use ccache, when it is installed" ON)
if(PERDIA_CCACHE AND NOT CMAKE_C_COMPILER_LAUNCHER)
    find_program(PERDIA_CCACHE_PROGRAM ccache)
    if(PERDIA_CCACHE_PROGRAM)
        set(CMAKE_C_COMPILER_LAUNCHER ${PERDIA_CCACHE_PROGRAM})
    endif()
endif()

# --- Language standard -------------------------------------------------------
# C17 is a stable, widely supported C standard. "EXTENSIONS OFF" means plain
# -std=c17 rather than -std=gnu17, which keeps us honest about portable C.
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Writes compile_commands.json, which clang-tidy and clangd use to understand
# the code.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to a Debug build when none is chosen (CLion normally picks one for us).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# --- Dependencies ------------------------------------------------------------
# SDL3 is installed system-wide and ships a CMake config file, so
# find_package can locate it. Python runs the build's own tools; glslc (from
# shaderc) compiles the shaders, or glslangValidator (from glslang) where
# there is no glslc (Ubuntu 22.04, which builds the releases: tools/release/).
#
# On macOS, tools/setup_macos.sh builds SDL3, glslangValidator and shadercross
# into one folder (docs/BUILDING_ON_MACOS.md). Searching it by default means
# the build needs no settings, from a terminal or from an IDE such as CLion,
# which runs CMake without the shell's PATH. Another folder: -DPERDIA_DEPS_DIR=.
# find_package and find_program both search the CMAKE_PREFIX_PATH folders
# (find_program in their bin/).
if(APPLE)
    set(PERDIA_DEPS_DIR "$ENV{HOME}/.local/perdia-deps" CACHE PATH "Where tools/setup_macos.sh put SDL3 and the shader tools")
    if(EXISTS "${PERDIA_DEPS_DIR}")
        list(APPEND CMAKE_PREFIX_PATH "${PERDIA_DEPS_DIR}")
    endif()
endif()
find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3-shared)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(GLSLC glslc)
if(GLSLC)
    set(PERDIA_SHADER_COMPILER ${GLSLC})
else()
    find_program(GLSLANG_VALIDATOR glslangValidator)
    if(NOT GLSLANG_VALIDATOR)
        message(FATAL_ERROR "No shader compiler: install glslc (package shaderc or glslc) or glslangValidator (glslang).")
    endif()
    set(PERDIA_SHADER_COMPILER ${GLSLANG_VALIDATOR} -V)   # -V: compile to SPIR-V for Vulkan
endif()
# Kept where perdia_add_shader finds it when it is called from another
# folder's CMakeLists (a host's project that includes the engine: a variable
# belongs to the folder that set it, a GLOBAL property to the whole build).
set_property(GLOBAL PROPERTY PERDIA_SHADER_COMPILER ${PERDIA_SHADER_COMPILER})

# macOS has no Vulkan: SDL_GPU draws through Metal there, and Metal reads
# Metal Shading Language (MSL), not SPIR-V. So on Apple every SPIR-V file is
# also translated to MSL (<name>.msl beside <name>.spv) by shadercross, the
# command-line tool of SDL_shadercross, which numbers the resources the way
# SDL_GPU's Metal backend expects. render/shader.c loads the .msl when the
# GPU device takes MSL and not SPIR-V.
if(APPLE)
    find_program(PERDIA_SHADERCROSS shadercross)
    if(NOT PERDIA_SHADERCROSS)
        message(FATAL_ERROR "No shadercross: build SDL_shadercross (github.com/libsdl-org/SDL_shadercross) and put its 'shadercross' on the PATH or CMAKE_PREFIX_PATH.")
    endif()
endif()

# perdia_add_shader(<GLSL source> <.spv output> <comment> <outputs var> [extra dependencies...])
# One custom command that compiles <source> to SPIR-V and, on Apple, translates
# that to MSL. Sets <outputs var> to the files made (the .spv, and the .msl on
# Apple), for the caller's target to depend on and copy. The stage comes from
# the source's ending: .vert a vertex shader, .comp a compute shader (a GPU
# program that draws nothing: render/gpu_compute.h), anything else (.frag) a
# fragment shader. The engine's shader folder is an include path of every
# shader, the engine's, a game's and a host's: '#include "engine_neighbours.glsl"'
# finds the engine's GLSL include files (PERDIA_SHADER_INCLUDES) by name, and
# a change to one of them recompiles every shader. The including shader's own
# folder is searched first: a game's or a host's file named engine_*.glsl
# would shadow the engine's (the engine_ names are the engine's).
function(perdia_add_shader source spv comment outputs_var)
    set(outputs ${spv})
    set(engine_shader_dir ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/assets/shaders)
    get_property(engine_includes GLOBAL PROPERTY PERDIA_SHADER_INCLUDE_PATHS)
    set(msl_command "")
    if(APPLE)
        string(REGEX REPLACE "\\.spv$" ".msl" msl ${spv})
        if(spv MATCHES "\\.vert\\.spv$")
            set(stage vertex)
        elseif(spv MATCHES "\\.comp\\.spv$")
            set(stage compute)
        else()
            set(stage fragment)
        endif()
        set(msl_command COMMAND ${PERDIA_SHADERCROSS} ${spv} -s SPIRV -d MSL -t ${stage} --msl-version 2.1.0 -o ${msl})
        list(APPEND outputs ${msl})
    endif()
    get_filename_component(spv_dir ${spv} DIRECTORY)
    get_property(compiler GLOBAL PROPERTY PERDIA_SHADER_COMPILER)
    # A custom command reruns only when its DEPENDS file changes, so editing
    # a shader triggers a recompile on the next build.
    add_custom_command(
            OUTPUT  ${outputs}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${spv_dir}
            COMMAND ${compiler} -I${engine_shader_dir} ${source} -o ${spv}
            ${msl_command}
            DEPENDS ${source} ${engine_includes} ${ARGN}
            COMMENT "${comment}"
            VERBATIM)
    set(${outputs_var} ${outputs} PARENT_SCOPE)
endfunction()

# --- Which games -------------------------------------------------------------
# The engine is compiled TOGETHER WITH A GAME: the game supplies its lists
# (events, stats, sounds, tuning, art) as header files the engine includes,
# so there is no ready-made engine library, only "the engine built for this
# game". PERDIA_GAMES lists the game folders to build, each with its own copy:
# by default the halls example (3D on foot, the lit depth pass) and the labs
# (one small world per engine feature): what an engine change is tried in.
# The starter that tools/new_game.py copies is built by the gate,
# tools/check_games.sh, or by naming it. Another game is added or built alone
# by naming its folder:
#     cmake -S . -B build -DPERDIA_GAMES="halls;/path/to/mygame"
# A game folder holds game.cmake (its id, its executable's name, its source
# list), game/ (its code and manifest headers) and data/ (tuning.cfg,
# achievements.txt). Everything a game needs at run time lands in
# <build>/<id>/, next to its executable. A game that links code which is not the
# engine's names it in game.cmake: PERDIA_GAME_LIBRARY_DIRS (folders of CMake
# projects, built with the game), PERDIA_GAME_LIBRARIES (the targets, or built
# libraries, its program and tests link), PERDIA_GAME_INCLUDE_DIRS (more headers)
# and PERDIA_GAME_LIBRARY_NEEDS (a version asked of a folder); see
# perdia_outside_dir below. The engine's own libraries link none of them.
# (The gate, tools/check_games.sh, names every folder of this repository in its
# own 'games' line: a game folder added to or taken from the repository is
# changed there too.) Decided 2026-12-03: two folders, not seven, so a change
# builds the engine twice, not seven times (2026-12-04: halls and labs, after the
# 2D and projected examples left).
set(PERDIA_GAMES "halls;labs" CACHE STRING "The game folders to build (relative to this folder, or absolute)")

# --- Which tests -------------------------------------------------------------
# PERDIA_TESTS says how much of the test suite is built and run (decided
# 2026-12-03: building every test with every game made each change slow):
#   game    a game's own tests, its size limits and its tuning file's bake;
#           no engine test. The default in a game's own repository (the
#           engine added with add_subdirectory): working on a game does not
#           build the engine's 66 test programs.
#   engine  as game, plus the engine's tests, built with the FIRST game of
#           PERDIA_GAMES only, and the quick checks of the repository (docs,
#           reference, parts, words, tuning). The default in the engine's own
#           build: the short check of a change.
#   full    everything: the engine's tests that read a game's lists for
#           EVERY game (PERDIA_ENGINE_TESTS_PER_GAME), and the slow checks
#           that configure or compile a project of their own (engine.new_game,
#           engine.optional_lists, engine.needs_engine_refuses,
#           engine.bake_text). For the gate, tools/check_games.sh, and a
#           release, tools/release/package.sh, which both set it.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(perdia_tests_default engine)
else()
    set(perdia_tests_default game)
endif()
set(PERDIA_TESTS ${perdia_tests_default} CACHE STRING "How many tests to build: game, engine or full")
set_property(CACHE PERDIA_TESTS PROPERTY STRINGS game engine full)
if(NOT PERDIA_TESTS MATCHES "^(game|engine|full)$")
    message(FATAL_ERROR "PERDIA_TESTS is '${PERDIA_TESTS}': it is game, engine or full")
endif()
set(PERDIA_ENGINE_CHECKS OFF)     # the engine's own tests and checks are built
set(PERDIA_SLOW_CHECKS OFF)       # ... and the slow ones, and the per-game ones with every game
if(NOT PERDIA_TESTS STREQUAL "game")
    set(PERDIA_ENGINE_CHECKS ON)
endif()
if(PERDIA_TESTS STREQUAL "full")
    set(PERDIA_SLOW_CHECKS ON)
endif()

# --- The engine's sources, by part ---------------------------------------------
# The engine is cut into four PARTS, each a list of files below. A part may use
# (include the headers of) only the parts it names as "needs"; tools/check_parts.py
# (ctest engine.parts) reads these lists and every #include in src/ and fails when a
# file reaches into a part it does not need, or when a file in src/ is in no list
# (or in two). So a NEW engine file goes into exactly one of these lists: the .c
# (compiled) and its .h (only listed: CMake knows a header is not compiled, and
# the check needs to know its part). ARCHITECTURE.md ("Parts") has the table.
#
# The parts are SOURCE LISTS, not folders: a header keeps its path
# (#include "physics/tilemap.h"), whatever part it is in. Today every game is
# still compiled with ALL four parts (PERDIA_ENGINE_SOURCES below is their union);
# the linker leaves out what a game never calls.
#
# A CMake list is one string with ';' between the items; set(NAME a b c)
# makes one, and ${NAME} pastes it where it is used.

# core: the arcade shell every game needs. The App and its loop, input, sound,
# the save file and the other systems, the screens round the game, the menus,
# the renderer and the drawing every game does (neon lines, the font, art,
# particles). Needs: nothing but itself. (physics/wrap.h, the wrapping world's
# maths, is here because both 2d and 3d use it; render3d/math3d.h, the Vec3
# maths, because wrap.h's two Vec3 forms need it: header-only arithmetic that
# includes nothing but core/math.h, so a 2D game pays nothing for it.)
set(PERDIA_ENGINE_PART_CORE
        src/core/app.c src/core/app_dev.c src/core/app_hooks.c src/core/rng.c src/core/snap.c src/core/bench.c src/core/events.c src/core/paths.c src/core/startup.c src/core/tuning.c src/core/game_mode.c src/core/difficulty.c src/core/noise.c src/core/noise3d.c src/core/pacing.c
        src/core/heapcount.c src/core/heapcount.h src/core/bench_soak.c src/core/budget.c src/core/budget.h src/core/sort.c src/core/sort.h
        src/core/host.c src/core/host_input.c src/core/host.h src/core/startup_fail.c
        src/core/host_settings.c src/core/host_settings.h src/ui/ui_settings.c src/ui/ui_settings.h
        src/core/jobs.c src/core/jobs.h
        src/core/filewatch.c src/core/filewatch.h
        src/core/app.h src/core/bench.h src/core/config.h src/core/difficulty.h src/core/events.h src/core/game_mode.h src/core/hash.h src/core/math.h src/core/noise.h src/core/noise3d.h src/core/paths.h src/core/rng.h src/core/snap.h
        src/core/startup.h src/core/tuning.h src/core/tuning_engine_list.h src/core/words.h src/core/pacing.h
        src/input/input.c src/input/actions.c src/input/input.h src/input/agent.c src/input/agent.h src/core/players.c src/core/players.h
        src/input/tape_file.c src/input/tape_file.h src/core/playtest.c src/core/playtest_report.c src/core/playtest_command.c src/core/playtest.h
        src/core/app_tape.c src/core/app_tape.h
        src/audio/sfx.c src/audio/audio.c src/audio/stb_vorbis_impl.c src/audio/wav.c src/audio/sound_events.c
        src/audio/audio.h src/audio/music_list.h src/audio/sfx.h src/audio/sfx_internal.h src/audio/sound_events.h src/audio/wav.h
        src/audio/audio_out.h src/audio/duck.c src/audio/duck.h src/audio/narration.c src/audio/narration.h src/audio/host_audio.c src/audio/host_audio.h
        src/audio/mixer.c src/audio/mixer_voices.c src/audio/mixer.h src/audio/mixer_music.c src/audio/mixer_music.h
        src/audio/music_file.c src/audio/music_file.h src/audio/music_synth.c src/audio/music_synth.h
        src/systems/kvfile.c src/systems/kvfile_pref.c src/systems/kvfile.h src/systems/save.c src/systems/save.h src/systems/rack.c src/systems/rack.h src/systems/worldchanges.c src/systems/worldchanges.h src/systems/run.c src/systems/run.h
        src/systems/achievements.c src/systems/achievements.h src/systems/stats.c src/systems/stats.h src/systems/scores.c src/systems/scores.h src/systems/lineparse.c src/systems/lineparse.h
        src/systems/items.c src/systems/items.h src/systems/recipes.c src/systems/recipes_read.c src/systems/recipes.h
        src/ui/item_screen.c src/ui/item_screen_input.c src/ui/item_screen.h src/ui/item_draw.c src/ui/item_draw.h src/ui/hotbar.c src/ui/hotbar.h
        src/states/state.c src/states/title.c src/states/launch.c src/states/name_entry.c src/states/hiscores.c src/states/slots.c src/states/howto.c src/states/play.c src/states/pause.c src/states/settings.c
        src/states/achievements.c src/states/controls.c src/states/access.c src/states/demo.c src/states/state.h src/states/screens.h src/states/howto.h
        src/states/play_back.c src/states/play_back.h
        src/states/launch_lines.c src/states/launch_lines.h
        src/states/screen_draw.c src/states/screen_draw.h src/states/screen_tables.h
        src/ui/menu.c src/ui/menu.h src/ui/toast.c src/ui/toast.h src/ui/theme.c src/ui/theme.h src/ui/hud.c src/ui/hud.h src/ui/hud_parts.c src/ui/hud_parts.h src/ui/inventory.c src/ui/inventory.h src/ui/speech.c src/ui/speech.h src/ui/perf_overlay.c src/ui/perf_overlay.h
        src/render/shader.c src/render/texture.c src/render/renderer.c src/render/renderer_collect.c src/render/renderer_timing.c src/render/postfx.c src/render/neon.c src/render/font.c src/render/art.c src/render/shake.c
        src/render/backdrop_lights.c src/render/particle.c src/render/shader.h src/render/texture.h src/render/renderer.h src/render/postfx.h src/render/neon.h src/render/font.h src/render/art.h
        src/render/shake.h src/render/backdrop_lights.h src/render/particle.h src/render/color.h
        src/render/gpu_ledger.c src/render/gpu_ledger.h src/render/gpu_budget.c src/render/gpu_budget.h
        src/render/gpu_staging.c src/render/gpu_staging.h
        src/render/gpu_compute.c src/render/gpu_compute.h
        src/core/fft.c src/core/fft.h src/core/poisson.c src/core/poisson.h
        src/render/gpu_fft.c src/render/gpu_fft_check.c src/render/gpu_fft.h src/render/gpu_poisson.c src/render/gpu_poisson.h
        src/core/prefix_sum.c src/core/prefix_sum.h src/core/neighbours.c src/core/neighbours.h
        src/render/gpu_scan.c src/render/gpu_scan.h src/render/gpu_neighbours.c src/render/gpu_neighbours_check.c src/render/gpu_neighbours.h
        src/physics/wrap.h src/render3d/math3d.h src/render3d/dvec3.h
        src/render/uiview.c src/render/uiview.h
        src/render/renderer_scale.c src/render/layer.c src/render/layer.h src/render/renderer_capture.c
        src/input/pointer_stick.c src/input/pointer_stick.h
        src/systems/route.c src/systems/route.h
        src/systems/slots.c src/systems/slots.h
        src/systems/snapshot.c src/systems/snapshot.h
        src/systems/effects.c src/systems/effects.h
        src/render/vecfont.c src/render/vecfont.h src/render/vecfont_glyphs.c src/render/vecfont_glyphs.h src/render/vecfont_glyphs_round.c
        src/systems/script.c src/systems/script_parse.c src/systems/script.h
        src/ui/dialogue.c src/ui/dialogue_draw.c src/ui/dialogue.h
        src/core/app_front.c src/ui/front_menu.c src/ui/front_menu.h src/core/project.c src/core/project.h
        src/ui/slot_list.c src/ui/slot_list_draw.c src/ui/slot_list.h
        src/ui/screen_layout.c src/ui/screen_layout_draw.c src/ui/screen_layout.h src/ui/title_layout.c src/ui/title_layout.h
        src/systems/journal.c src/systems/journal.h src/ui/journal_draw.c src/ui/journal_draw.h
        src/systems/gltf_write.c src/systems/gltf_write_json.c src/systems/gltf_write.h src/systems/gltf_write_internal.h
        src/systems/gltf_read.c src/systems/gltf_read_skin.c src/systems/gltf_read_morph.c src/systems/gltf_read.h src/systems/gltf_read_internal.h src/systems/cgltf_impl.c
        src/systems/gltf_samples.c src/systems/gltf_samples.h src/systems/gltf_pose.c src/systems/gltf_pose.h
        src/systems/gltf_samples_figure.c src/systems/gltf_samples_face.c src/systems/ik2.c src/systems/ik2.h
        src/systems/gltf_read_material.c src/systems/gltf_samples_materials.c
        src/systems/gltf_layers.c src/systems/gltf_layers.h src/systems/gltf_ik.c src/systems/gltf_ik.h src/systems/gltf_anim.c src/systems/gltf_anim.h
        src/systems/cityplan.c src/systems/cityplan_roads.c src/systems/cityplan_lots.c src/systems/cityplan_graph.c src/systems/cityplan.h src/systems/cityplan_internal.h
        src/systems/traffic.c src/systems/traffic_cars.c src/systems/traffic_people.c src/systems/traffic.h src/systems/traffic_internal.h
        src/core/png_write.c src/core/png_write.h src/core/png_read.c src/core/png_read.h
        src/core/picture_check.c src/core/picture_check.h
        src/render/sdffont.c src/render/sdffont_gpu.c src/render/sdffont.h src/render/sdffont_baked.h
        src/render/renderer_patch.c src/render/renderer_patch.h
        src/ui/ui.c src/ui/ui_layout.c src/ui/ui_style.c src/ui/ui_pieces.c src/ui/ui_act.c src/ui/ui_input_host.c src/ui/ui_input_actions.c src/ui/ui.h src/ui/ui_internal.h
        src/ui/ui_number.c src/ui/ui_number.h
        src/ui/ui_style_file.c src/ui/ui_text.c src/ui/ui_scroll.c src/ui/ui_scroll.h src/ui/ui_pin.c src/render/sdffont_wrap.c
        src/ui/ui_backdrop.c src/ui/ui_backdrop.h src/ui/ui_screen.c src/ui/ui_screen.h
        src/ui/ui_keys.c src/ui/ui_keys.h
        src/ui/ui_drag.c src/ui/ui_drag_sort.c src/ui/ui_drag_logic.c src/ui/ui_drag.h src/ui/ui_drag_internal.h
        src/ui/ui_graph.c src/ui/ui_graph.h
        src/ui/ui_teach.c src/ui/ui_teach.h
        src/render/formula.h src/render/formula_internal.h src/render/formula_parse.c src/render/formula_box.c
        src/render/formula_layout.c src/render/formula_draw.c
        src/ui/ui_formula.c src/ui/ui_formula.h
        src/audio/narration_name.c src/audio/narration_name.h src/audio/transcript.c src/audio/transcript.h
        src/audio/voice_pace.c src/audio/voice_pace.h src/audio/tone_note.c src/audio/tone_note.h
        src/audio/sound3d.c src/audio/sound3d.h src/audio/reverb.c src/audio/reverb.h src/audio/audio3d.c src/audio/audio3d.h
        src/ui/ui_names.c src/ui/ui_names.h
        src/core/describe.c src/core/describe.h src/core/dump.c src/core/dump_diff.c src/core/dump.h src/core/why.c src/core/why.h
        src/core/world_open.c src/core/world_open.h
        src/systems/dayclock.c src/systems/dayclock.h src/systems/daylight.c src/systems/daylight.h
        src/systems/spawn3d.c src/systems/spawn3d_try.c src/systems/spawn3d.h src/systems/spawn3d_internal.h
        src/core/compress.c src/core/compress.h src/core/lz4_impl.c
        src/systems/savefs.c src/systems/savefs.h src/systems/binfile.c src/systems/binfile.h src/systems/chunk_sample.c src/systems/chunk_sample.h
        src/systems/regions.c src/systems/regions_file.c src/systems/regions_compact.c src/systems/regions.h src/systems/regions_internal.h
        src/systems/chunkstore.c src/systems/chunkstore.h
        src/systems/worldrec.c src/systems/worldrec_decode.c src/systems/worldrec.h src/systems/worldrec_internal.h
)
# Two files of core are compiled into each PROGRAM (the game, each test, each
# tool), not into the library: main.c (the game's main) and
# sanitizer_suppressions.c (see add_executable below for why). They are named
# where the programs are made; this list only gives them their part.
set(PERDIA_ENGINE_PART_CORE_PROGRAM
        src/main.c src/core/sanitizer_suppressions.c
)

# 2d: worlds seen flat, from the side or from above. Land with gravity and its
# generator, solid blocks, tile maps, generated rooms, flow fields, spreading
# cells, walls of cells, 2D shots and aiming; a 2D camera, vector shapes,
# parallax hills, a star field, video clips from an atlas; a tile map's minimap
# for the HUD (ui/tilemap_minimap); people who keep a schedule round the walls
# (systems/people2d.h). Needs: core.
set(PERDIA_ENGINE_PART_2D
        src/physics/ground.c src/physics/ground.h src/physics/landgen.c src/physics/landgen.h src/physics/blocks.c src/physics/blocks.h src/physics/tilemap.c src/physics/tilemap.h src/physics/flow.c src/physics/flow.h
        src/physics/mapgen.c src/physics/mapgen.h src/physics/spread.c src/physics/spread.h src/physics/cellwall.c src/physics/cellwall.h src/physics/shots2d.c src/physics/shots2d.h src/physics/aim2d.h
        src/render/camera.c src/render/camera.h src/render/shape.c src/render/shape.h src/render/parallax.c src/render/parallax.h src/render/starfield.c src/render/starfield.h src/render/atlas_clip.c src/render/atlas_clip.h
        src/physics/poly2d.c src/physics/poly2d.h
        src/render/eyeview.c src/render/eyeview_draw.c src/render/eyeview.h
        src/render/fog2d.c src/render/fog2d.h
        src/render/uiview2d.c src/render/uiview2d.h
        src/ui/tilemap_minimap.c src/ui/tilemap_minimap.h
        src/systems/places2d.c src/systems/places2d.h
        src/systems/people2d.c src/systems/people2d.h
)

# 3d: anything drawn in perspective through the 2D batch ("projected": sorted
# far to near by render3d/painter3d.h, no depth buffer). Vectors, cameras,
# meshes, clipping, orientation, 3D particles, fog, the sky, lands from a
# height map; 3D collision questions, aiming a falling shot, scattering;
# the HUD pieces that read them (radar, minimap, reticle). Needs: core.
set(PERDIA_ENGINE_PART_3D
        src/render3d/view3d.c src/render3d/view3d.h src/render3d/painter3d.c src/render3d/painter3d.h src/render3d/mesh3d.c src/render3d/mesh3d.h src/render3d/billboard.c src/render3d/billboard.h src/render3d/clip3d.c src/render3d/clip3d.h src/render3d/particle3d.c src/render3d/particle3d.h
        src/render3d/orient3d.c src/render3d/orient3d.h src/render3d/mesh3d_oriented.c src/render3d/mesh3d_oriented.h src/render3d/sky3d.c src/render3d/sky3d.h src/render3d/chase3d.c src/render3d/chase3d.h src/render3d/landdraw.c src/render3d/landdraw.h
        src/render3d/fog3d.h src/render3d/shake3d.h
        src/render3d/kepler.c src/render3d/kepler.h
        src/render3d/orbit3d.c src/render3d/orbit3d.h
        src/render3d/pick3d.c src/render3d/pick3d.h
        src/render3d/uiview3d.c src/render3d/uiview3d.h
        src/render3d/rig3d.c src/render3d/rig3d.h
        src/render3d/planet_cam3d.c src/render3d/planet_cam3d.h
        src/render3d/speedfx3d.c src/render3d/speedfx3d.h
        src/render3d/flight3d.c src/render3d/flight3d.h
        src/render3d/orbitcam3d.c src/render3d/orbitcam3d.h src/render3d/ballcam3d.c src/render3d/ballcam3d.h
        src/physics/aim3d.c src/physics/aim3d.h src/physics/collide3d.c src/physics/collide3d.h src/physics/sdf3d.c src/physics/sdf3d.h src/physics/heightmap.c src/physics/heightmap.h src/physics/scatter.c src/physics/scatter.h
        src/ui/minimap.c src/ui/minimap.h src/ui/radar.c src/ui/radar.h src/ui/reticle.c src/ui/reticle.h src/ui/blip.h
        src/render3d/sphere3d.c src/render3d/sphere3d_near.c src/render3d/sphere3d.h src/render3d/sphere3d_internal.h
        src/render3d/farscale3d.c src/render3d/farscale3d.h
        src/physics/blocklight3d_stream.c src/physics/blocklight3d_stream.h src/physics/blocklight3d.c src/physics/blocklight3d_column.c src/physics/blocklight3d_flow.c src/physics/blocklight3d.h src/physics/blocklight3d_internal.h
        src/render3d/vast3d.c src/render3d/vast3d_fly.c src/render3d/vast3d_scale.c src/render3d/vast3d.h src/render3d/vast3d_internal.h
        src/ui/cockpit.c src/ui/cockpit.h
        src/physics/block3d.c src/physics/block3d_section.c src/physics/block3d_region.c src/physics/block3d_blob.c src/physics/block3d_kinds.c src/physics/block3d_gen.c src/physics/block3d.h src/physics/block3d_internal.h src/physics/block3d_blob.h src/physics/block3d_kinds.h src/physics/block3d_gen.h
        src/physics/block3d_stream.c src/physics/block3d_stream_work.c src/physics/block3d_store.c src/physics/block3d_chunkstore.c src/physics/block3d_chunkstore.h src/physics/block3d_stream.h src/physics/block3d_stream_internal.h src/physics/block3d_store.h
        src/physics/block3d_origin.c src/physics/block3d_origin.h
        src/physics/block3d_ray.c src/physics/block3d_ray.h src/physics/block3d_sweep.c src/physics/block3d_sweep.h src/physics/block3d_read_internal.h
        src/render3d/block3d_mesh.c src/render3d/block3d_mesh.h
)

# fps: the first-person part, for a world you walk through ("depth"). The lit
# depth-buffered pass (with its shadows and detail pictures, and the array
# textures only it loads), posed solid shapes and the world toolset's props;
# convex brushes, box traces, movers and the grid that speeds them up; Quake's
# player movement; the walking map, doors, pickups, barrels and walkers, and
# the table that turns their events into a game's; a level as a text file
# (systems/level3d_text.h); switches, lifts, living lamps, areas and the
# links that make a level respond to them (systems/links3d.h).
# Needs: core and 3d.
set(PERDIA_ENGINE_PART_FPS
        src/render3d/depth3d.c src/render3d/depth3d_defaults.c src/render3d/depth3d_blend.c src/render3d/depth3d_blend_gpu.c src/render3d/depth3d_ao.c src/render3d/depth3d_volume.c src/render3d/depth3d_volume_gpu.c src/render3d/depth3d_volume_optics.c src/render3d/depth3d_volume_compute.c src/render3d/depth3d_points.c src/render3d/depth3d_points_gpu.c src/render3d/depth3d_particles.c src/render3d/depth3d_particles_sums.c src/render3d/depth3d_particles_gpu.c src/render3d/depth3d_particles_check.c src/render3d/depth3d_decals.c src/render3d/depth3d_decals_bin.c src/render3d/depth3d_decals_sums.c src/render3d/depth3d_lens.c src/render3d/depth3d_glow.c src/render3d/depth3d_field.c src/render3d/depth3d_field_gpu.c src/render3d/depth3d_vast.c src/render3d/depth3d_reflect.c src/render3d/depth3d_shadow.c src/render3d/depth3d_lamp_shadow.c src/render3d/depth3d_lamp_shadow_gpu.c src/render3d/depth3d_lamp_shadow_pass.c src/render3d/depth3d_detail.c src/render3d/depth3d_mesh.c src/render3d/depth3d_mesh_gpu.c src/render3d/depth3d_cull.c src/render3d/depth3d_lights.c src/render3d/depth3d_terrain.c src/render3d/depth3d_terrain_gpu.c src/render3d/depth3d_water.c src/render3d/depth3d_water_gpu.c src/render3d/depth3d_model.c src/render3d/depth3d_surface.c src/render3d/depth3d_surface_load.c src/render3d/depth3d_space.c src/render3d/depth3d_air.c src/render3d/depth3d_clouds.c src/render3d/shape3d.c src/render3d/props3d.c src/render3d/props3d_build.c src/render3d/props3d_skin.c src/render3d/props3d_fittings.c src/render3d/props3d_wreck.c src/render3d/props3d_hulls.c src/render3d/props3d_hulls_fittings.c src/render3d/mech3d.c src/render3d/mech3d_walker.c src/render3d/mech3d_crawler.c src/render3d/mech3d_turret.c src/render3d/mech3d_strider.c src/render3d/viewmodel3d.c src/render3d/props3d_rig.c src/render3d/depth3d_gltf.c src/render3d/depth3d_model_skin.c src/render3d/depth3d_model_morph.c
        src/render3d/depth3d_gltf.h src/render3d/depth3d_model_skin.h src/render3d/depth3d_model_morph.h src/render3d/depth3d_model_internal.h
        src/render3d/depth3d_model_material.c src/render3d/depth3d_model_pipes.c
        src/render3d/lathe3d.c src/render3d/lathe3d.h
        src/render3d/facet3d.c src/render3d/facet3d.h
        src/render3d/building3d.h src/render3d/building3d_internal.h src/render3d/building3d_plan.c src/render3d/building3d_homes.c
        src/render3d/building3d_town.c src/render3d/building3d_works.c src/render3d/building3d_emit.c src/render3d/building3d_mesh.c
        src/render3d/building3d_window.c src/render3d/building3d_roof.c src/render3d/building3d_parts.c src/render3d/building3d_site.c
        src/render3d/town3d.h src/render3d/town3d_internal.h src/render3d/town3d.c src/render3d/town3d_join.c src/render3d/town3d_ground.c
        src/render3d/town3d_build.c src/render3d/town3d_lod.c src/render3d/town3d_solids.c
        src/render3d/traffic3d.h src/render3d/traffic3d.c src/render3d/traffic3d_mesh.c
        src/render3d/uiview_lit.c src/render3d/uiview_lit.h
        src/render3d/planet3d.c src/render3d/planet3d_build.c src/render3d/planet3d.h src/render3d/planet3d_internal.h
        src/render3d/planet_surface3d.c src/render3d/planet_surface3d.h
        src/render3d/depth3d_sea.c src/render3d/depth3d_sea.h src/render3d/depth3d_sea_internal.h
        src/render3d/flora3d.h src/render3d/flora3d_internal.h src/render3d/flora3d.c src/render3d/flora3d_place.c src/render3d/flora3d_rule.c
        src/render3d/flora3d_mesh.c src/render3d/flora3d_species.c src/render3d/flora3d_draw.c
        src/render3d/blackhole3d.c src/render3d/blackhole3d.h
        src/render3d/wormhole3d.c src/render3d/wormhole3d.h
        src/render3d/habitat3d.c src/render3d/habitat3d.h
        src/render3d/skin3d.c src/render3d/skin3d_gpu.c src/render3d/skin3d.h src/render3d/skin3d_internal.h
        src/render3d/skin3d_build.c src/render3d/skin3d_human.c src/render3d/skin3d_animal.c src/render3d/skin3d_figure.h
        src/render3d/skin3d_gait.c src/render3d/skin3d_gait.h
        src/render3d/depth3d_ground.c src/render3d/depth3d_ground.h
        src/render3d/kepler_cloud3d.c src/render3d/kepler_cloud3d.h src/render3d/kepler_lines3d.c src/render3d/kepler_lines3d.h
        src/render3d/smear3d.c src/render3d/smear3d.h src/render3d/material3d.c src/render3d/material3d.h src/render3d/glow3d.c src/render3d/glow3d.h
        src/render3d/depth3d.h src/render3d/depth3d_blend.h src/render3d/depth3d_blend_internal.h src/render3d/depth3d_ao_internal.h src/render3d/depth3d_volume.h src/render3d/depth3d_volume_internal.h src/render3d/depth3d_points.h src/render3d/depth3d_points_internal.h src/render3d/depth3d_particles.h src/render3d/depth3d_particles_internal.h src/render3d/depth3d_decals.h src/render3d/depth3d_decals_internal.h src/render3d/depth3d_lens.h src/render3d/depth3d_glow_internal.h src/render3d/depth3d_field.h src/render3d/depth3d_field_internal.h src/render3d/depth3d_vast.h src/render3d/depth3d_shadow.h src/render3d/depth3d_lamp_shadow.h src/render3d/depth3d_lamp_shadow_internal.h src/render3d/depth3d_detail.h src/render3d/depth3d_mesh.h src/render3d/depth3d_gpu_run.h src/render3d/depth3d_cull.h src/render3d/depth3d_lights.h src/render3d/depth3d_internal.h src/render3d/depth3d_terrain.h src/render3d/depth3d_terrain_internal.h src/render3d/depth3d_water.h src/render3d/depth3d_water_internal.h src/render3d/depth3d_model.h src/render3d/depth3d_surface.h src/render3d/depth3d_surface_internal.h src/render3d/depth3d_space.h src/render3d/depth3d_air.h src/render3d/depth3d_clouds.h src/render3d/shape3d.h src/render3d/props3d.h src/render3d/props3d_parts.h src/render3d/props3d_fittings.h src/render3d/props3d_hulls.h src/render3d/props3d_hulls_parts.h src/render3d/mech3d.h src/render3d/mech3d_parts.h src/render3d/viewmodel3d.h
        src/render/texture_array.c src/render/texture_array.h
        src/physics/brush3d.c src/physics/brush3d.h src/physics/mover3d.c src/physics/mover3d.h src/physics/brushgrid3d.c src/physics/brushgrid3d.h src/physics/pmove3d.c src/physics/pmove3d.h src/physics/repeat3d.c src/physics/repeat3d.h
        src/systems/nav3d.c src/systems/nav3d_flow.c src/systems/nav3d_search.c src/systems/nav3d_why.c src/systems/nav3d.h src/systems/nav3d_internal.h src/systems/seeker3d.c src/systems/seeker3d.h src/systems/doors3d.c src/systems/doors3d.h src/systems/pickups3d.c src/systems/pickups3d.h
        src/systems/hazards3d.c src/systems/hazards3d.h src/systems/projectiles3d.c src/systems/projectiles3d.h src/systems/walker3d.c src/systems/walker3d_body.c src/systems/walker3d_leap.c src/systems/walker3d_blocks.c src/systems/walker3d.h src/systems/walker3d_internal.h
        src/systems/blockpath3d.c src/systems/blockpath3d_search.c src/systems/blockpath3d.h src/systems/blockpath3d_internal.h src/systems/events3d.c src/systems/events3d.h
        src/systems/units3d.c src/systems/units3d.h src/systems/targets3d.c src/systems/targets3d.h
        src/systems/level3d_text.c src/systems/level3d_text_values.c src/systems/level3d_text_solids.c src/systems/level3d_text_rooms.c src/systems/level3d_text.h src/systems/level3d_text_internal.h
        src/systems/links3d.c src/systems/links3d.h src/systems/links3d_level.c src/systems/links3d_level.h src/systems/switches3d.c src/systems/switches3d.h
        src/systems/lifts3d.c src/systems/lifts3d.h src/systems/lamps3d.c src/systems/lamps3d.h src/systems/areas3d.c src/systems/areas3d.h
        src/render3d/props3d_controls.c src/render3d/props3d_controls.h
        src/physics/rigid3d.c src/physics/rigid3d_step.c src/physics/rigid3d_shape.c src/physics/rigid3d_collide.c src/physics/rigid3d_sat.c
        src/physics/rigid3d_solve.c src/physics/rigid3d_joint.c src/physics/rigid3d_query.c src/physics/rigid3d.h src/physics/rigid3d_internal.h
        src/systems/describe3d_blocklight.c
        src/systems/describe3d.c src/systems/describe3d_walkers.c src/systems/describe3d_blocks.c src/systems/describe3d_stream.c src/systems/describe3d.h src/systems/walker3d_why.c
        src/render3d/probe3d.c src/render3d/probe3d_scene.c src/render3d/probe3d_bake.c src/render3d/probe3d_file.c src/render3d/probe3d_sums.c src/render3d/probe3d.h src/render3d/probe3d_internal.h
        src/render3d/probe3d_gpu.c src/render3d/probe3d_gpu.h
        src/render3d/depth3d_probes.c src/render3d/depth3d_probes.h src/render3d/depth3d_probes_internal.h
        src/systems/lamps3d_probes.c src/systems/lamps3d_probes.h
        src/systems/daylight3d.c src/systems/daylight3d.h src/systems/describe3d_day.c
        src/physics/block3d_trace.c src/physics/block3d_trace.h
        src/render3d/depth3d_blocks.c src/render3d/depth3d_blocks_scan.c src/render3d/depth3d_blocks_gpu.c src/render3d/depth3d_blocks_draw.c src/render3d/depth3d_blocks.h src/render3d/depth3d_blocks_internal.h
)

# Every game gets every part (for now: a game choosing its parts is a later
# step of docs/RESTRUCTURE_PLAN.md).
set(PERDIA_ENGINE_SOURCES ${PERDIA_ENGINE_PART_CORE} ${PERDIA_ENGINE_PART_2D} ${PERDIA_ENGINE_PART_3D} ${PERDIA_ENGINE_PART_FPS})
# The engine files that depend on no game (tools/engine_split.py: they include no
# game header, directly or through another engine header) are compiled ONCE,
# into the object library perdia_shared below; the rest, once for each game.
# Decided 2026-12-01: about 110 of 160 files are shared, so a build of many
# games (the gate) compiles the engine's bulk once instead of once per game.
execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/engine_split.py
                        ${CMAKE_CURRENT_SOURCE_DIR}/src ${PERDIA_ENGINE_SOURCES}
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE PERDIA_ENGINE_SHARED_SOURCES
                RESULT_VARIABLE engine_split_result)
if(NOT engine_split_result EQUAL 0)
    message(FATAL_ERROR "tools/engine_split.py failed (${engine_split_result})")
endif()
set(PERDIA_ENGINE_GAME_SOURCES ${PERDIA_ENGINE_SOURCES})
list(REMOVE_ITEM PERDIA_ENGINE_GAME_SOURCES ${PERDIA_ENGINE_SHARED_SOURCES})

# The engine's own tests (tests/test_<name>.c). Those in PERDIA_ENGINE_TESTS_PER_GAME
# read a game's own lists, hooks or data (its actions, craft, achievements,
# front-screen and back-key hooks, GAME_VERSION, a World it plays) and are built
# and run once for each game; the rest test the engine alone and are built and
# run once, with the first game of PERDIA_GAMES (they still compile against a
# game's headers, through tests/test_common.h, but do not depend on which).
set(PERDIA_ENGINE_TESTS_PER_GAME systems input achievements core launch front helpers slots slot_list run parts players
        title screens_menus screens_pages
        world_open)
set(PERDIA_ENGINE_TESTS systems achievements physics render3d run players tape helpers budget parts world3d nav3d depth3d brush3d repeat3d pmove3d_swim
        props3d props3d_skin props3d_hulls mech3d hud_parts viewmodel3d doors3d links3d lifts3d pickups3d hazards3d projectiles3d walker3d walker3d_kinds crowd3d units3d events3d defaults land3d perf lights3d water3d names poly2d dvec3 kepler orbit3d eyeview input fog2d
        sphere3d blackhole3d wormhole3d shine3d depth3d_blend depth3d_ao depth3d_volume depth3d_points depth3d_particles depth3d_lens depth3d_glow depth3d_lamp_shadow depth3d_decals kepler_cloud3d field3d
        gpu_compute fft neighbours
        pick3d
        uiview rig3d planet_cam3d
        tilemap_minimap
        route
        speedfx3d farscale3d vast3d flight3d sdf3d sfx sound3d
        habitat3d
        skin3d
        launch
        cockpit slots slot_list snapshot effects
        places2d
        vecfont layer script dialogue
        front core
        title screens_menus screens_pages screen_parts
        people2d
        journal items recipes item_screen
        noise3d jobs lathe3d facet3d building3d mesh_anchored gpu_written depth3d_model depth3d_surface depth3d_air depth3d_sea depth3d_clouds planet3d planet_surface3d gltf_write png_write picture_check
        sdffont
        ui_drag
        ui ui_screen ui_backdrop ui_live ui_graph ui_panel ui_teach ui_scroll ui_number
        formula ui_formula
        level3d_text level3d_format
        cityplan town3d traffic flora3d
        rigid3d rigid3d_world
        blocklight3d blocklight3d_flow
        depth3d_ground
        describe world_open
        probe3d probe3d_read
        block3d block3d_blob
        dayclock spawn3d
        binfile
        regions regions_crash
        chunkstore
        worldrec
        block3d_stream block3d_chunkstore blocklight3d_stream
        block3d_rays block3d_mesh block3d_origin
        blockpath3d)

# A Debug build optimises the engine's few heavy METHOD files (the lit 3D
# pass and its shapes, which run over every vertex of a 3D frame, the PNG
# decoder and the array texture loader's mipmaps): at -O0 with the sanitizers a 3D game on
# them plays at a fraction of its speed. The sanitizers stay on; the rest of
# the engine stays at -O0, to step through. -DPERDIA_ENGINE_FAST_DEBUG=OFF puts
# these back to -O0 too (to step through them in a debugger).
option(PERDIA_ENGINE_FAST_DEBUG "Optimise the engine's heavy method files in a Debug build" ON)
if(PERDIA_ENGINE_FAST_DEBUG)
    set_source_files_properties(
            src/render3d/depth3d.c
            src/render3d/depth3d_blend.c
            src/render3d/depth3d_volume.c
            src/render3d/depth3d_volume_optics.c
            src/render3d/depth3d_mesh.c    # every instance a call (tens of thousands of points: a host's particles)
            src/render3d/depth3d_cull.c    # and every instance culled
            src/render3d/block3d_mesh.c    # every face of a block world's sections (render3d/block3d_mesh.h)
            src/render3d/depth3d_blocks_draw.c   # and every section culled each frame
            src/render3d/depth3d_detail.c
            src/render3d/depth3d_surface.c
            src/render3d/depth3d_lights.c
            src/render3d/depth3d_lamp_shadow_gpu.c   # every streamed casting triangle summed while a lamp casts
            src/render3d/shape3d.c
            src/render3d/props3d.c
            src/render3d/props3d_build.c
            src/render3d/props3d_skin.c
            src/render3d/props3d_fittings.c
            src/render3d/props3d_wreck.c
            src/render3d/props3d_hulls.c
            src/render3d/props3d_hulls_fittings.c
            src/render3d/mech3d.c
            src/render3d/mech3d_walker.c
            src/render3d/mech3d_crawler.c
            src/render3d/mech3d_turret.c
            src/render3d/mech3d_strider.c
            src/render3d/depth3d_space.c
            src/render3d/props3d_rig.c
            src/render3d/planet3d_build.c
            src/render/texture_array.c
            src/render/texture.c
            src/render3d/probe3d_scene.c   # the probe bake's rays (millions a bake)
            src/render3d/probe3d_sums.c
            src/render3d/probe3d_bake.c
            src/systems/chunk_sample.c     # made-up block columns: thousands in a test, a few each frame in a lab
            src/systems/binfile.c          # the checksum of every saved byte
            src/core/lz4_impl.c
            PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

# The sanitizers are on by default, except on Apple: ASan and UBSan on macOS
# slow a 3D game's Debug build to a few frames a second (an Intel MacBook ran
# a 3D game's demo, made from the depth pass, at 2 fps with them, 131 without), too slow to play.
# There, -DPERDIA_SANITIZE=ON turns them on for the tests and short runs.
# On purpose: a cached value (an existing build folder) keeps what it was.
if(APPLE)
    set(PERDIA_SANITIZE_DEFAULT OFF)
else()
    set(PERDIA_SANITIZE_DEFAULT ON)
endif()
option(PERDIA_SANITIZE "Enable ASan/UBSan in Debug builds" ${PERDIA_SANITIZE_DEFAULT})
option(PERDIA_DEV_CHEATS "Enable developer cheat keys in Debug builds" ON)
# PERDIA_MEDIA keeps the Debug scenes (PERDIA_SCENE...) and the snapshot recorder
# (PERDIA_SNAP...) in a Release build too, so a game's README pictures and clips
# can be recorded at full speed without the sanitizers (tools/capture_media.py).
# Never for a build that is handed out: tools/release/package.sh turns it off.
option(PERDIA_MEDIA "Keep the Debug scenes and snapshot runs in every build type (for recording media)" OFF)

# --- Settings every target gets ------------------------------------------------
# A CMake 'function' is a block of commands with parameters; 'target' is the
# name it is called with.
function(perdia_target_settings target)
    # Warnings: treat the compiler as a teacher. These flags make it point out
    # suspicious code; reading and fixing warnings is one of the fastest ways
    # to learn C.
    target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic
            -Wshadow            # a local variable hides another with the same name
            -Wconversion        # implicit conversions that may lose data (e.g. float -> int)
            -Wno-sign-conversion
            -Wstrict-prototypes # in C, "void f()" means "unknown args"; require "void f(void)"
            -Wmissing-prototypes
            $<$<CONFIG:Release>:-O2>)
    # -ffp-contract=off: "a * b + c" is always a multiply, rounded, then an
    # add, rounded. Left to itself a compiler may CONTRACT the two into one
    # fused multiply-add instruction (FMA), which rounds once and so gives a
    # slightly different float. Clang does that wherever the CPU has FMA
    # (every arm64, an Apple silicon Mac); GCC under -std=c17 does not. A
    # replay fingerprint (tools/check_games.sh) is made of exactly such sums,
    # so without this flag the same replay could play differently from one
    # compiler or CPU to the next. Both GCC and Clang know the flag.
    target_compile_options(${target} PRIVATE -ffp-contract=off)
    # Sanitizers in Debug builds. AddressSanitizer adds checks around every
    # memory access: using freed memory, reading past the end of an array or
    # leaking memory is reported at once, with the file and line. UBSan does
    # the same for "undefined behaviour" such as signed integer overflow.
    # -fno-sanitize-recover=undefined: by default UBSan only PRINTS its report
    # ("runtime error: ...") and the program carries on and exits 0, so a test
    # with such a report would still pass (and ctest hides a passing test's
    # output). With this flag the first report ends the program with a failing
    # exit code, as an ASan report always does: a UBSan finding fails its test.
    if(PERDIA_SANITIZE)
        target_compile_options(${target} PRIVATE
                $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer>)
        target_link_options(${target} PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-sanitize-recover=undefined>)
    endif()
    # Dev cheats: Debug builds get developer keys (F9 immortal, F10 skip a
    # wave...). Release builds never contain them: the key bindings and the
    # code that reacts to them are inside #ifdef PERDIA_DEV_CHEATS.
    if(PERDIA_DEV_CHEATS)
        target_compile_definitions(${target} PRIVATE $<$<CONFIG:Debug>:PERDIA_DEV_CHEATS=1>)
    endif()
    # Media builds: core/app.h turns PERDIA_MEDIA into PERDIA_DEV_SCENES.
    if(PERDIA_MEDIA)
        target_compile_definitions(${target} PRIVATE PERDIA_MEDIA=1)
    endif()
endfunction()

# --- Shaders -----------------------------------------------------------------
# GPU shaders are written in GLSL (assets/shaders/*.vert, *.frag) and compiled
# to SPIR-V, the bytecode Vulkan understands. They are compiled once into
# <build>/shaders/ and copied next to each game (the renderer looks for them
# beside the executable).
set(PERDIA_SHADERS
        assets/shaders/shape.vert
        assets/shaders/shape.frag
        assets/shaders/flow.frag
        assets/shaders/ui.frag
        assets/shaders/fullscreen.vert
        assets/shaders/bloom_down.frag
        assets/shaders/bloom_up.frag
        assets/shaders/engine_ao3d.frag
        assets/shaders/engine_ao3d_apply.frag
        assets/shaders/composite.frag
        assets/shaders/engine_depth3d.vert     # the lit 3D pass (render3d/depth3d.h): named engine_ so no game's can clash
        assets/shaders/engine_depth3d.frag
        assets/shaders/engine_shadow3d.vert
        assets/shaders/engine_shadow3d.frag
        assets/shaders/engine_shadow3d_clear.vert   # a tile of the lamps' shadow atlas cleared (render3d/depth3d_lamp_shadow.h)
        assets/shaders/engine_depth3d_mesh.vert   # retained meshes, instanced (render3d/depth3d_mesh.h)
        assets/shaders/engine_shadow3d_mesh.vert
        assets/shaders/engine_depth3d_terrain.vert   # the ground kept on the GPU (render3d/depth3d_terrain.h)
        assets/shaders/engine_shadow3d_terrain.vert
        assets/shaders/engine_depth3d_water.vert   # water, a sea round the eye (render3d/depth3d_water.h)
        assets/shaders/engine_depth3d_water.frag
        assets/shaders/engine_depth3d_blend.vert   # blended quads: smoke, fire, beams, glass (render3d/depth3d_blend.h)
        assets/shaders/engine_depth3d_blend.frag
        assets/shaders/engine_volume3d.vert   # volumes: ray-marched 3D textures in a box (render3d/depth3d_volume.h)
        assets/shaders/engine_volume3d.frag
        assets/shaders/engine_volume3d_up.frag     # ... a volume marched small, drawn full size
        assets/shaders/engine_volume3d_light.comp  # ... a lit medium's light texture
        assets/shaders/engine_volume3d_march.comp  # ... a volume marched at 2 x 2 or 4 x 4 pixels
        assets/shaders/engine_points3d.vert   # point sets: points of light read from a GPU buffer (render3d/depth3d_points.h)
        assets/shaders/engine_points3d.frag
        assets/shaders/engine_lines3d.vert    # ... and a set drawn as LINES: runs of points joined, a band facing the eye
        assets/shaders/engine_lines3d.frag
        assets/shaders/engine_kepler3d.comp   # a cloud of small bodies placed on their orbits at a date (render3d/kepler_cloud3d.h)
        assets/shaders/engine_particles3d.comp   # particles stepped, collided and written as blended quads (render3d/depth3d_particles.h)
        assets/shaders/engine_lens3d_meter.comp  # the lens's histogram of the lit picture (render3d/depth3d_lens.h)
        assets/shaders/engine_lens3d_adapt.comp  # ... and its exposure adapted to it, once a frame
        assets/shaders/engine_lens3d_apply.frag  # ... and laid on the picture (a multiplying blend)
        assets/shaders/engine_lens3d_glow_down.frag  # the lens's own glow: a step down its chain of halves (render3d/depth3d_glow.c)
        assets/shaders/engine_lens3d_glow_up.frag    # ... and a step up, mixed into the bigger level or the picture
        assets/shaders/engine_depth3d_field.vert   # height fields: water in a tank, a map, read from a GPU buffer (render3d/depth3d_field.h)
        assets/shaders/engine_depth3d_field.frag
        assets/shaders/engine_depth3d_alpha.frag
        assets/shaders/engine_depth3d_model.vert   # textured models (render3d/depth3d_model.h)
        assets/shaders/engine_depth3d_model.frag
        assets/shaders/engine_depth3d_model_cut.frag      # ... their cut-out copies (a mask, a screen door)
        assets/shaders/engine_shadow3d_model.vert
        assets/shaders/engine_shadow3d_model_cut.frag    # ... and those copies' cut-out shadows
        assets/shaders/engine_depth3d_block.vert         # a block world's sections (render3d/depth3d_blocks.h): opaque,
        assets/shaders/engine_depth3d_block.frag
        assets/shaders/engine_depth3d_block_cut.frag     # ... cut out (leaves, gratings, plants),
        assets/shaders/engine_depth3d_block_clear.frag   # ... clear (water, glass), blended
        assets/shaders/engine_shadow3d_block.vert        # ... in the shadow maps and the lamps' tiles
        assets/shaders/engine_shadow3d_block_cut.frag    # ... with their cut-outs' holes
        assets/shaders/engine_block3d_wire.frag          # ... and the edges of their quads (the wireframe)
        assets/shaders/engine_depth3d_model_skin.vert   # textured models that bend (render3d/depth3d_model_skin.h)
        assets/shaders/engine_shadow3d_model_skin.vert
        assets/shaders/engine_depth3d_model_morph.vert   # textured models whose shape changes (render3d/depth3d_model_morph.h)
        assets/shaders/engine_shadow3d_model_morph.vert
        assets/shaders/engine_depth3d_skin.vert    # skinned copies: people and animals (render3d/skin3d.h)
        assets/shaders/engine_shadow3d_skin.vert
        assets/shaders/engine_fft_lines.comp         # one axis of a Fourier transform (render/gpu_fft.h): lines to 1024
        assets/shaders/engine_fft_lines_long.comp    # ... lines of 2048 and 4096
        assets/shaders/engine_poisson_green.comp     # a density's spectrum into its potential's (render/gpu_poisson.h)
        assets/shaders/engine_scan.comp              # one level of a prefix sum (render/gpu_scan.h)
        assets/shaders/engine_neighbours.comp        # a neighbour grid's build: clear, count, scatter (render/gpu_neighbours.h)
        assets/shaders/engine_neighbours_list.comp   # ... a search through it: the check's and the timing's
        assets/shaders/engine_probe3d_trace.comp     # the probe bake's rays (render3d/probe3d_gpu.h)
        assets/shaders/engine_probe3d_direct.comp    # ... a layer's direct light at each hit
        assets/shaders/engine_probe3d_pass.comp      # ... one pass of a layer: each probe from its rays
        assets/shaders/engine_probe3d_mix.comp       # the probes' layers mixed as lit now: what the lit pass reads
)
# Files the shaders above #include (GL_GOOGLE_include_directive, found beside
# the including file): not compiled alone, but a change to one recompiles all.
set(PERDIA_SHADER_INCLUDES
        assets/shaders/engine_lit3d.glsl       # the lit pass's light and air (engine_depth3d.frag, engine_depth3d_model.frag)
        assets/shaders/engine_pbr3d.glsl       # the models' material sums (render3d/depth3d_model.h): also compiled as C by its test
        assets/shaders/engine_depth3d_model_shade.glsl   # the models' look, opaque and cut out (engine_depth3d_model.frag, _cut.frag)
        assets/shaders/engine_terrain3d.glsl
        assets/shaders/engine_water3d.glsl
        assets/shaders/engine_field3d.glsl       # a height field's block and sums: the lift, the caustic (render3d/depth3d_field.h)
        assets/shaders/engine_blackhole3d.glsl   # the black hole in the sky (render3d/blackhole3d.h)
        assets/shaders/engine_wormhole3d.glsl    # the wormhole in the sky (render3d/wormhole3d.h)
        assets/shaders/engine_air3d.glsl         # a planet's air, ground to orbit (render3d/depth3d_air.h): the fragment side
        assets/shaders/engine_air3d_walk.glsl    # ... and its walk, shared with the lit pass's vertex shaders
        assets/shaders/engine_skin3d.glsl        # skinning, shared by the two skinned vertex shaders (render3d/skin3d.h)
        assets/shaders/engine_morph3d.glsl       # morph targets, shared by the two morphing model shaders (render3d/depth3d_model_morph.h)
        assets/shaders/engine_sea3d.glsl         # a planet's sea seen through its water (render3d/depth3d_sea.h)
        assets/shaders/engine_clouds3d.glsl      # a planet's cloud deck (render3d/depth3d_clouds.h): coverage, ...
        assets/shaders/engine_clouds3d_walk.glsl # ... the walk along a pixel's ray, the shadow
        assets/shaders/engine_volume3d_block.glsl  # a volume's blocks (render3d/depth3d_volume.h)
        assets/shaders/engine_volume3d_march.glsl  # ... its march: glow, ramp, lit medium
        assets/shaders/engine_clouds3d_sky.glsl  # ... in the sky's pixels, with the twilight's glow and the stars by night
        assets/shaders/engine_ground3d.glsl      # close-up detail on natural ground (render3d/depth3d_ground.h)
        assets/shaders/engine_fft_lines.glsl     # one axis of a Fourier transform, both tile sizes (render/gpu_fft.h)
        assets/shaders/engine_kepler3d.glsl      # a body's place by Kepler's equation and its light (render3d/kepler_cloud3d.h): also compiled as C by its test
        assets/shaders/engine_particles3d.glsl   # a particle's sums (render3d/depth3d_particles.h): also compiled as C by the engine (depth3d_particles_sums.c)
        assets/shaders/engine_lens3d.glsl        # the lens's metering and adaptation sums (render3d/depth3d_lens.h): also compiled as C by its test
        assets/shaders/engine_lens3d_glow.glsl   # the lens's own glow's weights (render3d/depth3d_glow.c): also compiled as C by its test
        assets/shaders/engine_lamp_shadow3d.glsl # the lamps' shadows' sums (render3d/depth3d_lamp_shadow.h): also compiled as C by the engine
        assets/shaders/engine_decals3d.glsl      # decals read by the lit pass's pixels (render3d/depth3d_decals.h)
        assets/shaders/engine_decals3d_sums.glsl # ... a decal's box, fades and profiles: also compiled as C by the engine
        assets/shaders/engine_sky3d.glsl         # the lit pass's two skies, space's and a planet's (engine_depth3d.frag)
        assets/shaders/engine_neighbours.glsl    # a neighbour grid's cells and its search loop (render/gpu_neighbours.h): games' and hosts' shaders include it too
        assets/shaders/engine_probe3d.glsl       # the probes' sums: rays, a ray's light, the sampling rule (render3d/probe3d.h): also compiled as C by the engine (probe3d_sums.c)
        assets/shaders/engine_probe3d_bake.glsl  # ... the bake's uniforms and a probe's place, for its three compute shaders
        assets/shaders/engine_probe3d_read.glsl  # ... the lit pass's pixels reading a bound block (render3d/depth3d_probes.h)
        assets/shaders/engine_depth3d_block_shade.glsl   # a block world's look and light (render3d/depth3d_blocks.h)
        assets/shaders/engine_block3d_cut.glsl   # ... its cut-outs' shapes and its own noise, shared with their shadows
        assets/shaders/engine_block3d_place.glsl # ... where its patterns are drawn from, far from the start (the world place, wrapped)
)
list(TRANSFORM PERDIA_SHADER_INCLUDES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/ OUTPUT_VARIABLE PERDIA_SHADER_INCLUDE_PATHS)
set_property(GLOBAL PROPERTY PERDIA_SHADER_INCLUDE_PATHS ${PERDIA_SHADER_INCLUDE_PATHS})   # perdia_add_shader's, from any folder
set(PERDIA_SHADER_OUTPUTS "")
foreach(shader ${PERDIA_SHADERS})
    get_filename_component(shader_name ${shader} NAME)
    perdia_add_shader(${CMAKE_CURRENT_SOURCE_DIR}/${shader} ${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader_name}.spv
                    "Compiling shader ${shader_name}" made ${PERDIA_SHADER_INCLUDE_PATHS})
    list(APPEND PERDIA_SHADER_OUTPUTS ${made})
endforeach()
add_custom_target(perdia_shaders DEPENDS ${PERDIA_SHADER_OUTPUTS})
# Kept where a function called from another folder's CMakeLists finds it too
# (perdia_add_host: a variable belongs to the folder that set it, a GLOBAL
# property to the whole build).
set_property(GLOBAL PROPERTY PERDIA_SHADER_OUTPUTS ${PERDIA_SHADER_OUTPUTS})

include(tools/release/release_files.cmake)   # perdia_release_place: where a game's release files go

enable_testing()
set(PERDIA_TEST_COMMON tests/test_common.c src/core/sanitizer_suppressions.c)

# --- A text file baked into the program ----------------------------------------
# perdia_bake_text(<target or list variable> <input file> <C name>)
# A build step (tools/bake_text.cmake) turns the file into baked/<C name>.h
# and .c: 'const char <C name>[]' (the bytes and a '\0') and
# 'const size_t <C name>_size'. It runs again whenever the file changes.
# A game lists its files in game.cmake as PERDIA_GAME_BAKE_TEXT pairs and
# perdia_add_game calls this for each (the usual way). Given a TARGET (a
# game's own tool, a test of its own), the files are added to it and the
# folder to its include path; given a list variable, they are appended to
# it and the caller makes PERDIA_BAKE_TEXT_DIR an include folder (as
# perdia_add_game does with its generated/ folder). A relative input is read
# from PERDIA_GAME_DIR when set, or else the calling folder.
function(perdia_bake_text into input name)
    # The script beside this file, wherever the function is called from.
    set(script ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tools/bake_text.cmake)
    if(NOT name MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "perdia_bake_text: '${name}' is not a C name (letters, digits and _, not starting with a digit)")
    endif()
    set(base ${CMAKE_CURRENT_SOURCE_DIR})
    if(DEFINED PERDIA_GAME_DIR)
        set(base ${PERDIA_GAME_DIR})
    endif()
    get_filename_component(input "${input}" ABSOLUTE BASE_DIR "${base}")
    if(NOT EXISTS ${input})
        message(FATAL_ERROR "perdia_bake_text: ${input} does not exist")
    endif()
    set(out_dir ${CMAKE_CURRENT_BINARY_DIR}/baked_text)
    if(DEFINED PERDIA_BAKE_TEXT_DIR)
        set(out_dir ${PERDIA_BAKE_TEXT_DIR})
    endif()
    set(made ${out_dir}/baked/${name}.c ${out_dir}/baked/${name}.h)
    add_custom_command(
            OUTPUT  ${made}
            COMMAND ${CMAKE_COMMAND} -DIN=${input} -DOUT_DIR=${out_dir} -DNAME=${name} -P ${script}
            DEPENDS ${input} ${script}
            COMMENT "Baking ${input} as ${name}"
            VERBATIM)
    if(TARGET ${into})
        target_sources(${into} PRIVATE ${made})
        target_include_directories(${into} PUBLIC ${out_dir})
    else()
        set(${into} ${${into}} ${made} PARENT_SCOPE)
    endif()
endfunction()

# --- The real font, baked at build time -------------------------------------------
# render/sdffont.h draws Inter from a distance-field atlas. tools/bake_font.c
# (a small program of its own: stb_truetype and the C library, no SDL, no
# engine code) is built first, for the machine doing the build, and run once
# for each font file in assets/fonts/: it writes
# <build>/sdffont/sdffont_baked_<name>.c, the atlas, the glyphs and the kerning
# as constant C data (render/sdffont_baked.h). Those files are compiled into
# the shared engine below. The bake runs again only when a font file or the
# tool changes, and gives the same bytes every time (the engine.bake_font test).
# Always optimised: the distance fields take a quarter of a second at -O2 and
# several at -O0. Not perdia_target_settings: no sanitizers or dev switches in
# a build step, but the same warnings.
add_executable(perdia_bake_font tools/bake_font.c)
target_include_directories(perdia_bake_font PRIVATE src/third_party src)   # src: render/sdffont_baked.h, the list of glyphs
target_compile_options(perdia_bake_font PRIVATE -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
                       -Wstrict-prototypes -Wmissing-prototypes -ffp-contract=off)
target_link_libraries(perdia_bake_font PRIVATE m)
set(PERDIA_SDFFONT_FACES regular Inter-Regular.ttf semibold Inter-SemiBold.ttf)   # pairs: a C name, a file of assets/fonts/
set(PERDIA_SDFFONT_BAKED "")
set(sdffont_faces ${PERDIA_SDFFONT_FACES})
while(sdffont_faces)
    list(POP_FRONT sdffont_faces face_name face_file)
    set(face_in  ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${face_file})
    set(face_out ${CMAKE_CURRENT_BINARY_DIR}/sdffont/sdffont_baked_${face_name}.c)
    add_custom_command(
            OUTPUT  ${face_out}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/sdffont
            COMMAND perdia_bake_font ${face_in} ${face_out} ${face_name}
            DEPENDS perdia_bake_font ${face_in}
            COMMENT "Baking ${face_file} into a distance-field atlas"
            VERBATIM)
    list(APPEND PERDIA_SDFFONT_BAKED ${face_out})
endwhile()

# --- One game ------------------------------------------------------------------
# Builds the engine with the game in 'dir': a static library (the engine plus
# the game's code: the executable and the tests link the same one, so the
# tests exercise exactly the code that ships), the executable, the tests,
# and a target that copies shaders, data and assets beside them.
# --- The shared engine -----------------------------------------------------------
# The engine files that depend on no game (PERDIA_ENGINE_SHARED_SOURCES, above),
# compiled once. An OBJECT library is a set of compiled files, not an archive:
# each game's library takes the objects in, so the linker sees one library per
# game and the shared files may call the game-dependent ones freely. Its include
# path is src/ alone: no game's folder, lists or generated values.
add_library(perdia_shared OBJECT ${PERDIA_ENGINE_SHARED_SOURCES} ${PERDIA_SDFFONT_BAKED})   # the real font's baked faces: generated, game-free
target_include_directories(perdia_shared PRIVATE src)
target_link_libraries(perdia_shared PRIVATE SDL3::SDL3)
perdia_target_settings(perdia_shared)

# --- The engine as a library: perdia ---------------------------------------------
# The same objects as an ARCHIVE (a .a file) a host links against: a program
# that wants the window, the GPU, the 2D batch, the lit pass, the jobs and the
# generators, and no game (core/host.h is its runtime). src/ is its PUBLIC
# include folder and SDL3 a PUBLIC dependency, so
#     target_link_libraries(my_host PRIVATE perdia)
# is all a host needs (perdia_add_host below does that). The linker takes from
# an archive only the objects a program calls, so a host pays for what it uses.
# A game's library keeps taking the objects themselves (perdia_add_game), not
# this archive: the two never meet in one program, so nothing is defined twice.
# Built by default only in the engine's own build: a game that includes this
# file (add_subdirectory) builds it only if one of its own targets links it.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_library(perdia STATIC $<TARGET_OBJECTS:perdia_shared>)
else()
    add_library(perdia STATIC EXCLUDE_FROM_ALL $<TARGET_OBJECTS:perdia_shared>)
endif()
set_target_properties(perdia PROPERTIES LINKER_LANGUAGE C)   # (no source of its own to say which language links it)
target_include_directories(perdia PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
# 'm' is the C maths library (sin, pow, exp...), separate on Linux.
target_link_libraries(perdia PUBLIC SDL3::SDL3 m)

# perdia_add_host(<target> SOURCES <file>... [FOLDER <name>] [INCLUDES <folder>...] [SHADERS]
#                 [SHADER_SOURCES <file>...])
# A host program (a viewer, a headless tool: anything that is not a game)
# linked with perdia alone, built into <build>/<FOLDER>/ (default: the
# target's name). SHADERS: it draws through the GPU, so the engine's compiled
# shaders (and on Apple the .msl beside each) are copied into
# <build>/<FOLDER>/shaders/, where render/shader.c looks beside the program,
# as each game's folder gets them. Copied from the outputs the engine
# compiled once (perdia_shaders), by name and only when one changed: never
# compiled a second time. SHADER_SOURCES: the host's OWN GLSL shaders (.vert,
# .frag, .comp), compiled by perdia_add_shader into the same folder as
# <name>.spv (and <name>.msl on Apple), so shader_load and gpu_compute_load
# find them by that name; a name starting engine_, or an engine shader's
# name, is refused (one would hide the other). Relative SOURCES, INCLUDES
# and SHADER_SOURCES are read from the calling folder.
function(perdia_add_host target)
    cmake_parse_arguments(PARSE_ARGV 1 host "SHADERS" "FOLDER" "SOURCES;INCLUDES;SHADER_SOURCES")
    if(NOT host_SOURCES)
        message(FATAL_ERROR "perdia_add_host(${target}): no SOURCES")
    endif()
    if(NOT host_FOLDER)
        set(host_FOLDER ${target})
    endif()
    set(out ${CMAKE_BINARY_DIR}/${host_FOLDER})
    # sanitizer_suppressions.c straight into the program, as every game's and
    # test's (see add_executable in perdia_add_game for why).
    add_executable(${target} ${host_SOURCES} ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/core/sanitizer_suppressions.c)
    target_include_directories(${target} PRIVATE ${host_INCLUDES})
    target_link_libraries(${target} PRIVATE perdia)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${out})
    perdia_target_settings(${target})
    get_property(shaders GLOBAL PROPERTY PERDIA_SHADER_OUTPUTS)
    if(host_SHADERS)
        set(copied "")
        foreach(shader ${shaders})
            get_filename_component(shader_name ${shader} NAME)
            add_custom_command(OUTPUT ${out}/shaders/${shader_name}
                               COMMAND ${CMAKE_COMMAND} -E make_directory ${out}/shaders
                               COMMAND ${CMAKE_COMMAND} -E copy_if_different ${shader} ${out}/shaders/${shader_name}
                               DEPENDS ${shader}
                               COMMENT "Copying ${shader_name} beside ${target}"
                               VERBATIM)
            list(APPEND copied ${out}/shaders/${shader_name})
        endforeach()
        add_custom_target(${target}_shaders DEPENDS ${copied})
        # The copies DEPEND on files the engine's folder compiles (perdia_shaders):
        # from another folder (a host in a project of its own) a Makefile build has
        # no rule for them here, so the copying target must wait for that one.
        add_dependencies(${target}_shaders perdia_shaders)
        add_dependencies(${target} ${target}_shaders)
    endif()
    if(host_SHADER_SOURCES)
        set(own "")
        foreach(source ${host_SHADER_SOURCES})
            get_filename_component(source "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            get_filename_component(shader_name ${source} NAME)
            if(shader_name MATCHES "^engine_")
                message(FATAL_ERROR "perdia_add_host(${target}): SHADER_SOURCES: ${shader_name}: names starting engine_ are the engine's; choose another")
            endif()
            foreach(engine_shader ${shaders})
                get_filename_component(engine_name ${engine_shader} NAME)
                if(engine_name STREQUAL "${shader_name}.spv")
                    message(FATAL_ERROR "perdia_add_host(${target}): SHADER_SOURCES: ${shader_name} is the name of an engine shader; choose another")
                endif()
            endforeach()
            perdia_add_shader(${source} ${out}/shaders/${shader_name}.spv "Compiling ${target}'s shader ${shader_name}" made)
            list(APPEND own ${made})
        endforeach()
        add_custom_target(${target}_own_shaders DEPENDS ${own})
        add_dependencies(${target} ${target}_own_shaders)
    endif()
endfunction()

# --- Which engine was built --------------------------------------------------
# The engine's git commit (short hash; "-dirty" when tracked files have
# uncommitted changes; "unknown" without git or without a .git here, as in a
# release tarball). Read at configure time and written into each game's
# generated perdia_version.h (perdia_add_game), which only startup.c and
# core/project.c include: a new commit recompiles those two files, not the engine. Not a definition on
# every target for that reason.
set(PERDIA_ENGINE_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/.git)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
                    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                    OUTPUT_VARIABLE engine_commit RESULT_VARIABLE engine_commit_result
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(engine_commit_result EQUAL 0 AND NOT engine_commit STREQUAL "")
        set(PERDIA_ENGINE_COMMIT ${engine_commit})
        execute_process(COMMAND ${GIT_EXECUTABLE} status --porcelain --untracked-files=no
                        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                        OUTPUT_VARIABLE engine_changes ERROR_QUIET)
        if(NOT engine_changes STREQUAL "")
            string(APPEND PERDIA_ENGINE_COMMIT "-dirty")
        endif()
    endif()
endif()
message(STATUS "PerDia Engine ${PROJECT_VERSION}, commit ${PERDIA_ENGINE_COMMIT}, in ${CMAKE_CURRENT_SOURCE_DIR}")

# Outside libraries (PERDIA_GAME_LIBRARY_DIRS, PERDIA_GAME_LIBRARIES,
# PERDIA_GAME_INCLUDE_DIRS in a game's game.cmake): code that is not the
# engine's, built with the game and linked into the game's own library
# (perdia_core_<id>), so the program and its tests see it. Decided 2026-12-19:
# the engine's own library targets (perdia, perdia_shared) never link one, and
# the engine names none; only a game that asks for a library gets it.
#
# perdia_outside_dir(<id> <variable> <folder>) puts <folder> (a CMake project)
# into this build with add_subdirectory, ONCE however many games name it, and
# sets <result> to its absolute path. It is built with its own flags (this
# file's warning flags are set per target, and never reach it) and as a
# SYSTEM directory, so its headers do not warn in the game's zero-warning build.
function(perdia_outside_dir game variable folder result)
    get_filename_component(abs "${folder}" ABSOLUTE BASE_DIR "${PERDIA_GAME_DIR}")
    if(NOT EXISTS "${abs}/CMakeLists.txt")
        message(FATAL_ERROR "${game}: ${variable}: ${folder} is not a CMake project (no CMakeLists.txt at ${abs}). "
                "A path is relative to the game's folder (${PERDIA_GAME_DIR}) or absolute.")
    endif()
    get_property(done GLOBAL PROPERTY PERDIA_OUTSIDE_DIRS)
    if(NOT abs IN_LIST done)
        # A binary folder of its own: the folder's name, and a short hash of its path (two folders may share a name).
        string(SHA256 hash "${abs}")
        string(SUBSTRING "${hash}" 0 8 hash)
        get_filename_component(name "${abs}" NAME)
        add_subdirectory("${abs}" "${CMAKE_CURRENT_BINARY_DIR}/outside/${name}-${hash}" SYSTEM)
        set_property(GLOBAL APPEND PROPERTY PERDIA_OUTSIDE_DIRS "${abs}")
    endif()
    set(${result} "${abs}" PARENT_SCOPE)
endfunction()

function(perdia_add_game dir)
    get_filename_component(dir "${dir}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    unset(PERDIA_GAME_NEEDS_ENGINE)
    unset(PERDIA_GAME_GENERATED)        # optional: files the game's own build steps make (full paths), compiled with it
    unset(PERDIA_GAME_TOOLS)            # optional: the game's own command-line tools (tools/<name>.c), built on request as perdia_<id>_<name>
    unset(PERDIA_GAME_DEFINITIONS)      # optional: compile definitions for the game's code and its tests
    unset(PERDIA_GAME_ASSET_FOLDERS)    # optional: more folders of assets/ to copy beside the game (besides sprites, backgrounds, music, sfx)
    unset(PERDIA_GAME_TEST_SOURCES)     # optional: files of the game's own (relative to its folder) linked into EVERY one of its tests: shared helpers
    unset(PERDIA_GAME_VERSION)          # optional: the game's version (--version, the release's name); default: the top-level project's VERSION
    unset(PERDIA_GAME_RELEASE_FILES)    # optional: files of the game's own (relative to its folder) put at the top of its release folder: LICENSE...
    unset(PERDIA_GAME_SHADERS)          # optional: the game's own GLSL shaders (relative to its folder), compiled beside the engine's
    unset(PERDIA_GAME_SLOW_TESTS)       # optional: the names in PERDIA_GAME_TESTS that take over a second: they get the ctest label "slow" (the quick tier skips them)
    unset(PERDIA_GAME_TIDY_TESTS)       # optional: ON = the tidy target analyses the game's tests/*.c too (TD-019)
    unset(PERDIA_GAME_PICTURES)         # optional: the game's views file (relative to its folder): its pictures checked against approved ones (<id>.pictures)
    unset(PERDIA_GAME_APPROVED)         # optional: the folder of its approved pictures (relative to its folder; default approved)
    unset(PERDIA_GAME_BAKE_TEXT)        # optional: text files baked into the program, pairs "<file> <C name>" (perdia_bake_text)
    unset(PERDIA_GAME_LIBRARY_DIRS)     # optional: folders of CMake projects (relative to the game's folder, or absolute) built with the game: an outside library's sources
    unset(PERDIA_GAME_LIBRARIES)        # optional: what the game's library, program and tests link: targets (from the folders above), or the absolute path of a built library
    unset(PERDIA_GAME_INCLUDE_DIRS)     # optional: more include folders (relative to the game's folder, or absolute), as system headers: for a library already built
    unset(PERDIA_GAME_LIBRARY_NEEDS)    # optional: pairs "<a folder of PERDIA_GAME_LIBRARY_DIRS, as written> <version>": its project() VERSION must be at least that
    set(PERDIA_GAME_DIR ${dir})         # for game.cmake: the game's own folder
    # A build folder keeps PERDIA_GAMES from when it was made (a CACHE value), so
    # a folder named there may since have gone (the three starters, 0.38): say
    # how to take the engine's current list instead of failing in include().
    if(NOT EXISTS ${dir}/game.cmake)
        message(FATAL_ERROR "PERDIA_GAMES names ${dir}, which has no game.cmake. A build folder keeps the list it was "
                "made with: configure again with -U PERDIA_GAMES (or -DPERDIA_GAMES=...) to take the current one "
                "(CLion: Tools > CMake > Reset Cache and Reload Project).")
    endif()
    include(${dir}/game.cmake)   # sets PERDIA_GAME_ID, PERDIA_GAME_EXE, PERDIA_GAME_SOURCES, PERDIA_GAME_TESTS, PERDIA_GAME_NEEDS_ENGINE
    # PERDIA_GAME_NEEDS_ENGINE is the engine version a game needs. With several
    # checkouts of the engine on one machine a game can find an older one
    # (../perdia-engine, or PERDIA_ENGINE_DIR), and would fail later with a missing
    # header or function: so a newer need than this engine's stops here, and
    # the message names the folder used. An older or equal need, or none, passes.
    if(DEFINED PERDIA_GAME_NEEDS_ENGINE AND PERDIA_GAME_NEEDS_ENGINE VERSION_GREATER PROJECT_VERSION)
        message(FATAL_ERROR "${PERDIA_GAME_ID} needs PerDia Engine ${PERDIA_GAME_NEEDS_ENGINE} (PERDIA_GAME_NEEDS_ENGINE in its game.cmake), "
                "but the engine used is ${PROJECT_VERSION}, in ${CMAKE_CURRENT_SOURCE_DIR}. "
                "Update that engine (CHANGELOG.md says what each version changed), or point PERDIA_ENGINE_DIR at a newer one.")
    endif()
    set(id ${PERDIA_GAME_ID})
    # Outside libraries: add each folder once, then check what the game links
    # and the versions it needs, before anything is built (every message names
    # the game, the variable and the path).
    set(outside_dirs "")      # the folders as written ...
    set(outside_abs "")       # ... and, at the same places, their absolute paths
    foreach(folder ${PERDIA_GAME_LIBRARY_DIRS})
        perdia_outside_dir(${id} PERDIA_GAME_LIBRARY_DIRS "${folder}" abs)
        list(APPEND outside_dirs "${folder}")
        list(APPEND outside_abs "${abs}")
    endforeach()
    set(outside_links "")
    foreach(lib ${PERDIA_GAME_LIBRARIES})
        if(lib MATCHES "^-" OR TARGET ${lib})
            list(APPEND outside_links ${lib})
        elseif(IS_ABSOLUTE "${lib}" AND EXISTS "${lib}")
            list(APPEND outside_links "${lib}")
        else()
            message(FATAL_ERROR "${id}: PERDIA_GAME_LIBRARIES: ${lib} is not a target (none of that name is made by "
                    "PERDIA_GAME_LIBRARY_DIRS or the game.cmake) and not the absolute path of a library file.")
        endif()
    endforeach()
    set(outside_includes "")
    foreach(folder ${PERDIA_GAME_INCLUDE_DIRS})
        get_filename_component(abs "${folder}" ABSOLUTE BASE_DIR "${dir}")
        if(NOT IS_DIRECTORY "${abs}")
            message(FATAL_ERROR "${id}: PERDIA_GAME_INCLUDE_DIRS: ${folder} is not a folder (looked at ${abs}).")
        endif()
        list(APPEND outside_includes "${abs}")
    endforeach()
    list(LENGTH PERDIA_GAME_LIBRARY_NEEDS needs_count)
    math(EXPR needs_odd "${needs_count} % 2")
    if(needs_odd)
        message(FATAL_ERROR "${id}: PERDIA_GAME_LIBRARY_NEEDS holds pairs, a folder and a version each; it has ${needs_count} words")
    endif()
    set(needs ${PERDIA_GAME_LIBRARY_NEEDS})
    while(needs)
        list(POP_FRONT needs needs_folder needs_version)
        if(NOT needs_folder IN_LIST outside_dirs)
            message(FATAL_ERROR "${id}: PERDIA_GAME_LIBRARY_NEEDS: ${needs_folder} is not in PERDIA_GAME_LIBRARY_DIRS "
                    "(write it as it is written there).")
        endif()
        list(FIND outside_dirs "${needs_folder}" needs_at)
        list(GET outside_abs ${needs_at} needs_abs)
        get_directory_property(found_version DIRECTORY "${needs_abs}" DEFINITION PROJECT_VERSION)
        if(NOT found_version OR found_version VERSION_LESS needs_version)
            message(FATAL_ERROR "${id} needs ${needs_folder} ${needs_version} or later (PERDIA_GAME_LIBRARY_NEEDS in its game.cmake), "
                    "but ${needs_abs} is ${found_version}.")
        endif()
        message(STATUS "${id}: ${needs_folder} ${found_version} (needs ${needs_version})")
    endwhile()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${id})
    set(core perdia_core_${id})
    list(TRANSFORM PERDIA_GAME_SOURCES PREPEND ${dir}/)
    # The versions, for --version (core/startup.h) and the release's name:
    # written into the build folder as a header. file(CONFIGURE) rewrites it
    # only when its text changes, so a configure does not rebuild everything.
    # CMAKE_PROJECT_VERSION is the TOP-LEVEL project's: a game in its own
    # repository gets its own version, an example game here the engine's.
    if(NOT DEFINED PERDIA_GAME_VERSION)
        set(PERDIA_GAME_VERSION ${CMAKE_PROJECT_VERSION})
    endif()
    file(CONFIGURE OUTPUT ${out}/generated/perdia_version.h CONTENT
         "/* Written by CMake (perdia_add_game): the versions --version prints, and the engine's commit. */\n#pragma once\n#define PERDIA_GAME_VERSION \"${PERDIA_GAME_VERSION}\"\n#define PERDIA_ENGINE_VERSION  \"${PROJECT_VERSION}\"\n#define PERDIA_ENGINE_COMMIT   \"${PERDIA_ENGINE_COMMIT}\"\n")

    # Tuning: the engine's numbers have defaults (src/core/tuning_engine.cfg);
    # the game's data/tuning.cfg holds its own numbers and any defaults it
    # changes. tools/bake_tuning.py checks both against their lists and
    # writes them as C into the build folder, so every build (Release too)
    # plays the files' values. A typo stops the build.
    set(engine_tuning ${CMAKE_CURRENT_SOURCE_DIR}/src/core/tuning_engine_list.h ${CMAKE_CURRENT_SOURCE_DIR}/src/core/tuning_engine.cfg)
    set(tuning_values ${out}/generated/tuning_values.h)
    # (A big game may split its list into game/tuning_list_<part>.h files,
    # included from game/tuning_list.h: the bake must run again when one changes.)
    file(GLOB tuning_lists CONFIGURE_DEPENDS ${dir}/game/tuning_list*.h)
    add_custom_command(
            OUTPUT  ${tuning_values}
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
                    ${dir}/game/tuning_list.h ${dir}/data/tuning.cfg ${tuning_values} ${engine_tuning}
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
                    ${tuning_lists} ${dir}/data/tuning.cfg ${engine_tuning}
            COMMENT "Baking ${id}/data/tuning.cfg"
            VERBATIM)

    # Optional lists (game/sfx.def, music.def, actions.def, settings.def,
    # events.def, stats.def, sounds.def, art.def, modes.def) and the optional
    # craft header (game/ship.h: the default is one unnamed craft, for a game
    # with none to choose): a game may have its own or take the engine's
    # default (src/defaults/game/).
    # The engine's files never find either one directly: "game/sfx.def" finds
    # a one-line WRAPPER written here into the build folder, which includes
    # the game's list if it has one and the default if not. Why: a compiler
    # remembers only the files a source DID include. If "game/sfx.def" were
    # found by search order alone, a list the game adds later would go
    # unnoticed (sfx.c last read the default, which did not change), and the
    # program would mix two lists (TECH_DEBT TD-020). The glob is
    # CONFIGURE_DEPENDS: when one of these names appears in or leaves the
    # game's folder, the next build re-runs CMake first; the wrapper's text
    # then changes, file(CONFIGURE) rewrites it, and everything that included
    # it is compiled again. (A glob of plain names matches the files present.)
    set(optional_lists sfx.def music.def actions.def settings.def events.def stats.def sounds.def art.def modes.def ship.h)
    set(optional_patterns ${optional_lists})
    list(TRANSFORM optional_patterns PREPEND ${dir}/game/)
    file(GLOB game_optional_lists CONFIGURE_DEPENDS ${optional_patterns})
    foreach(name ${optional_lists})
        if(${dir}/game/${name} IN_LIST game_optional_lists)
            set(list_file ${dir}/game/${name})
        else()
            set(list_file ${CMAKE_CURRENT_SOURCE_DIR}/src/defaults/game/${name})
        endif()
        file(CONFIGURE OUTPUT ${out}/lists/game/${name} CONTENT
             "/* Written by CMake (perdia_add_game): the game's list if it has one, else the engine's default. */\n#include \"${list_file}\"\n")
    endforeach()

    # Text files baked into the program (PERDIA_GAME_BAKE_TEXT: "<file> <C name>"
    # pairs, the file relative to the game's folder): each becomes
    # generated/baked/<C name>.h and .c, so the game includes "baked/<C name>.h".
    list(LENGTH PERDIA_GAME_BAKE_TEXT bake_count)
    math(EXPR bake_odd "${bake_count} % 2")
    if(bake_odd)
        message(FATAL_ERROR "${id}: PERDIA_GAME_BAKE_TEXT holds pairs, a file and a C name each; it has ${bake_count} words")
    endif()
    set(PERDIA_BAKE_TEXT_DIR ${out}/generated)
    set(baked_text "")
    while(PERDIA_GAME_BAKE_TEXT)
        list(POP_FRONT PERDIA_GAME_BAKE_TEXT bake_file bake_name)
        perdia_bake_text(baked_text ${bake_file} ${bake_name})
    endwhile()

    # The game-dependent engine files and the game's own, plus the shared
    # engine's objects (compiled once, for every game: perdia_shared).
    add_library(${core} STATIC ${PERDIA_ENGINE_GAME_SOURCES} $<TARGET_OBJECTS:perdia_shared> ${PERDIA_GAME_SOURCES} ${PERDIA_GAME_GENERATED} ${baked_text} ${tuning_values})
    # PUBLIC: anything linking the library also gets these include paths and
    # SDL3. 'src' lets us write #include "core/app.h"; '${dir}' makes
    # "game/world.h" THIS game's; the generated folder holds its tuning values.
    # '${out}/lists' comes BEFORE the game's folder: its game/ holds the
    # wrappers of the four optional lists (above), so "game/sfx.def" is
    # always the wrapper, which names the game's list or the default.
    target_include_directories(${core} PUBLIC src ${out}/lists ${dir} ${out}/generated)
    # Debug builds re-read the SOURCE tree's tuning file (F7), so an edit can
    # be tried at once, before a rebuild bakes it in.
    target_compile_definitions(${core} PRIVATE $<$<CONFIG:Debug>:PERDIA_TUNING_FILE="${dir}/data/tuning.cfg">
                               $<$<CONFIG:Debug>:PERDIA_ENGINE_TUNING_FILE="${CMAKE_CURRENT_SOURCE_DIR}/src/core/tuning_engine.cfg">)
    if(PERDIA_GAME_DEFINITIONS)
        target_compile_definitions(${core} PUBLIC ${PERDIA_GAME_DEFINITIONS})   # PUBLIC: the tests get them too
    endif()
    # 'm' is the C maths library (sin, pow, exp...), separate on Linux.
    target_link_libraries(${core} PUBLIC SDL3::SDL3 m)
    # The game's outside libraries: PUBLIC, so the program and the tests that link ${core} see them.
    if(outside_links)
        target_link_libraries(${core} PUBLIC ${outside_links})
    endif()
    if(outside_includes)
        target_include_directories(${core} SYSTEM PUBLIC ${outside_includes})
    endif()
    perdia_target_settings(${core})

    # sanitizer_suppressions.c is compiled straight into each EXECUTABLE, not
    # into the library: a linker only pulls an object file out of a static
    # library when something CALLS a function in it, and nothing calls
    # __lsan_default_suppressions (the sanitizer looks it up itself at exit).
    add_executable(${PERDIA_GAME_EXE} src/main.c src/core/sanitizer_suppressions.c)
    set(programs ${PERDIA_GAME_EXE})

    # Tests: the engine's own, then the game's (its tests/ folder). Run with
    # ctest --test-dir build --output-on-failure; each is named <game>.<test>.
    # The engine's tests (PERDIA_TESTS, above): none in a game's own build;
    # all of them with the first game; the per-game ones
    # (PERDIA_ENGINE_TESTS_PER_GAME) with each other game only when full.
    get_property(engine_tests_done GLOBAL PROPERTY PERDIA_ENGINE_TESTS_DONE)
    set(engine_tests "")
    if(NOT PERDIA_ENGINE_CHECKS)
        # a game's own build: its own tests only
    elseif(NOT engine_tests_done)
        set(engine_tests ${PERDIA_ENGINE_TESTS})
        set_property(GLOBAL PROPERTY PERDIA_ENGINE_TESTS_DONE ON)
    elseif(PERDIA_SLOW_CHECKS)
        set(engine_tests ${PERDIA_ENGINE_TESTS_PER_GAME})
    endif()
    foreach(t ${engine_tests})
        add_executable(test_${id}_${t} tests/test_${t}.c ${PERDIA_TEST_COMMON})
        add_test(NAME ${id}.${t} COMMAND test_${id}_${t})
        if(t IN_LIST PERDIA_ENGINE_SLOW_TESTS)
            set_tests_properties(${id}.${t} PROPERTIES LABELS slow)
        endif()
        list(APPEND programs test_${id}_${t})
    endforeach()
    # The interface's test reads the two style files the engine ships
    # (assets/styles/) from the source tree: it is told where they are.
    if(TARGET test_${id}_ui_screen)
        target_compile_definitions(test_${id}_ui_screen PRIVATE PERDIA_STYLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/styles")
    endif()
    # The cloud deck's test holds its CPU copy's constants to the shader's (both texts, from the source tree).
    if(TARGET test_${id}_depth3d_clouds)
        target_compile_definitions(test_${id}_depth3d_clouds PRIVATE PERDIA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    # The transform's test holds its C copy of the shader to the shader's constants (engine_fft_lines.glsl, the .comp files).
    if(TARGET test_${id}_fft)
        target_compile_definitions(test_${id}_fft PRIVATE PERDIA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    # The neighbour grid's test holds its C copy of the scan shader to the shaders' constants.
    if(TARGET test_${id}_neighbours)
        target_compile_definitions(test_${id}_neighbours PRIVATE PERDIA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    # The sea's test reads the lit pass's compiled pixel shader (its blocks
    # against the pipelines' counts) and the shaders' sources (the lights' caps).
    if(TARGET test_${id}_depth3d_sea)
        target_compile_definitions(test_${id}_depth3d_sea PRIVATE
                                   PERDIA_SHADER_BUILD_DIR="${CMAKE_BINARY_DIR}/shaders"
                                   PERDIA_SHADER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders")
        add_dependencies(test_${id}_depth3d_sea perdia_shaders)
    endif()
    list(TRANSFORM PERDIA_GAME_TEST_SOURCES PREPEND ${dir}/)
    foreach(t ${PERDIA_GAME_TESTS})
        add_executable(test_${id}_${t} ${dir}/tests/test_${t}.c ${PERDIA_GAME_TEST_SOURCES} ${PERDIA_TEST_COMMON})
        target_include_directories(test_${id}_${t} PRIVATE tests)   # test_common.h
        add_test(NAME ${id}.${t} COMMAND test_${id}_${t})
        if(t IN_LIST PERDIA_GAME_SLOW_TESTS)
            set_tests_properties(${id}.${t} PROPERTIES LABELS slow)
        endif()
        list(APPEND programs test_${id}_${t})
    endforeach()

    # The game's own tools (a replay fingerprint, a sound dump...): not built
    # by default: cmake --build build --target perdia_<id>_<name>
    foreach(t ${PERDIA_GAME_TOOLS})
        add_executable(perdia_${id}_${t} EXCLUDE_FROM_ALL ${dir}/tools/${t}.c src/core/sanitizer_suppressions.c)
        list(APPEND programs perdia_${id}_${t})
    endforeach()

    # What the game needs at run time, copied beside its programs:
    # copy_directory_if_different only copies files that changed, and the
    # target runs on every build, so a replaced file shows up after the next build.
    # The engine's shaders are copied BY NAME (not the whole of <build>/shaders):
    # a file left there by an older build (a game's shader compiled there
    # before 0.26) is never copied over the game's own.
    set(copies COMMAND ${CMAKE_COMMAND} -E make_directory ${out}/shaders
               COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PERDIA_SHADER_OUTPUTS} ${out}/shaders/
               COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${dir}/data ${out}/data)
    foreach(assets sprites backgrounds music sfx ${PERDIA_GAME_ASSET_FOLDERS})
        if(EXISTS ${dir}/assets/${assets})
            list(APPEND copies COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${dir}/assets/${assets} ${out}/assets/${assets})
        endif()
    endforeach()
    add_custom_target(perdia_assets_${id} ${copies} COMMENT "Copying ${id}'s shaders, data and assets next to its executable")
    add_dependencies(perdia_assets_${id} perdia_shaders)

    # The game's own shaders (PERDIA_GAME_SHADERS), compiled to SPIR-V straight
    # into ITS shaders/ folder, beside the engine's: render/shader.h's
    # shader_load finds both by name, and the release takes the folder whole.
    # Each game's go to its own folder, so two games may use the same names;
    # a name of the engine's own is refused (one would hide the other).
    set(game_spvs "")
    foreach(shader ${PERDIA_GAME_SHADERS})
        get_filename_component(shader_name ${shader} NAME)
        if(shader_name MATCHES "^engine_")
            message(FATAL_ERROR "${id}: PERDIA_GAME_SHADERS: ${shader_name}: names starting engine_ are the engine's; choose another")
        endif()
        foreach(engine_shader ${PERDIA_SHADERS})
            get_filename_component(engine_name ${engine_shader} NAME)
            if(shader_name STREQUAL engine_name)
                message(FATAL_ERROR "${id}: PERDIA_GAME_SHADERS: ${shader_name} is the name of an engine shader; choose another")
            endif()
        endforeach()
        perdia_add_shader(${dir}/${shader} ${out}/shaders/${shader_name}.spv
                        "Compiling ${id}'s shader ${shader_name}" made)
        list(APPEND game_spvs ${made})
    endforeach()
    if(game_spvs)
        add_custom_target(perdia_shaders_${id} DEPENDS ${game_spvs})
        add_dependencies(perdia_assets_${id} perdia_shaders_${id})
    endif()

    # A release (tools/release/package.sh): "cmake --install <build>
    # --component <id> --prefix <folder>" puts the game in <folder>/game/ in
    # the layout it has in the build folder (the program, shaders/, data/,
    # assets/) and its release files at the top. The program finds its
    # libraries in <folder>/lib/ (the RPATH, a search path written into the
    # program: $ORIGIN is the program's own folder); the build folder's copy
    # keeps the path CMake gives it.
    set_target_properties(${PERDIA_GAME_EXE} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    install(TARGETS ${PERDIA_GAME_EXE} RUNTIME DESTINATION game COMPONENT ${id})
    install(DIRECTORY ${out}/shaders ${out}/data ${out}/assets DESTINATION game COMPONENT ${id} OPTIONAL)
    # The game's own release files keep their paths from its folder
    # (assets/LICENSE goes to <release>/assets/LICENSE), so two of the same
    # name do not meet; tools/release/release_files.cmake has the rule.
    foreach(f ${PERDIA_GAME_RELEASE_FILES})
        perdia_release_place("${f}" ${PERDIA_GAME_EXE} place)
        if(place MATCHES "^ERROR: (.*)")
            message(FATAL_ERROR "${id}: PERDIA_GAME_RELEASE_FILES: ${CMAKE_MATCH_1}")
        endif()
        string(REGEX REPLACE "/+$" "" f "${f}")
        if(IS_DIRECTORY ${dir}/${f})
            install(DIRECTORY ${dir}/${f} DESTINATION ${place} COMPONENT ${id})
        elseif(EXISTS ${dir}/${f})
            install(FILES ${dir}/${f} DESTINATION ${place} COMPONENT ${id})
        else()
            message(FATAL_ERROR "${id}: PERDIA_GAME_RELEASE_FILES: ${f} is not in ${dir}")
        endif()
    endforeach()

    foreach(program ${programs})
        target_link_libraries(${program} PRIVATE ${core})
        set_target_properties(${program} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${out})
        add_dependencies(${program} perdia_assets_${id})
        perdia_target_settings(${program})
    endforeach()

    # The bake refuses a tuning file with a name that is in neither list, read
    # against THIS game's list (tests/data/tuning_bad.cfg: that one mistake).
    # The test passes when the tool prints that refusal, not on any failure: a
    # Python error or a missing file prints something else. (With
    # PASS_REGULAR_EXPRESSION ctest looks at the output only, not the exit
    # code. A game with numbers of its own is also told they have no value;
    # that refusal has its own test, engine.tuning_parts_missing.)
    add_test(NAME ${id}.tuning_bake_rejects COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
             ${dir}/game/tuning_list.h ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/tuning_bad.cfg ${out}/tuning_bad_out.h ${engine_tuning})
    set_tests_properties(${id}.tuning_bake_rejects PROPERTIES
            PASS_REGULAR_EXPRESSION "tuning_bad\\.cfg:[0-9]+: unknown name 'no_such_number'")
    # No file or function may grow past the size limits (tools/check_sizes.py).
    add_test(NAME ${id}.sizes COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_sizes.py ${dir})
    # Budgets as tests (tools/budgets.cfg, tools/budget.py): a test for each scene of this game's program, in the
    # builds that have the scenes (a Debug build, or PERDIA_MEDIA). Counts and bytes are judged by the quick test
    # <id>.budget.<scene>; times by <id>.budget_time.<scene> (label slow), only on the machine the file names.
    # Both run the scene on the GPU and are skipped (exit 77) with none.
    set(budget_file ${CMAKE_CURRENT_SOURCE_DIR}/tools/budgets.cfg)
    if(PERDIA_ENGINE_CHECKS AND EXISTS ${budget_file} AND (CMAKE_BUILD_TYPE STREQUAL "Debug" OR PERDIA_MEDIA))
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${budget_file})
        file(STRINGS ${budget_file} budget_scene_lines REGEX "^scene ")
        foreach(line ${budget_scene_lines})
            separate_arguments(words UNIX_COMMAND "${line}")
            list(GET words 1 budget_scene)
            list(GET words 2 budget_program)
            if(budget_program STREQUAL id)
                add_test(NAME ${id}.budget.${budget_scene} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/budget.py
                         check ${CMAKE_BINARY_DIR} ${budget_scene} --file ${budget_file})
                add_test(NAME ${id}.budget_time.${budget_scene} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/budget.py
                         check ${CMAKE_BINARY_DIR} ${budget_scene} --file ${budget_file} --times)
                set_tests_properties(${id}.budget.${budget_scene} PROPERTIES SKIP_RETURN_CODE 77 RESOURCE_LOCK perdia_gpu_window)
                set_tests_properties(${id}.budget_time.${budget_scene} PROPERTIES SKIP_RETURN_CODE 77 LABELS slow RESOURCE_LOCK perdia_gpu_window)
            endif()
        endforeach()
    endif()
    # A game's shots file (docs/media/shots.cfg: its README's pictures and
    # clips, tools/capture_media.py) must read cleanly. Only if it has one.
    if(EXISTS ${dir}/docs/media/shots.cfg)
        add_test(NAME ${id}.shots COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/capture_media.py
                 --check ${dir}/docs/media/shots.cfg)
    endif()

    # A game's picture checks (core/picture_check.h, tests/picture_run.c): each
    # view of its views file rendered as a steady snapshot run and compared with
    # its approved picture, <approved>/<GPU backend>/<view>.png. Approving is
    # PERDIA_APPROVE=<view>|all on the test. Skipped (77) with no GPU, in a
    # build without snapshot runs, or when no picture is approved for the
    # backend. One GPU run at a time (RESOURCE_LOCK), and slow: about two
    # seconds a view.
    if(PERDIA_GAME_PICTURES)
        if(NOT TARGET perdia_picture_check)
            add_executable(perdia_picture_check tests/picture_run.c src/core/sanitizer_suppressions.c)
            target_link_libraries(perdia_picture_check PRIVATE perdia)
            perdia_target_settings(perdia_picture_check)
        endif()
        if(NOT PERDIA_GAME_APPROVED)
            set(PERDIA_GAME_APPROVED approved)
        endif()
        add_test(NAME ${id}.pictures COMMAND perdia_picture_check ${dir}/${PERDIA_GAME_PICTURES} $<TARGET_FILE:${PERDIA_GAME_EXE}>
                 ${dir}/${PERDIA_GAME_APPROVED} ${out}/pictures WORKING_DIRECTORY ${out})
        set_tests_properties(${id}.pictures PROPERTIES SKIP_RETURN_CODE 77 LABELS "slow;pictures" RESOURCE_LOCK perdia_gpu_window TIMEOUT 600)
    endif()

    # For the lists below (a function's variables vanish when it returns;
    # a GLOBAL property stays).
    set_property(GLOBAL APPEND PROPERTY PERDIA_GAME_IDS ${id})
    set_property(GLOBAL APPEND PROPERTY PERDIA_GAME_FOLDERS ${dir})
    if(PERDIA_GAME_TIDY_TESTS)
        set_property(GLOBAL APPEND PROPERTY PERDIA_GAME_TIDY_TEST_FOLDERS ${dir})
    endif()
endfunction()

# The checks of the engine and the repository below (PERDIA_TESTS: not in a
# game's own build; the slow ones only when full).
if(PERDIA_ENGINE_CHECKS)
    # A game's release files keep their paths, and none replaces the release's own parts.
    add_test(NAME engine.release_files COMMAND ${CMAKE_COMMAND} -DMODULE=${CMAKE_CURRENT_SOURCE_DIR}/tools/release/release_files.cmake
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_release_files.cmake)
    # The media tool (tools/capture_media.py) reads a shots file as meant and
    # refuses each kind of mistake, with no game and no display; the example
    # games' shots files (docs/media/shots-<game>.cfg) must read cleanly.
    file(GLOB engine_shots ${CMAKE_CURRENT_SOURCE_DIR}/docs/media/shots-*.cfg)
    add_test(NAME engine.capture_media COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_capture_media.py ${engine_shots})
    # The tiers exist: ctest's label "slow" lists the document and generated-file
    # checks (see "Test tiers"), so a change that drops the label is noticed.
    add_test(NAME engine.test_tiers COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR} -N -L slow)
    set_tests_properties(engine.test_tiers PROPERTIES PASS_REGULAR_EXPRESSION "engine\\.docs.*engine\\.api_reference")
    # One test of the engine alone: its strings hold no game's words (tools/check_words.py).
    add_test(NAME engine.words COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_words.py)
    # The engine's parts stay apart: no file includes a header of a part its own
    # does not need, and every file in src/ is in exactly one part's list above
    # (tools/check_parts.py; --list prints each header's part).
    add_test(NAME engine.parts COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_parts.py)
    # Every description (core/describe.h) names each field of its struct, by
    # name: a field added to a struct and not to its description is found even
    # where it hides in padding desc_check cannot see (tools/check_describe.py).
    add_test(NAME engine.describe_names COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_describe.py)
    # The engine's MCP server (tools/perdia_mcp.py), spoken to over pipes by a test client
    # (tests/check_mcp_server.py): the protocol's two openings, its errors, refused arguments, a
    # time-out and a cancellation, every tool against a fake game and stub cmake and ctest (no window,
    # no GPU). Then, in the engine's own build with halls and labs: a dump, a why, a playtest and its
    # replay against halls (slow), and one hidden snapshot of a lab (slow, the GPU).
    add_test(NAME engine.mcp_server COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_mcp_server.py
             quick --work ${CMAKE_CURRENT_BINARY_DIR}/mcp_check)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND "halls" IN_LIST PERDIA_GAMES AND "labs" IN_LIST PERDIA_GAMES)
        add_test(NAME engine.mcp_server_halls COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_mcp_server.py
                 halls --build ${CMAKE_BINARY_DIR})
        add_test(NAME engine.mcp_server_snapshot COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_mcp_server.py
                 snapshot --build ${CMAKE_BINARY_DIR})
        set_tests_properties(engine.mcp_server_halls engine.mcp_server_snapshot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
        set_tests_properties(engine.mcp_server_halls PROPERTIES LABELS slow)
        set_tests_properties(engine.mcp_server_snapshot PROPERTIES LABELS "slow;pictures" RESOURCE_LOCK perdia_gpu_window)
    endif()
    # The documents hold: every relative link in docs/ and the top-level .md files
    # resolves, every snippet marked <!-- from: path --> is verbatim in that file,
    # and the guide's contents table lists each chapter's titles (tools/check_docs.py).
    add_test(NAME engine.docs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_docs.py)
    # Every public header has its entry in the API reference, docs/reference/
    # (tools/api_index.py: --write makes the pages again after a change).
    add_test(NAME engine.api_reference COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/api_index.py --check)
    # The reference's parser reads a made-up header (tests/data/api_fixture.h) as
    # meant: comments, groups, #ifdef, macros, inline functions, structs.
    add_test(NAME engine.api_index_parse COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_api_index.py)
    # tools/new_game.py makes game repositories from the starter (starter/):
    # every file there, no starter name left, a second run refused, and CMake
    # configures the new game against this engine (tests/check_new_game.py);
    # with --host a viewer from the host starter (host_starter/), configured,
    # built and its tests run; with --science projects that link PerDia
    # Science, configured when a copy of it is found.
    # Only in the engine's own build: a game's build does not test the engine's tools.
    if(PERDIA_SLOW_CHECKS AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        add_test(NAME engine.new_game COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_new_game.py
                 --work ${CMAKE_CURRENT_BINARY_DIR}/new_game_check --cmake ${CMAKE_COMMAND}
                 --generator ${CMAKE_GENERATOR} --make-program ${CMAKE_MAKE_PROGRAM} --cc ${CMAKE_C_COMPILER})
        set_tests_properties(engine.new_game PROPERTIES TIMEOUT 900)   # a few seconds to minutes: configures side by side, and a viewer built (the engine's library once more)
    endif()
    # A game that links a library that is not the engine's (PERDIA_GAME_LIBRARY_DIRS,
    # PERDIA_GAME_LIBRARIES, PERDIA_GAME_INCLUDE_DIRS in its game.cmake): a stub
    # library built and called from a game's test, the configure's refusals, one
    # folder named by two games, and PerDia Science when a copy is found
    # (tests/check_outside_libs.py). It compiles a game's library: the slow tier.
    if(PERDIA_SLOW_CHECKS AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        add_test(NAME engine.outside_libs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_outside_libs.py
                 --work ${CMAKE_CURRENT_BINARY_DIR}/outside_libs_check --cmake ${CMAKE_COMMAND}
                 --generator ${CMAKE_GENERATOR} --make-program ${CMAKE_MAKE_PROGRAM} --cc ${CMAKE_C_COMPILER})
        set_tests_properties(engine.outside_libs PROPERTIES TIMEOUT 900)
    endif()
    # A host OUTSIDE the engine (tests/data/outside_host: a project of its own
    # that includes the engine with add_subdirectory, builds no game and
    # compiles its own compute shader with perdia_add_host SHADER_SOURCES)
    # configures and builds (tests/check_outside_host.cmake). It compiles the
    # library once more: the slow tier.
    if(PERDIA_SLOW_CHECKS AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        add_test(NAME engine.outside_host COMMAND ${CMAKE_COMMAND} -DENGINE=${CMAKE_CURRENT_SOURCE_DIR}
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/outside_host_check -DGENERATOR=${CMAKE_GENERATOR}
                 -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} -DCC=${CMAKE_C_COMPILER} -DBUILD_TYPE=${CMAKE_BUILD_TYPE}
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_outside_host.cmake)
        set_tests_properties(engine.outside_host PROPERTIES TIMEOUT 600)
    endif()
    # A game's optional list (game/sfx.def) added to a folder that was built
    # without it is picked up by the next build, and its removal too (the
    # wrappers in perdia_add_game; tests/check_optional_lists.py builds one object
    # of a copy of the sample game three times); and a game without the
    # optional game/ship.h (the starter, its craft taken out) builds.
    if(PERDIA_SLOW_CHECKS AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        add_test(NAME engine.optional_lists COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_optional_lists.py
                 --work ${CMAKE_CURRENT_BINARY_DIR}/optional_lists_check --cmake ${CMAKE_COMMAND}
                 --generator ${CMAKE_GENERATOR} --make-program ${CMAKE_MAKE_PROGRAM} --cc ${CMAKE_C_COMPILER})
        set_tests_properties(engine.optional_lists PROPERTIES TIMEOUT 900)   # a configure and three one-file builds; a whole game built without game/ship.h
    endif()
    # The tuning bake reads a list split into parts (tests/data/parts: a list
    # that includes one part). The first run must succeed; the second gives a
    # file without the part's number and must be refused, which shows the part
    # really was read. Each refusal below is tested by its own message (ctest then
    # reads the output, not the exit code), with a file wrong in that one way: a
    # test that passed on any failure would also pass on a Python error.
    set(parts ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/parts)
    set(engine_tuning_files ${CMAKE_CURRENT_SOURCE_DIR}/src/core/tuning_engine_list.h ${CMAKE_CURRENT_SOURCE_DIR}/src/core/tuning_engine.cfg)
    # A game that needs a newer engine than this one is refused at configure,
    # with a message naming the game, both versions and the engine's folder
    # (tests/data/needs_engine is a game folder whose game.cmake needs 999.0).
    if(PERDIA_SLOW_CHECKS AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        add_test(NAME engine.needs_engine_refuses COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}
                 -B ${CMAKE_CURRENT_BINARY_DIR}/needs_engine_check -G ${CMAKE_GENERATOR}
                 -DPERDIA_GAMES=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/needs_engine)
        set_tests_properties(engine.needs_engine_refuses PROPERTIES TIMEOUT 120
                # CMake wraps the message at spaces; [^.] and [^,] also match a line break.
                PASS_REGULAR_EXPRESSION "needs_engine_game[^.]*Engine[^.]*999\\.0[^,]*,[^.]*engine used is[^0-9]*[0-9]")
    endif()
    add_test(NAME engine.tuning_parts COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
             ${parts}/game/tuning_list.h ${parts}/tuning.cfg ${CMAKE_CURRENT_BINARY_DIR}/tuning_parts_out.h ${engine_tuning_files})
    add_test(NAME engine.tuning_parts_missing COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
             ${parts}/game/tuning_list.h ${parts}/tuning_missing.cfg ${CMAKE_CURRENT_BINARY_DIR}/tuning_parts_missing_out.h ${engine_tuning_files})
    set_tests_properties(engine.tuning_parts_missing PROPERTIES
            PASS_REGULAR_EXPRESSION "tuning_missing\\.cfg: no value for 'second_number'")
    # The bake's other refusals, one file each (tests/data/parts/tuning_<what>.cfg:
    # both numbers given, and that one mistake).
    foreach(refusal
            "unknown|tuning_unknown\\.cfg:[0-9]+: unknown name 'third_number'"
            "range|tuning_range\\.cfg:[0-9]+: second_number: 11 is outside 0 \\.\\. 10")
        string(REPLACE "|" ";" refusal "${refusal}")
        list(GET refusal 0 what)
        list(GET refusal 1 message)
        add_test(NAME engine.tuning_refuses_${what} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py
                 ${parts}/game/tuning_list.h ${parts}/tuning_${what}.cfg ${CMAKE_CURRENT_BINARY_DIR}/tuning_refuses_${what}_out.h ${engine_tuning_files})
        set_tests_properties(engine.tuning_refuses_${what} PROPERTIES PASS_REGULAR_EXPRESSION "${message}")
    endforeach()
    # A game's value for one of the engine's numbers replaces the default (the
    # rule the tuning split rests on): the script bakes such a file and reads
    # the result.
    list(GET engine_tuning_files 0 engine_tuning_list)
    list(GET engine_tuning_files 1 engine_tuning_cfg)
    add_test(NAME engine.tuning_override COMMAND ${CMAKE_COMMAND} -DPYTHON=${Python3_EXECUTABLE}
             -DBAKE=${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py -DLIST=${parts}/game/tuning_list.h -DCFG=${parts}/tuning_override.cfg
             -DOUT=${CMAKE_CURRENT_BINARY_DIR}/tuning_override_out.h -DENGINE_LIST=${engine_tuning_list} -DENGINE_CFG=${engine_tuning_cfg}
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_tuning_override.cmake)
    # The bake writes each number as the VALUE it read and checked, not as the
    # file's text: "010" is ten to the bake, and would be octal 8 to the C compiler
    # (tests/check_tuning_spelling.cmake bakes tests/data/parts/tuning_spelling.cfg).
    add_test(NAME engine.tuning_spelling COMMAND ${CMAKE_COMMAND} -DPYTHON=${Python3_EXECUTABLE}
             -DBAKE=${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_tuning.py -DLIST=${parts}/game/tuning_list.h -DCFG=${parts}/tuning_spelling.cfg
             -DOUT=${CMAKE_CURRENT_BINARY_DIR}/tuning_spelling_out.h -DENGINE_LIST=${engine_tuning_list} -DENGINE_CFG=${engine_tuning_cfg}
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_tuning_spelling.cmake)
    # The font bake is deterministic: baking a face again gives, byte for byte,
    # the file the build compiled (tests/check_bake_font.cmake).
    add_test(NAME engine.bake_font COMMAND ${CMAKE_COMMAND} -DTOOL=$<TARGET_FILE:perdia_bake_font>
             -DFONT=${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf -DNAME=regular
             -DBUILT=${CMAKE_CURRENT_BINARY_DIR}/sdffont/sdffont_baked_regular.c -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bake_font_check
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_bake_font.cmake)

    # A text file baked into the program (perdia_bake_text) holds exactly its
    # bytes: quotes, backslashes, CR LF, UTF-8, and a file past 64 KB; the baked
    # files compile with the warnings made errors (tests/bake_text/check_bake_text.cmake).
    if(PERDIA_SLOW_CHECKS)   # it compiles a program of its own
        add_test(NAME engine.bake_text COMMAND ${CMAKE_COMMAND} -DBAKE=${CMAKE_CURRENT_SOURCE_DIR}/tools/bake_text.cmake
                 -DTRICKY=${CMAKE_CURRENT_SOURCE_DIR}/tests/bake_text/tricky.txt -DCHECKER=${CMAKE_CURRENT_SOURCE_DIR}/tests/bake_text/check_bake_text.c
                 -DWORK=${CMAKE_CURRENT_BINARY_DIR}/bake_text_check -DCC=${CMAKE_C_COMPILER} -DSYSROOT=${CMAKE_OSX_SYSROOT}
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/bake_text/check_bake_text.cmake)
    endif()
endif()

# --- Test tiers ---------------------------------------------------------------
# Decided 2026-12-04: a test that takes over a second (measured: labs 4.0 s,
# world3d 2.7 s, planet3d 1.2 s), or only checks documents or generated files,
# carries the ctest LABEL "slow". `ctest -LE slow` is the quick tier, run while
# writing; `ctest` is the full tier, run once when a change is finished
# (tools/check.sh <build> quick|full). A game names its own in
# PERDIA_GAME_SLOW_TESTS (game.cmake). The per-game engine tests are labelled
# in perdia_add_game from this list; the engine's own are labelled at the end
# of this file.
set(PERDIA_ENGINE_SLOW_TESTS world3d planet3d wormhole3d)

foreach(game ${PERDIA_GAMES})
    perdia_add_game(${game})
endforeach()
get_property(PERDIA_GAME_IDS GLOBAL PROPERTY PERDIA_GAME_IDS)
get_property(PERDIA_GAME_FOLDERS GLOBAL PROPERTY PERDIA_GAME_FOLDERS)
# A project that includes the engine only for its hosts builds no game
# (PERDIA_GAMES empty: tests/data/outside_host); then there is no first game
# and nothing below that needs one is made.
set(PERDIA_FIRST_GAME "")
if(PERDIA_GAME_IDS)
    list(GET PERDIA_GAME_IDS 0 PERDIA_FIRST_GAME)
endif()

# --- The hosts: perdia_gen (gen/) and perdia_view (view/) -------------------------------
# Programs with their own main() that link the engine's library and no game
# (perdia_add_host above). Only in the engine's own build: a game that includes
# this file does not build or test the engine's tools.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # perdia_gen opens no window and needs no GPU: it runs a generator from a
    # seed and writes the result to a file (gen/README.md). <build>/gen/perdia_gen.
    perdia_add_host(perdia_gen FOLDER gen INCLUDES gen
                  SOURCES gen/main.c gen/gen_planet.c gen/gen_planet_cli.c)
    # A level-2 planet written and read back by tests/check_glb.py (the file's
    # structure, its counts against the summary line, every vertex on the planet),
    # and the bad arguments refused; then the same seed with 0 and 4 workers gives
    # the same bytes, and another seed other bytes.
    if(PERDIA_ENGINE_CHECKS)
        add_test(NAME engine.gen_planet COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_glb.py
                 run $<TARGET_FILE:perdia_gen> ${CMAKE_BINARY_DIR}/gen_check)
        add_test(NAME engine.gen_planet_same COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_glb.py
                 same $<TARGET_FILE:perdia_gen> ${CMAKE_BINARY_DIR}/gen_check)
    endif()
    # perdia_view: a window onto the generated planet, live (view/README.md); the
    # planet's ground is the library's (render3d/planet_surface3d.h), its export
    # gen/'s, compiled into it too.
    # <build>/view/perdia_view, its shaders beside it.
    perdia_add_host(perdia_view FOLDER view SHADERS INCLUDES view gen
                  SOURCES view/main.c view/view_camera.c view/view_planet.c view/view_export.c view/view_hud.c view/view_tour.c
                          gen/gen_planet.c)
    # The host starter (host_starter/: one lit object, an orbit camera, a
    # clock and a readout), which tools/new_game.py --host copies into a new
    # viewer's repository: built and tested here so a change to the engine
    # that breaks it is seen at once. host.cmake makes its program
    # (<build>/starter_host/), its library of the pure part and its headless
    # test, as it does in a project made from it.
    include(host_starter/host.cmake)
    # The host runtime's input, ticks and loop, headless (tests/test_host.c),
    # linked with perdia alone: a host needs no game.
    if(PERDIA_ENGINE_CHECKS)
        add_executable(test_engine_host tests/test_host.c src/core/sanitizer_suppressions.c)
        target_link_libraries(test_engine_host PRIVATE perdia)
        perdia_target_settings(test_engine_host)
        add_test(NAME engine.host COMMAND test_engine_host)
        # A hidden run on the GPU (tests/test_hidden_run.c): no window on any
        # screen, three frames drawn offscreen, the last saved and read back.
        # It finds the engine's shaders in <build>/shaders, beside it; with no
        # GPU it is skipped (exit 77).
        add_executable(test_engine_hidden_run tests/test_hidden_run.c src/core/sanitizer_suppressions.c)
        target_link_libraries(test_engine_hidden_run PRIVATE perdia)
        perdia_target_settings(test_engine_hidden_run)
        add_dependencies(test_engine_hidden_run perdia_shaders)
        add_test(NAME engine.hidden_run COMMAND test_engine_hidden_run ${CMAKE_BINARY_DIR}/hidden_run_check.bmp)
        set_tests_properties(engine.hidden_run PROPERTIES SKIP_RETURN_CODE 77)
        # A host's options (core/host_settings.h), their pages (ui/ui_settings.h)
        # and the lit pass's quality presets, linked with perdia alone too.
        add_executable(test_engine_host_settings tests/test_host_settings.c src/core/sanitizer_suppressions.c)
        target_link_libraries(test_engine_host_settings PRIVATE perdia)
        perdia_target_settings(test_engine_host_settings)
        add_test(NAME engine.host_settings COMMAND test_engine_host_settings)
        # A host's sound (audio/host_audio.h: the voice channel, the duck, sounds
        # and live sources), with no sound device: the mix is pulled by hand. The
        # clip it decodes is the HOST AUDIO lab's (labs/data/lab_voice.ogg), read
        # from the source tree.
        add_executable(test_engine_host_audio tests/test_host_audio.c src/core/sanitizer_suppressions.c)
        target_link_libraries(test_engine_host_audio PRIVATE perdia)
        target_compile_definitions(test_engine_host_audio PRIVATE PERDIA_VOICE_CLIP="${CMAKE_CURRENT_SOURCE_DIR}/labs/data/lab_voice.ogg")
        perdia_target_settings(test_engine_host_audio)
        add_test(NAME engine.host_audio COMMAND test_engine_host_audio)
        # The mixer core (audio/mixer.h) under both fronts: the music channel's loops, crossfades,
        # pause and layer, a streamed file (the lab's clip), the duck over music, the same buffer
        # through a game's front and a host's, and no allocation in the mix. Offline: no device.
        add_executable(test_engine_mixer tests/test_mixer.c src/core/sanitizer_suppressions.c)
        target_link_libraries(test_engine_mixer PRIVATE perdia)
        target_compile_definitions(test_engine_mixer PRIVATE PERDIA_VOICE_CLIP="${CMAKE_CURRENT_SOURCE_DIR}/labs/data/lab_voice.ogg")
        perdia_target_settings(test_engine_mixer)
        add_test(NAME engine.mixer COMMAND test_engine_mixer)
        # The pieces a host's world is made of, each linked with perdia alone (none needs a game): names in
        # the world (ui/ui_names.h), smears of fast movers (render3d/smear3d.h), the two cameras
        # (render3d/orbitcam3d.h, render3d/ballcam3d.h), a note of pure tones and the ready-made materials
        # (audio/tone_note.h, render3d/material3d.h), and a narrated clip's name, words and pauses
        # (audio/narration_name.h, audio/transcript.h, audio/voice_pace.h: the vectors in tests/data that
        # tools/narration_bake.py is held to as well).
        foreach(t ui_names smear3d orbitcam3d ballcam3d tone_note material3d narration_text gltf_read gltf_pose
                  gltf_anim gltf_ik gltf_morph pbr3d)
            add_executable(test_engine_${t} tests/test_${t}.c src/core/sanitizer_suppressions.c)
            target_link_libraries(test_engine_${t} PRIVATE perdia)
            perdia_target_settings(test_engine_${t})
            add_test(NAME engine.${t} COMMAND test_engine_${t})
        endforeach()
        target_compile_definitions(test_engine_narration_text PRIVATE PERDIA_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
        # ... and the bake tool's side of the same vectors (tools/narration_bake.py: no program, no clips, no speech model).
        add_test(NAME engine.narration_bake COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/narration_bake.py vectors)
    endif()
endif()

# The glTF models written from code (systems/gltf_samples.h): a tool that
# writes them into a folder (tools/gltf_samples.c), run by the build into the
# labs' folder (<build>/labs/models/), where the GLTF lab reads them as a game
# reads its models. Linked with perdia alone: it needs no game. The engine's
# own build only (a game's build never makes it).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(perdia_gltf_samples tools/gltf_samples.c src/core/sanitizer_suppressions.c)
    target_link_libraries(perdia_gltf_samples PRIVATE perdia)
    perdia_target_settings(perdia_gltf_samples)
    # The samples read back by tests/check_glb.py (the standard library alone: a reader
    # that shares nothing with systems/gltf_read.c).
    if(PERDIA_ENGINE_CHECKS)
        add_test(NAME engine.gltf_samples COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_glb.py
                 samples $<TARGET_FILE:perdia_gltf_samples> ${CMAKE_BINARY_DIR}/gltf_samples_check)
    endif()
    if(TARGET perdia_labs)
        set(lab_models ${CMAKE_BINARY_DIR}/labs/models)
        add_custom_command(OUTPUT ${lab_models}/box.glb ${lab_models}/bar.glb ${lab_models}/figure.glb ${lab_models}/face.glb
                                  ${lab_models}/materials.glb
                           COMMAND perdia_gltf_samples ${lab_models}
                           DEPENDS perdia_gltf_samples
                           COMMENT "Writing the glTF samples beside the labs")
        add_custom_target(perdia_labs_models ALL DEPENDS ${lab_models}/box.glb ${lab_models}/bar.glb ${lab_models}/figure.glb
                          ${lab_models}/face.glb ${lab_models}/materials.glb)
        add_dependencies(perdia_labs perdia_labs_models)
        if(TARGET test_labs_labs)   # the labs' tests read the figure too (the ANIMATION lab's World plays its clips)
            add_dependencies(test_labs_labs perdia_labs_models)
        endif()
    endif()
endif()

# The engine's synth sounds as WAV files, to listen to. Not built by default:
# cmake --build build --target perdia_sfx_dump
if(PERDIA_FIRST_GAME)
    add_executable(perdia_sfx_dump EXCLUDE_FROM_ALL tools/sfx_dump.c src/core/sanitizer_suppressions.c)
    target_link_libraries(perdia_sfx_dump PRIVATE perdia_core_${PERDIA_FIRST_GAME})
    perdia_target_settings(perdia_sfx_dump)
endif()

# --- Static analysis -----------------------------------------------------------
# clang-tidy with the project's .clang-tidy (not part of the normal build: it
# takes a while). Run: cmake --build build --target tidy
# macOS: Apple's Command Line Tools have no clang-tidy, so on Apple the search also looks where one usually is: the
# copy bundled with JetBrains CLion (per user or for all users; x64 or aarch64) and Homebrew's llvm (Intel, Apple
# silicon). -DCLANG_TIDY=<path> names another.
set(PERDIA_TIDY_HINTS "")
if(APPLE)
    file(GLOB PERDIA_TIDY_HINTS
         "$ENV{HOME}/Applications/CLion*.app/Contents/bin/clang/mac/*/bin"
         "/Applications/CLion*.app/Contents/bin/clang/mac/*/bin")
    list(APPEND PERDIA_TIDY_HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin)
endif()
find_program(CLANG_TIDY clang-tidy HINTS ${PERDIA_TIDY_HINTS})
# A clang-tidy not built by Apple (CLion's, Homebrew's) does not know the Mac it runs on; the compile commands come from
# Apple's clang ('cc'), which does. So on Apple the tidy target tells it three things:
#  --target:      the CPU and macOS version to analyse for (without it CLion's copy reports "unknown target triple");
#  -isysroot:     the macOS SDK, where <stdio.h> and the frameworks are (CMake already passes it in each compile command
#                 when CMAKE_OSX_SYSROOT is set; added here only when it is not);
#  -resource-dir: the compiler's own headers (<stdarg.h>, <stddef.h>...). Only when the clang-tidy has none beside it
#                 (CLion's copy ships without them): Apple clang's are used then (`xcrun clang -print-resource-dir`),
#                 with -DSTBI_NO_SIMD (below).
set(PERDIA_TIDY_PLATFORM_ARGS "")
if(APPLE AND CLANG_TIDY)
    if(CMAKE_OSX_ARCHITECTURES)
        list(GET CMAKE_OSX_ARCHITECTURES 0 perdia_tidy_arch)
    else()
        set(perdia_tidy_arch ${CMAKE_SYSTEM_PROCESSOR})
    endif()
    if(perdia_tidy_arch STREQUAL "aarch64")
        set(perdia_tidy_arch arm64)
    endif()
    set(perdia_tidy_macos ${CMAKE_OSX_DEPLOYMENT_TARGET})
    if(NOT perdia_tidy_macos)
        execute_process(COMMAND xcrun --show-sdk-version OUTPUT_VARIABLE perdia_tidy_macos
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    list(APPEND PERDIA_TIDY_PLATFORM_ARGS --extra-arg=--target=${perdia_tidy_arch}-apple-macosx${perdia_tidy_macos})
    if(NOT CMAKE_OSX_SYSROOT)
        execute_process(COMMAND xcrun --show-sdk-path OUTPUT_VARIABLE perdia_tidy_sdk
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(perdia_tidy_sdk)
            list(APPEND PERDIA_TIDY_PLATFORM_ARGS --extra-arg=-isysroot${perdia_tidy_sdk})
        endif()
    endif()
    get_filename_component(perdia_tidy_bin "${CLANG_TIDY}" DIRECTORY)
    file(GLOB perdia_tidy_own_headers "${perdia_tidy_bin}/../lib/clang/*/include/stddef.h")
    if(NOT perdia_tidy_own_headers)
        execute_process(COMMAND xcrun clang -print-resource-dir OUTPUT_VARIABLE perdia_tidy_resource
                        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(perdia_tidy_resource)
            # Borrowed headers of an older clang: their SIMD intrinsics (mmintrin.h...) use builtins a newer
            # clang-tidy no longer has, so stb_image (render/texture.c) is analysed without its SIMD paths.
            list(APPEND PERDIA_TIDY_PLATFORM_ARGS --extra-arg=-resource-dir=${perdia_tidy_resource}
                 --extra-arg=-DSTBI_NO_SIMD)
        endif()
    endif()
    list(JOIN PERDIA_TIDY_PLATFORM_ARGS " " perdia_tidy_shown)
    message(STATUS "clang-tidy: ${CLANG_TIDY} ${perdia_tidy_shown}")
endif()
if(CLANG_TIDY)
    file(GLOB_RECURSE PERDIA_TIDY_SOURCES CONFIGURE_DEPENDS
         ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.c ${CMAKE_CURRENT_SOURCE_DIR}/src/render/*.c
         ${CMAKE_CURRENT_SOURCE_DIR}/src/audio/*.c ${CMAKE_CURRENT_SOURCE_DIR}/src/systems/*.c
         ${CMAKE_CURRENT_SOURCE_DIR}/src/states/*.c ${CMAKE_CURRENT_SOURCE_DIR}/src/input/*.c
         ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.c ${CMAKE_CURRENT_SOURCE_DIR}/src/physics/*.c
         ${CMAKE_CURRENT_SOURCE_DIR}/src/render3d/*.c)
    # The two files outside those folders that are the engine's own code: every game's main(), and the one tool
    # written in C (the perdia_sfx_dump target above: built on request only, but compile_commands.json knows it).
    # A GAME's tools (PERDIA_GAME_TOOLS) are not read: like its tests they were never analysed, and a game outside
    # this repository keeps a clean tidy run (TD-019 below is the same choice for tests).
    list(APPEND PERDIA_TIDY_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/main.c ${CMAKE_CURRENT_SOURCE_DIR}/tools/sfx_dump.c)
    # A game's code: every .c under its game/ folder, subfolders too (game/render3d/*.c is analysed like game/*.c).
    foreach(folder ${PERDIA_GAME_FOLDERS})
        file(GLOB_RECURSE game_sources CONFIGURE_DEPENDS ${folder}/game/*.c)
        list(APPEND PERDIA_TIDY_SOURCES ${game_sources})
    endforeach()
    # The tests too (TD-019): the engine's (tests/; built once for each game, and clang-tidy reads a file once for
    # every way compile_commands.json builds it) and those of each game whose game.cmake sets PERDIA_GAME_TIDY_TESTS
    # (on purpose optional: a game whose tests were never analysed keeps a clean tidy run until it opts in).
    get_property(PERDIA_GAME_TIDY_TEST_FOLDERS GLOBAL PROPERTY PERDIA_GAME_TIDY_TEST_FOLDERS)
    foreach(folder ${PERDIA_GAME_TIDY_TEST_FOLDERS})
        file(GLOB game_tests CONFIGURE_DEPENDS ${folder}/tests/*.c)
        list(APPEND PERDIA_TIDY_SOURCES ${game_tests})
    endforeach()
    # The engine's tests only when they are built (PERDIA_ENGINE_CHECKS: not in a game's own repository, where
    # PERDIA_TESTS is game): a file missing from compile_commands.json is read with flags clang-tidy guesses from a
    # neighbour, without the tests' defines and with the game's headers, and fails to compile.
    if(PERDIA_ENGINE_CHECKS)
        file(GLOB engine_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c)
        list(APPEND PERDIA_TIDY_SOURCES ${engine_test_sources})
    endif()
    # The vendored stb_vorbis is compiled in its own file: not ours to analyse.
    list(FILTER PERDIA_TIDY_SOURCES EXCLUDE REGEX "stb_vorbis_impl\\.c$")
    list(FILTER PERDIA_TIDY_SOURCES EXCLUDE REGEX "cgltf_impl\\.c$")   # and cgltf likewise
    list(FILTER PERDIA_TIDY_SOURCES EXCLUDE REGEX "lz4_impl\\.c$")     # and LZ4
    # Which settings each file is read with. clang-tidy looks for a .clang-tidy in the file's folder, then in each
    # folder above it, and uses the first it finds. The engine's files find this repository's; a game in its own
    # repository usually has none, and clang-tidy would then stop on its files with "no checks enabled". So the
    # files are sorted into two lists: those with a .clang-tidy somewhere above them (the engine's, or a game's
    # own: a game that keeps one wins, on purpose) and those with none, which are given the engine's by
    # --config-file. The walk up is done here, when CMake configures (a .clang-tidy added later needs a re-configure).
    set(PERDIA_TIDY_ENGINE_CONFIG_SOURCES "")
    set(perdia_tidy_own_config_sources "")
    foreach(perdia_tidy_source ${PERDIA_TIDY_SOURCES})
        get_filename_component(perdia_tidy_dir "${perdia_tidy_source}" DIRECTORY)
        set(perdia_tidy_found FALSE)
        while(TRUE)
            if(EXISTS "${perdia_tidy_dir}/.clang-tidy")
                set(perdia_tidy_found TRUE)
                break()
            endif()
            get_filename_component(perdia_tidy_parent "${perdia_tidy_dir}" DIRECTORY)
            if(perdia_tidy_parent STREQUAL perdia_tidy_dir)   # the root: its parent is itself, nowhere further to look
                break()
            endif()
            set(perdia_tidy_dir "${perdia_tidy_parent}")
        endwhile()
        if(perdia_tidy_found)
            list(APPEND perdia_tidy_own_config_sources "${perdia_tidy_source}")
        else()
            list(APPEND PERDIA_TIDY_ENGINE_CONFIG_SOURCES "${perdia_tidy_source}")
        endif()
    endforeach()
    set(PERDIA_TIDY_SOURCES ${perdia_tidy_own_config_sources})
    # Many files at once: the list goes to xargs, which runs PERDIA_TIDY_JOBS clang-tidy processes side by side
    # (default: the machine's threads less two). xargs fails if any of them does, so the target still fails on a warning.
    cmake_host_system_information(RESULT PERDIA_HOST_THREADS QUERY NUMBER_OF_LOGICAL_CORES)
    set(PERDIA_TIDY_DEFAULT_JOBS 1)
    if(PERDIA_HOST_THREADS GREATER 2)
        math(EXPR PERDIA_TIDY_DEFAULT_JOBS "${PERDIA_HOST_THREADS} - 2")
    endif()
    set(PERDIA_TIDY_JOBS ${PERDIA_TIDY_DEFAULT_JOBS} CACHE STRING "clang-tidy processes run side by side by the tidy target")
    # One file a line, each inside double quotes: xargs cuts its input at every space unless the text is quoted,
    # so a checkout in a folder with a space in its name ("/home/me/my games/perdia-engine") would otherwise reach
    # clang-tidy as two half paths.
    # The second list, tidy_sources_engine_config.txt, holds the files with no .clang-tidy above them; it and its
    # command exist only when there are such files.
    # -include strings.h: under analysis SDL maps SDL_strcasecmp to strcasecmp
    set(PERDIA_TIDY_COMMAND xargs -P ${PERDIA_TIDY_JOBS} -n 2 ${CLANG_TIDY} -p ${CMAKE_BINARY_DIR} --quiet
        --extra-arg=-includestrings.h ${PERDIA_TIDY_PLATFORM_ARGS})
    list(TRANSFORM PERDIA_TIDY_SOURCES PREPEND "\"")
    list(TRANSFORM PERDIA_TIDY_SOURCES APPEND "\"")
    string(REPLACE ";" "\n" PERDIA_TIDY_LIST "${PERDIA_TIDY_SOURCES}")
    file(WRITE ${CMAKE_BINARY_DIR}/tidy_sources.txt "${PERDIA_TIDY_LIST}\n")
    set(PERDIA_TIDY_ENGINE_CONFIG_COMMAND "")
    file(REMOVE ${CMAKE_BINARY_DIR}/tidy_sources_engine_config.txt)
    if(PERDIA_TIDY_ENGINE_CONFIG_SOURCES)
        list(TRANSFORM PERDIA_TIDY_ENGINE_CONFIG_SOURCES PREPEND "\"")
        list(TRANSFORM PERDIA_TIDY_ENGINE_CONFIG_SOURCES APPEND "\"")
        string(REPLACE ";" "\n" PERDIA_TIDY_LIST "${PERDIA_TIDY_ENGINE_CONFIG_SOURCES}")
        file(WRITE ${CMAKE_BINARY_DIR}/tidy_sources_engine_config.txt "${PERDIA_TIDY_LIST}\n")
        set(PERDIA_TIDY_ENGINE_CONFIG_COMMAND
            COMMAND ${PERDIA_TIDY_COMMAND} --config-file=${CMAKE_CURRENT_SOURCE_DIR}/.clang-tidy
                    < ${CMAKE_BINARY_DIR}/tidy_sources_engine_config.txt)
    endif()
    add_custom_target(tidy
            COMMAND ${PERDIA_TIDY_COMMAND} < ${CMAKE_BINARY_DIR}/tidy_sources.txt
            ${PERDIA_TIDY_ENGINE_CONFIG_COMMAND}
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            COMMENT "clang-tidy, ${PERDIA_TIDY_JOBS} at a time (settings in .clang-tidy)")
endif()

# The engine's own slow tests (see "Test tiers" above): documents, generated
# files and projects configured or built on the side. Only those that exist in
# this build (the full tier adds some) are labelled.
foreach(t engine.docs engine.api_reference engine.release_files engine.capture_media engine.gen_planet engine.gen_planet_same
          engine.new_game engine.optional_lists engine.needs_engine_refuses engine.bake_text engine.outside_host engine.outside_libs)
    if(TEST ${t})
        set_tests_properties(${t} PROPERTIES LABELS slow)
    endif()
endforeach()
