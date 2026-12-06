# =============================================================================
# tests/data/outside_host: a host OUTSIDE the engine's repository, as another
# project makes one (the engine.outside_host test configures and builds it)
#
# A project of its own that pulls the engine in with add_subdirectory, builds
# no game (PERDIA_GAMES empty) and adds one host with perdia_add_host: its own
# C file, and its own compute shader compiled into <build>/outside/shaders/
# beside the engine's (SHADER_SOURCES). Run it unattended:
#     <build>/outside/perdia_outside --frames 30 --snap shot.bmp
# The engine's folder comes from PERDIA_ENGINE_DIR (the test passes it).
# =============================================================================
cmake_minimum_required(VERSION 3.26)
project(perdia_outside_host C)

set(PERDIA_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../.." CACHE PATH "The engine's folder")
set(PERDIA_GAMES "" CACHE STRING "No game: this project is a host")
add_subdirectory(${PERDIA_ENGINE_DIR} perdia-engine)

perdia_add_host(perdia_outside FOLDER outside SHADERS
                SOURCES main.c
                SHADER_SOURCES outside_waves.comp)
