# =============================================================================
# tools/bake_text.cmake: bakes a text file into the program as a C string
#
# The step perdia_bake_text (CMakeLists.txt) adds to a game's build runs this
# file as a CMake script, so no Python or other tool is needed:
#
#     cmake -DIN=data/script.txt -DOUT_DIR=<build>/<id>/generated
#           -DNAME=story_text -P tools/bake_text.cmake
#
# It writes two files into OUT_DIR/baked/:
#
#     story_text.h   extern const char story_text[];       the bytes, then '\0'
#                    extern const size_t story_text_size;   how many bytes the file has
#     story_text.c   const char story_text[] = { 0x23, 0x20, ..., 0x00 };
#
# so a game writes #include "baked/story_text.h" and reads story_text as an
# ordinary C string: the program holds the text and never opens the file
# while it runs (the World stays a pure function of its inputs, and a test
# reads the very text the game plays, as the tuning is baked).
#
# Why an array of numbers and not a "..." literal: no byte of the file needs
# escaping (a quote, a backslash, a "*/", a "??/" trigraph, a tab, a CR, a
# UTF-8 letter), and no compiler limit on the length of a string literal
# applies (C17 promises only 4095 characters; MSVC stops at about 64 KB).
# A byte of 0x80 or more is written (char)0xE2: 'char' may be signed, and
# without the cast the compiler would warn that 226 does not fit.
# =============================================================================

if(NOT DEFINED IN OR NOT DEFINED OUT_DIR OR NOT DEFINED NAME)
    message(FATAL_ERROR "bake_text.cmake needs -DIN=, -DOUT_DIR= and -DNAME=")
endif()
if(NOT NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "bake_text.cmake: '${NAME}' is not a C name")
endif()

file(READ "${IN}" hex HEX)                                            # the whole file, two hex digits a byte
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")   # "23e2" -> "0x23,0xe2,"
string(REGEX REPLACE "0x([89a-f][0-9a-f])," "(char)0x\\1," bytes "${bytes}")   # bytes 0x80..0xff get a cast
# Sixteen bytes a line, so the file stays readable and no line is huge. A
# CMake regular expression has no {16}: the sixteen-item pattern is built.
set(item "[^,]*,")
string(REPEAT "${item}" 16 sixteen)
string(REGEX REPLACE "(${sixteen})" "\\1\n    " bytes "${bytes}")

set(header "/* Written by tools/bake_text.cmake from ${IN}: do not edit (edit that file). */\n")
file(WRITE "${OUT_DIR}/baked/${NAME}.h"
"${header}#pragma once\n\n#include <stddef.h>   /* size_t */\n\n"
"/* The file's bytes, then a '\\0': an ordinary C string. */\n"
"extern const char ${NAME}[];\n"
"/* How many bytes the file has (the '\\0' after them not counted). */\n"
"extern const size_t ${NAME}_size;\n")
file(WRITE "${OUT_DIR}/baked/${NAME}.c"
"${header}#include \"baked/${NAME}.h\"\n\n"
"const char ${NAME}[] = {\n    ${bytes}0x00\n};\n"
"const size_t ${NAME}_size = sizeof ${NAME} - 1;   /* the array's bytes less the '\\0' */\n")
