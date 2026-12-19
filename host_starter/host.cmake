# =============================================================================
# host.cmake: what this host adds to the build
#
# A HOST is a program on the engine that is not a game: no App, no menus, no
# saves, no World; the engine's host runtime (core/host.h) and its library
# `perdia` instead. This file says what the host is called and which files
# it has, and makes three targets from them:
#     <id>_core      the host's own code but main.c: what its tests link too
#     <exe>          the program, built into <build>/<id>/ with the engine's
#                    shaders beside it (perdia_add_host)
#     test_<id>      its headless test (tests/test_<id>.c), run by ctest as <id>.viewer
# and the size check of its files (<id>.sizes).
#
# It is included AFTER the engine (add_subdirectory), by the project's
# CMakeLists.txt. Every path is taken from this file's own folder
# (CMAKE_CURRENT_LIST_DIR), so it works from wherever it is included.
# =============================================================================

# A short id (letters, digits, _): the host's folder in the build tree and
# the prefix of its targets and test names.
set(PERDIA_HOST_ID starter_host)

# The program's name.
set(PERDIA_HOST_EXE perdia_starter_host)

# The engine version this host was last built with. A note, not a gate: an
# older engine gives a warning (a missing header or function may follow) and
# the build goes on. The engine's CHANGELOG.md says what each version changed.
set(PERDIA_HOST_NEEDS_ENGINE 0.140)

# The host's own code, relative to this folder: the pure part and the
# drawing (tested headless), then the program. New .c files go in a list.
set(PERDIA_HOST_SOURCES
        app/viewer.c
        app/viewer_draw.c
)
set(PERDIA_HOST_MAIN app/main.c)

# ---- From here on nothing names this host: the lists above say it all ----------

set(host_dir ${CMAKE_CURRENT_LIST_DIR})
get_target_property(host_engine_dir perdia SOURCE_DIR)   # the engine's folder, wherever it is
get_directory_property(host_engine_version DIRECTORY ${host_engine_dir} DEFINITION PROJECT_VERSION)
if(host_engine_version VERSION_LESS PERDIA_HOST_NEEDS_ENGINE)
    message(WARNING "${PERDIA_HOST_ID} was last built with PerDia Engine ${PERDIA_HOST_NEEDS_ENGINE}; "
                    "this is ${host_engine_version}: a missing header or function may follow.")
endif()

list(TRANSFORM PERDIA_HOST_SOURCES PREPEND ${host_dir}/ OUTPUT_VARIABLE host_sources)
add_library(${PERDIA_HOST_ID}_core STATIC ${host_sources})
target_include_directories(${PERDIA_HOST_ID}_core PUBLIC ${host_dir}/app)
target_link_libraries(${PERDIA_HOST_ID}_core PUBLIC perdia)
perdia_target_settings(${PERDIA_HOST_ID}_core)

perdia_add_host(${PERDIA_HOST_EXE} FOLDER ${PERDIA_HOST_ID} SHADERS SOURCES ${host_dir}/${PERDIA_HOST_MAIN})
target_link_libraries(${PERDIA_HOST_EXE} PRIVATE ${PERDIA_HOST_ID}_core)

# The headless test: no window, no GPU (sanitizer_suppressions.c straight
# into the program, as every engine test's).
add_executable(test_${PERDIA_HOST_ID} ${host_dir}/tests/test_${PERDIA_HOST_ID}.c
               ${host_engine_dir}/src/core/sanitizer_suppressions.c)
target_link_libraries(test_${PERDIA_HOST_ID} PRIVATE ${PERDIA_HOST_ID}_core)
perdia_target_settings(test_${PERDIA_HOST_ID})
add_test(NAME ${PERDIA_HOST_ID}.viewer COMMAND test_${PERDIA_HOST_ID})

# No file or function may grow past the size limits (the engine's tools/check_sizes.py: app/ and tests/).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME ${PERDIA_HOST_ID}.sizes COMMAND ${Python3_EXECUTABLE} ${host_engine_dir}/tools/check_sizes.py ${host_dir})
endif()
