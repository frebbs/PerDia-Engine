# =============================================================================
# tests/check_tuning_spelling.cmake: the bake writes the value, not the text
#
# tools/bake_tuning.py reads each number with Python, which takes "010" as ten
# and "1_000" as a thousand, and checks THAT value against the list's min and
# max. A C compiler reads the same text differently: a number starting with 0
# is octal (base 8), so "010" is 8, and "08" or "1_000" do not compile. So the
# bake must write the value it checked, in a spelling C reads the same way.
# This script bakes tests/data/parts/tuning_spelling.cfg (first_number = 05,
# second_number = 010) and fails unless the baked header says 5.0f and 10.
# Run by ctest as engine.tuning_spelling (CMakeLists.txt), in script mode:
#     cmake -DPYTHON=... -DBAKE=... -DLIST=... -DCFG=... -DOUT=...
#           -DENGINE_LIST=... -DENGINE_CFG=... -P check_tuning_spelling.cmake
# =============================================================================
execute_process(COMMAND ${PYTHON} ${BAKE} ${LIST} ${CFG} ${OUT} ${ENGINE_LIST} ${ENGINE_CFG}
                RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the bake refused ${CFG}:\n${errors}")
endif()
file(READ ${OUT} baked)
if(NOT baked MATCHES "TV\\(first_number, 5\\.0f\\)")
    message(FATAL_ERROR "first_number = 05 was not written as 5.0f in ${OUT}")
endif()
if(NOT baked MATCHES "TV\\(second_number, 10\\)")
    message(FATAL_ERROR "second_number = 010 was not written as 10 in ${OUT} (as text, C reads 010 as octal 8)")
endif()
