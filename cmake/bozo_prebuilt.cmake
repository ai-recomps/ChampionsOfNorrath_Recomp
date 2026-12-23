# The release's ready-made SDL3 (Linux) or SDL3, ImGui, BozoEngine and recompiler (Windows), from scripts/prebuild.py:
# CON_PREBUILT is its folder (scripts/con_build.py sets it for a player's build). Sets con_prebuilt_engine when
# BozoEngine need not be compiled. What does not fit this source tree or this system is compiled from source.
set(CON_PREBUILT "" CACHE PATH "The release kit's deps/prebuilt (scripts/prebuild.py)")
set(con_prebuilt_engine OFF)
if(NOT CON_PREBUILT OR NOT CON_WINDOW OR NOT EXISTS "${CON_PREBUILT}/engine.release" OR NOT EXISTS "${BOZO_ENGINE_DIR}/.release")
    return()
endif()
file(READ "${CON_PREBUILT}/engine.release" con_prebuilt_of)
file(READ "${BOZO_ENGINE_DIR}/.release" con_prebuilt_for)
if(NOT con_prebuilt_of STREQUAL con_prebuilt_for)
    message(STATUS "CoN: the ready-made libraries are of another BozoEngine: compiling them")
    return()
endif()
if(NOT WIN32)
    # An older system's C library, or another processor: the library does not link there.
    file(WRITE "${CMAKE_BINARY_DIR}/con_prebuilt_check.c" "_Bool SDL_Init(unsigned); int main(void) { return SDL_Init(0); }\n")
    try_compile(CON_PREBUILT_LINKS "${CMAKE_BINARY_DIR}/con_prebuilt_check" "${CMAKE_BINARY_DIR}/con_prebuilt_check.c"
        LINK_LIBRARIES "${CON_PREBUILT}/lib/libSDL3.a" -pthread m ${CMAKE_DL_LIBS})
    if(NOT CON_PREBUILT_LINKS)
        message(STATUS "CoN: the ready-made SDL3 does not link here: compiling it")
        return()
    endif()
endif()
include("${CON_PREBUILT}/sdl3.cmake")
# A folder without a CMakeLists.txt: FetchContent then adds nothing, and the engine links the target above.
set(FETCHCONTENT_SOURCE_DIR_SDL3 "${CON_PREBUILT}" CACHE PATH "" FORCE)
# Without its programs (an antivirus can take unsigned ones away) the engine is compiled.
if(EXISTS "${CON_PREBUILT}/lib/bozo-recomp.exe" AND EXISTS "${CON_PREBUILT}/lib/bozo-externals.exe")
    find_package(Threads REQUIRED)
    include("${CON_PREBUILT}/engine.cmake")
    set(con_prebuilt_engine ON)
endif()
message(STATUS "CoN: using the release's ready-made libraries")
