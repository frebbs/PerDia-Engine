# =============================================================================
# tests/check_outside_host.cmake: the engine.outside_host test
#
# Configures and builds tests/data/outside_host, a project OUTSIDE the engine
# that includes it with add_subdirectory, builds no game (PERDIA_GAMES empty)
# and adds a host with its own compute shader (perdia_add_host
# SHADER_SOURCES). Passes when both steps succeed and the host's program and
# its compiled shader are where perdia_add_host puts them.
#     cmake -DENGINE=<engine folder> -DWORK=<folder> -DGENERATOR=<name>
#           [-DMAKE_PROGRAM=<path>] [-DCC=<compiler>] [-DBUILD_TYPE=<type>] -P check_outside_host.cmake
# =============================================================================
set(project_dir ${ENGINE}/tests/data/outside_host)
set(args -S ${project_dir} -B ${WORK} -G ${GENERATOR} -DPERDIA_ENGINE_DIR=${ENGINE})
if(MAKE_PROGRAM)
    list(APPEND args -DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM})
endif()
if(CC)
    list(APPEND args -DCMAKE_C_COMPILER=${CC})
endif()
if(BUILD_TYPE)
    list(APPEND args -DCMAKE_BUILD_TYPE=${BUILD_TYPE})
endif()
execute_process(COMMAND ${CMAKE_COMMAND} ${args} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "engine.outside_host: configuring ${project_dir} failed (${result})")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} --build ${WORK} RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "engine.outside_host: building ${project_dir} failed (${result})")
endif()
foreach(made outside/perdia_outside outside/shaders/outside_waves.comp.spv outside/shaders/shape.vert.spv)
    if(NOT EXISTS ${WORK}/${made})
        message(FATAL_ERROR "engine.outside_host: ${made} was not made")
    endif()
endforeach()
message(STATUS "engine.outside_host: a host outside the engine, with its own compute shader, built")
