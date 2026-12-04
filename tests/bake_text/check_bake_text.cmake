# =============================================================================
# tests/bake_text/check_bake_text.cmake: a baked text holds exactly its file's bytes
#
# tools/bake_text.cmake (perdia_bake_text) turns a file into a C array. This
# script bakes two awkward files and checks the result:
#   - tests/bake_text/tricky.txt: quotes, backslashes, "*/", trigraphs,
#     a tab, CR LF, UTF-8, CMake's own ${...} and ';', no final newline;
#   - a long file it writes here: every byte from 1 to 255 over and over,
#     past 64 KB, in one line (longer than some compilers take as a literal).
# Then it compiles both baked .c files with tests/bake_text/check_bake_text.c, with
# the warnings the engine uses made errors, and runs the program, which
# compares each baked array with its file byte for byte.
# Run by ctest as engine.bake_text (CMakeLists.txt), in script mode:
#     cmake -DBAKE=... -DTRICKY=... -DCHECKER=... -DWORK=... -DCC=...
#           [-DSYSROOT=...] -P tests/bake_text/check_bake_text.cmake
# =============================================================================
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

# The long file: the 255 bytes 1..255 (CMake strings cannot hold a 0),
# doubled until it is past 64 KB.
set(all "")
foreach(code RANGE 1 255)
    string(ASCII ${code} ch)
    string(APPEND all "${ch}")
endforeach()
set(long "${all}")
foreach(twice RANGE 1 9)   # 255 bytes * 2^9 = 130560 bytes
    string(APPEND long "${long}")
endforeach()
file(WRITE ${WORK}/long.bin "${long}")

foreach(pair "${TRICKY};bake_tricky" "${WORK}/long.bin;bake_long")
    list(GET pair 0 in)
    list(GET pair 1 name)
    execute_process(COMMAND ${CMAKE_COMMAND} -DIN=${in} -DOUT_DIR=${WORK} -DNAME=${name} -P ${BAKE}
                    RESULT_VARIABLE result ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "the bake of ${in} failed:\n${errors}")
    endif()
endforeach()

# A name that is no C name is refused.
execute_process(COMMAND ${CMAKE_COMMAND} -DIN=${TRICKY} -DOUT_DIR=${WORK} -DNAME=2bad -P ${BAKE}
                RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
if(result EQUAL 0)
    message(FATAL_ERROR "the bake took '2bad' as a C name")
endif()

# Compile and run the checker with the baked files.
set(flags -std=c17 -Wall -Wextra -Wpedantic -Wconversion -Wno-sign-conversion -Wmissing-prototypes -Werror)
if(SYSROOT)
    list(APPEND flags -isysroot ${SYSROOT})
endif()
execute_process(COMMAND ${CC} ${flags} -I${WORK} -o ${WORK}/check_bake_text
                        ${CHECKER} ${WORK}/baked/bake_tricky.c ${WORK}/baked/bake_long.c
                RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the baked files do not compile cleanly:\n${out}${errors}")
endif()
execute_process(COMMAND ${WORK}/check_bake_text ${TRICKY} ${WORK}/long.bin
                RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "a baked text differs from its file:\n${out}${errors}")
endif()
