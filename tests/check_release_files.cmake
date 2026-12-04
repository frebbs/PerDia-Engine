# =============================================================================
# tests/check_release_files.cmake: a game's release files keep their paths
#
# tools/release/release_files.cmake decides where each file a game lists in
# PERDIA_GAME_RELEASE_FILES goes in its release folder. Two files with the same
# name in different folders (LICENSE, assets/LICENSE) must land apart, and
# nothing may take the place of the release's own parts. Run by ctest as
# engine.release_files, in script mode:
#     cmake -DMODULE=<path to release_files.cmake> -P check_release_files.cmake
# =============================================================================
cmake_minimum_required(VERSION 3.26)   # the same policies as the build (CMakeLists.txt)
include(${MODULE})

# expect(<path> <folder it goes into, or ERROR>)
function(expect path want)
    perdia_release_place("${path}" perdia_test got)
    if(want STREQUAL "ERROR")
        if(NOT got MATCHES "^ERROR: ")
            message(SEND_ERROR "'${path}' should be refused, but goes into '${got}'")
        endif()
    elseif(NOT got STREQUAL want)
        message(SEND_ERROR "'${path}' goes into '${got}', not '${want}'")
    endif()
endfunction()

expect(LICENSE                  .)
expect(THIRD-PARTY-NOTICES.md   .)
expect(assets/LICENSE           assets)        # beside the top LICENSE, not over it
expect(assets/licenses          assets)        # a folder: assets/licenses/ in the release
expect(assets/licenses/         assets)
expect(./docs/LEGAL.txt         docs)
expect(a/b/c.txt                a/b)
expect(README.md                ERROR)         # the release's own parts
expect(VERSION                  ERROR)
expect(game/extra.txt           ERROR)
expect(lib/libfoo.so            ERROR)
expect(licenses/x.txt           ERROR)
expect(perdia-test                ERROR)         # the launcher
expect(../outside.txt           ERROR)         # outside the game's folder
expect(docs/../../outside.txt   ERROR)
expect(/etc/passwd              ERROR)
