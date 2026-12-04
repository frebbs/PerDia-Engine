# =============================================================================
# tools/release/release_files.cmake: where a game's release files go
#
# A game lists files of its own for its release in game.cmake:
#     set(PERDIA_GAME_RELEASE_FILES LICENSE THIRD-PARTY-NOTICES.md assets/LICENSE assets/licenses)
# Each is a path inside the game's folder (a file or a folder) and lands at
# the SAME path from the top of the release folder: assets/LICENSE goes to
# <release>/assets/LICENSE, so it cannot replace the game's LICENSE at the top.
# The release's own parts (README.md, VERSION, game/, lib/, licenses/ and the
# launcher) cannot be replaced: such an entry stops the configure.
#
# perdia_release_place is the rule alone, with no install() in it, so a test can
# call it in script mode (tests/check_release_files.cmake); perdia_add_game
# (CMakeLists.txt) installs each file where it says.
# =============================================================================

# perdia_release_place(<path> <executable name> <out variable>)
# Sets <out variable> to the folder, from the top of the release, that <path>
# is installed INTO ("." for the top itself), or to "ERROR: <why>".
function(perdia_release_place path exe out)
    string(REGEX REPLACE "^(\\./)+" "" path "${path}")   # "./LICENSE" is "LICENSE"
    string(REGEX REPLACE "/+$" "" path "${path}")         # "assets/licenses/" is the folder itself
    if(path STREQUAL "" OR IS_ABSOLUTE "${path}" OR path MATCHES "(^|/)\\.\\.(/|$)")
        set(${out} "ERROR: '${path}' is not a path inside the game's folder" PARENT_SCOPE)
        return()
    endif()
    string(REPLACE "_" "-" launcher "${exe}")             # package.sh names the launcher so
    set(reserved README.md VERSION game lib licenses ${launcher})
    string(REGEX REPLACE "/.*$" "" top "${path}")
    # list(FIND), not if(IN_LIST): IN_LIST needs policy CMP0057, which is off in
    # a script run without cmake_minimum_required (CMake 3.x).
    list(FIND reserved "${top}" at)
    if(at GREATER -1)
        set(${out} "ERROR: '${path}' would take the place of the release's own '${top}'" PARENT_SCOPE)
        return()
    endif()
    get_filename_component(folder "${path}" DIRECTORY)
    if(folder STREQUAL "")
        set(folder .)
    endif()
    set(${out} "${folder}" PARENT_SCOPE)
endfunction()
