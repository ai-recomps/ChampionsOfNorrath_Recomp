# The parts of a player's build that are the same for everybody, compiled when a release is made (scripts/prebuild.py):
# SDL3, and with CON_PREBUILT_ENGINE BozoEngine and Dear ImGui too. Nothing of the game is in them. The imported targets
# are SDL's own export files and <build>/engine.cmake.
cmake_minimum_required(VERSION 3.21)
project(ConPrebuilt LANGUAGES C CXX)

set(BOZO_ENGINE_DIR "" CACHE PATH "BozoEngine's source tree")
option(CON_PREBUILT_ENGINE "BozoEngine and Dear ImGui too, not only SDL3" OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(BOZO_APP ON CACHE BOOL "" FORCE)
set(BOZO_INVITES OFF CACHE BOOL "" FORCE)
add_subdirectory("${BOZO_ENGINE_DIR}" bozo)
set(targets SDL3-static)
if(CON_PREBUILT_ENGINE)
    set(engine bozo-recomp bozo-externals bozo_recomp_lib bozo_runtime_headers bozo_runtime_core bozo_audio bozo_libs
        bozo_render bozo_port bozo_host bozo_profiler bozo_observe bozo_ui bozo_app)
    export(TARGETS ${engine} FILE "${CMAKE_BINARY_DIR}/engine.cmake")
    list(APPEND targets ${engine})
endif()
add_custom_target(prebuilt DEPENDS ${targets})
