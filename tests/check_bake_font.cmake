# =============================================================================
# tests/check_bake_font.cmake: the font bake gives the same bytes every time
#
# tools/bake_font.c turns a font file into C data (the real font's atlas,
# render/sdffont.h). A build must not depend on when or how often it ran:
# this bakes one face again and compares the result, byte for byte, with the
# file the build compiled. Files that are not fonts must be refused cleanly:
# exit code EXACTLY 1 and a message, so a crash (a signal, which CMake
# reports as text, not 1) fails the test. Run by ctest as engine.bake_font, in script mode:
#     cmake -DTOOL=<perdia_bake_font> -DFONT=<a .ttf> -DNAME=<its C name>
#           -DBUILT=<the build's baked .c> -DWORK=<a folder to write in>
#           -P check_bake_font.cmake
# =============================================================================
cmake_minimum_required(VERSION 3.26)   # the same policies as the build (CMakeLists.txt)

if(NOT DEFINED TOOL OR NOT DEFINED FONT OR NOT DEFINED NAME OR NOT DEFINED BUILT OR NOT DEFINED WORK)
    message(FATAL_ERROR "check_bake_font.cmake needs -DTOOL=, -DFONT=, -DNAME=, -DBUILT= and -DWORK=")
endif()
file(MAKE_DIRECTORY ${WORK})
set(again ${WORK}/again.c)
execute_process(COMMAND ${TOOL} ${FONT} ${again} ${NAME} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "baking ${FONT} failed (${result})")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${again} ${BUILT} RESULT_VARIABLE differs)
if(NOT differs EQUAL 0)
    message(FATAL_ERROR "a second bake of ${FONT} differs from ${BUILT}: the bake is not deterministic")
endif()

# Files that are not fonts are refused, not baked into nonsense, and not
# crashed on: bake_font checks a file before stb_truetype reads it (the
# top of tools/bake_font.c). Each is ASCII, as file(WRITE) writes text:
#   text       a text file
#   cut_dir    a font's tag ("true") whose table directory is garbage and
#              cut off ("zz" says 31354 tables; the file holds none)
#   far_table  a tag and a whole directory (8224 tables of 16 bytes,
#              "  " being 0x2020), each table's offset (0x20202020)
#              pointing far past the end of the file
string(REPEAT "                " 8224 far_directory)
set(bad_text "this is not a font\n")
set(bad_cut_dir "truezzzzgarbage")
set(bad_far_table "true        ${far_directory}")
# A tool that crashes here (an old build of it) must fail the test quietly: with the core limit at 0 no crash
# report is made and no desktop crash dialog opens on every run.
set(quiet_run "")
if(UNIX)
    set(quiet_run sh -c "ulimit -c 0 && exec \"$0\" \"$@\"")   # (no ';': it would split the list)
endif()
foreach(bad text cut_dir far_table)
    file(WRITE ${WORK}/not_a_font_${bad}.ttf "${bad_${bad}}")
    execute_process(COMMAND ${quiet_run} ${TOOL} ${WORK}/not_a_font_${bad}.ttf ${WORK}/bad.c bad
                    RESULT_VARIABLE result ERROR_VARIABLE message)
    if(NOT result STREQUAL "1")
        message(FATAL_ERROR "bake_font on a file that is not a font (${bad}) ended with '${result}', not 1: ${message}")
    endif()
    if(NOT message MATCHES "is not a font this tool reads")
        message(FATAL_ERROR "bake_font refused a file that is not a font (${bad}) without saying why: ${message}")
    endif()
endforeach()
