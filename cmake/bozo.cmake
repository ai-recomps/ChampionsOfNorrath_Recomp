# Champions of Norrath on BozoEngine: the game's EE code recompiled by bozo-recomp, CoN's runtime/ on BozoEngine's port
# API, every Sony library native.
#
#   cmake -S . -B build/bozo -G Ninja -DCON_ELF=<SLUS_205.65> [-DBOZO_ENGINE_DIR=<BozoEngine>] [-DBOZO_FFMPEG_ROOT=<dir>]
#
# Targets: con-headless (no window, BozoEngine's free host); with -DCON_WINDOW=ON con, the game in a window (norrath.exe
# on Windows: CON is a reserved file name there).
# Without CON_ELF: the tests, and con_compile_check, which compiles runtime/ and the runners against a stand-in
# con_functions.h (tools/con_functions_stub.py), so a machine without the disc still compiles every line of them.

set(BOZO_ENGINE_DIR "" CACHE PATH "BozoEngine's source tree (default: the release cmake/bozo_engine.json pins, in BozoEngine/)")
if(NOT BOZO_ENGINE_DIR OR BOZO_ENGINE_DIR STREQUAL "${CMAKE_SOURCE_DIR}/BozoEngine")
    include("${CMAKE_CURRENT_LIST_DIR}/bozo_engine_fetch.cmake")
    set(BOZO_ENGINE_DIR "${bozo_engine_tree}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/bozo_engine.json")
endif()
set(CON_ELF "" CACHE FILEPATH "CoN's executable (SLUS_205.65), extracted from the disc")
set(CON_IRX_DIR "" CACHE PATH "The disc's BG/0MOD folder (default: next to CON_ELF)")
set(CON_GEN_FILES 32 CACHE STRING "How many .cpp files the generated code is split into")
# The generated code is large and its build is dominated by the optimiser: GCC -O1 takes ~25 s per 3 MB chunk, -Og
# (same game speed) ~11 s; Clang -O1 takes ~10 s, -O0 ~3 s. A player build wants the fast setting; CON_GEN_OPT can
# still be set to -O1/-O2 for a slower build.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(_con_gen_opt_default "-O0 -fomit-frame-pointer")
else()
    set(_con_gen_opt_default "-Og")
endif()
# No stack protector (Linux distributions turn it on): it only costs time here, guest memory is not on the stack.
string(APPEND _con_gen_opt_default " -fno-stack-protector")
set(CON_GEN_OPT "${_con_gen_opt_default}" CACHE STRING "Optimisation flags of the generated code")
option(CON_WINDOW "Build con, the game in a window (BozoEngine's bozo_app: SDL3, OpenGL 3.3)" OFF)
if(NOT BOZO_ENGINE_DIR OR NOT EXISTS "${BOZO_ENGINE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "CoN: set BOZO_ENGINE_DIR to BozoEngine's source tree")
endif()
if(CON_ELF AND NOT EXISTS "${CON_ELF}")
    message(FATAL_ERROR "CoN: CON_ELF ${CON_ELF} not found")
elseif(NOT CON_ELF)
    message(STATUS "CoN: no CON_ELF, building the engine, CoN's tests and con_compile_check (the game's own sources compiled, not linked)")
endif()
if(CON_ELF AND NOT CON_IRX_DIR)
    get_filename_component(con_disc "${CON_ELF}" DIRECTORY)
    set(CON_IRX_DIR "${con_disc}/BG/0MOD")
endif()
foreach(m LIBSD SDRDRV HELLO)
    if(CON_ELF AND NOT EXISTS "${CON_IRX_DIR}/${m}.IRX")
        message(FATAL_ERROR "CoN: ${CON_IRX_DIR}/${m}.IRX not found (set CON_IRX_DIR to the disc's BG/0MOD folder)")
    endif()
endforeach()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(BOZO_TMB_ELF "" CACHE FILEPATH "" FORCE)
set(BOZO_APP ${CON_WINDOW} CACHE BOOL "" FORCE)
set(BOZO_INVITES OFF CACHE BOOL "" FORCE) # a ready-made library for the engine's own online play, which CoN does not use
include("${CMAKE_CURRENT_LIST_DIR}/bozo_prebuilt.cmake")
# The standard headers, precompiled once for the engine and once for the port: parsing them was two thirds of the time
# both take to compile. Files with floating-point flags of their own cannot share it.
set(con_pch <algorithm> <array> <atomic> <chrono> <cmath> <condition_variable> <cstdint> <cstdio> <cstdlib> <cstring>
    <filesystem> <format> <fstream> <functional> <iterator> <map> <memory> <mutex> <set> <sstream> <stdexcept> <string>
    <string_view> <thread> <unordered_map> <utility> <vector>)
if(NOT con_prebuilt_engine)
    add_subdirectory("${BOZO_ENGINE_DIR}" bozo EXCLUDE_FROM_ALL)
    target_precompile_headers(bozo_recomp_lib PRIVATE ${con_pch})
    foreach(target bozo-recomp bozo-externals bozo_runtime_core bozo_libs bozo_render bozo_port bozo_host bozo_app)
        if(TARGET ${target})
            target_precompile_headers(${target} REUSE_FROM bozo_recomp_lib)
        endif()
    endforeach()
    set_source_files_properties("${BOZO_ENGINE_DIR}/runtime/libs/vu0.cpp" "${BOZO_ENGINE_DIR}/runtime/libs/libm.cpp"
        TARGET_DIRECTORY bozo_libs PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

add_library(con_textures OBJECT runtime/con_textures.cpp)
target_include_directories(con_textures PUBLIC "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con_textures PUBLIC bozo_libs bozo_render)
add_library(con_water OBJECT runtime/con_water.cpp)
target_include_directories(con_water PUBLIC "${CMAKE_SOURCE_DIR}/runtime")
set_source_files_properties(runtime/con_vu0.cpp PROPERTIES COMPILE_OPTIONS "-frounding-math;-ffp-contract=off"
    SKIP_PRECOMPILE_HEADERS ON)
add_executable(con-vu0-tests tests/con_vu0_tests.cpp runtime/con_vu0.cpp)
target_link_libraries(con-vu0-tests PRIVATE bozo_port)
add_test(NAME con-vu0-tests COMMAND con-vu0-tests)
add_executable(con-camera-tests tests/con_camera_tests.cpp)
target_include_directories(con-camera-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con-camera-tests PRIVATE bozo_port)
add_test(NAME con-camera-tests COMMAND con-camera-tests)
add_executable(con-lights-tests tests/con_lights_tests.cpp runtime/con_lights.cpp)
target_include_directories(con-lights-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con-lights-tests PRIVATE bozo_render)
add_test(NAME con-lights-tests COMMAND con-lights-tests)
add_executable(con-parry-tests tests/con_parry_tests.cpp)
target_include_directories(con-parry-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
add_test(NAME con-parry-tests COMMAND con-parry-tests)
add_executable(con-feet-tests tests/con_feet_tests.cpp)
target_include_directories(con-feet-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con-feet-tests PRIVATE bozo_port)
add_test(NAME con-feet-tests COMMAND con-feet-tests)
add_executable(con-mods-tests tests/con_mods_tests.cpp)
target_include_directories(con-mods-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con-mods-tests PRIVATE bozo_port)
add_test(NAME con-mods-tests COMMAND con-mods-tests)
add_executable(con-water-tests tests/con_water_tests.cpp)
target_link_libraries(con-water-tests PRIVATE con_water)
add_test(NAME con-water-tests COMMAND con-water-tests)
add_executable(con-textures-tests tests/con_textures_tests.cpp)
target_link_libraries(con-textures-tests PRIVATE con_textures bozo_libs bozo_render)
add_test(NAME con-textures-tests COMMAND con-textures-tests)
add_executable(con-saves-tests tests/con_saves_tests.cpp)
target_link_libraries(con-saves-tests PRIVATE bozo_libs)
add_test(NAME con-saves-tests COMMAND con-saves-tests)
add_executable(con-save-image-tests tests/con_save_image_tests.cpp)
target_include_directories(con-save-image-tests PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
add_test(NAME con-save-image-tests COMMAND con-save-image-tests)
add_executable(con-tex-check EXCLUDE_FROM_ALL bozo/con_tex_check.cpp)
target_link_libraries(con-tex-check PRIVATE con_textures bozo_libs bozo_render)

if(CON_WINDOW)
    add_executable(con-seats-tests tests/con_seats_tests.cpp bozo/con_seats.cpp)
    target_include_directories(con-seats-tests PRIVATE "${CMAKE_SOURCE_DIR}/bozo")
    target_link_libraries(con-seats-tests PRIVATE bozo_app)
    add_test(NAME con-seats-tests COMMAND con-seats-tests)
endif()

set(gen_dir "${CMAKE_BINARY_DIR}/con_gen")
file(GLOB CON_RUNTIME_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/runtime/*.cpp")
# The release this source is, for con_net.cpp: two versions must not play together.
set(CON_RELEASE dev)
if(EXISTS "${CMAKE_SOURCE_DIR}/release.ini")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/release.ini")
    file(STRINGS "${CMAKE_SOURCE_DIR}/release.ini" release_line REGEX "^version *=")
    string(REGEX REPLACE "^version *= *" "" CON_RELEASE "${release_line}")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/con_release/con_release.h" CONTENT "#define CON_RELEASE \"@CON_RELEASE@\"\n" @ONLY)
list(REMOVE_ITEM CON_RUNTIME_SOURCES "${CMAKE_SOURCE_DIR}/runtime/con_textures.cpp" "${CMAKE_SOURCE_DIR}/runtime/con_water.cpp")
set(CON_HEADLESS_SOURCES bozo/con_headless.cpp bozo/con_drive.cpp)
set(CON_WINDOW_SOURCES bozo/con_window.cpp bozo/con_seats.cpp bozo/con_picture.cpp)

if(NOT CON_ELF)
    set(check_sources ${CON_RUNTIME_SOURCES})
    foreach(source ${CON_HEADLESS_SOURCES} ${CON_WINDOW_SOURCES})
        list(APPEND check_sources "${CMAKE_SOURCE_DIR}/${source}")
    endforeach()
    add_custom_command(
        OUTPUT ${gen_dir}/con_functions.h
        COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/con_functions_stub.py" ${gen_dir}/con_functions.h ${check_sources}
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/con_functions_stub.py" ${check_sources}
        COMMENT "Writing the stand-in con_functions.h")
    add_custom_target(con_functions_stub DEPENDS ${gen_dir}/con_functions.h)
    add_library(con_compile_check OBJECT ${CON_RUNTIME_SOURCES} ${CON_HEADLESS_SOURCES})
    target_include_directories(con_compile_check PRIVATE "${CMAKE_SOURCE_DIR}/runtime" ${gen_dir} "${CMAKE_BINARY_DIR}/con_release")
    target_link_libraries(con_compile_check PRIVATE con_textures con_water bozo_port bozo_render bozo_libs bozo_runtime_core bozo_host)
    target_compile_definitions(con_compile_check PRIVATE BOZO_RUN_DEFAULT_ELF="")
    add_dependencies(con_compile_check con_functions_stub)
    if(CON_WINDOW)
        target_sources(con_compile_check PRIVATE ${CON_WINDOW_SOURCES})
        target_link_libraries(con_compile_check PRIVATE bozo_app)
    endif()
    return()
endif()

set(overrides_list "${gen_dir}/con_overrides.txt")
set(externals "${gen_dir}/con_externals.txt")

add_custom_command(
    OUTPUT ${overrides_list}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${gen_dir}
    COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/con_overrides_list.py" "${CMAKE_SOURCE_DIR}/runtime" ${overrides_list}
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/con_overrides_list.py" ${CON_RUNTIME_SOURCES}
    COMMENT "Listing CoN's overrides")
add_custom_command(
    OUTPUT ${externals}
    COMMAND bozo-externals ${CON_ELF} ${externals} --overrides ${overrides_list} --stubs "${CMAKE_SOURCE_DIR}/recomp/con_stubs.txt"
    DEPENDS bozo-externals ${overrides_list} "${CMAKE_SOURCE_DIR}/recomp/con_stubs.txt" ${CON_ELF}
    COMMENT "Writing the externals list")

set(gen_files ${gen_dir}/con_functions.h ${gen_dir}/con_table.cpp)
math(EXPR last "${CON_GEN_FILES} - 1")
foreach(i RANGE ${last})
    string(LENGTH "${i}" len)
    if(len EQUAL 1)
        set(n "00${i}")
    elseif(len EQUAL 2)
        set(n "0${i}")
    else()
        set(n "${i}")
    endif()
    list(APPEND gen_files ${gen_dir}/con_${n}.cpp)
endforeach()
add_custom_command(
    OUTPUT ${gen_files}
    COMMAND bozo-recomp ${CON_ELF} ${gen_dir} --prefix con --files ${CON_GEN_FILES} --no-comments --externals ${externals}
    DEPENDS bozo-recomp ${externals} ${CON_ELF}
    COMMENT "Recompiling CoN")
add_custom_target(con_recompile DEPENDS ${gen_files})
add_library(con_generated OBJECT ${gen_files})
target_link_libraries(con_generated PUBLIC bozo_runtime_headers)
target_include_directories(con_generated PUBLIC ${gen_dir})
separate_arguments(CON_GEN_FLAGS UNIX_COMMAND "${CON_GEN_OPT}")
target_compile_options(con_generated PRIVATE ${CON_GEN_FLAGS} -w)
target_compile_definitions(con_generated PRIVATE BOZO_OPS_CALLED) # runtime/con_ops.cpp has the arithmetic
# con_functions.h lists every recompiled function (about 3.4 MB); precompile it and bozo/recomp.h once instead of
# parsing them in all 33 generated files.
target_precompile_headers(con_generated PRIVATE "${gen_dir}/con_functions.h")

set(irx_dir "${gen_dir}/iop")
set(native_irx "${BOZO_ENGINE_DIR}/tools/native_irx")
set(irx_sources)
set(irx_images)
foreach(spec "LIBSD:libsd:0x8000:libsd" "SDRDRV:sdrdrv:0xe000:" "HELLO:hello:0x10000:")
    string(REPLACE ":" ";" spec "${spec}")
    list(GET spec 0 module)
    list(GET spec 1 stem)
    list(GET spec 2 base)
    list(GET spec 3 flag)
    add_custom_command(
        OUTPUT ${irx_dir}/${stem}.json ${irx_dir}/${stem}.bin ${irx_dir}/${stem}_iop.cpp
        COMMAND ${CMAKE_COMMAND} -E make_directory ${irx_dir}
        COMMAND Python3::Interpreter -I "${native_irx}/relocate.py" "${CON_IRX_DIR}/${module}.IRX" ${base} ${irx_dir}/${stem}
        COMMAND Python3::Interpreter -I "${native_irx}/recompile.py" ${irx_dir}/${stem}.json --out ${irx_dir}
        DEPENDS "${CON_IRX_DIR}/${module}.IRX" "${native_irx}/relocate.py" "${native_irx}/recompile.py"
        COMMENT "Compiling ${module}.IRX")
    list(APPEND irx_sources ${irx_dir}/${stem}_iop.cpp)
    if(flag)
        list(APPEND irx_images ${irx_dir}/${stem}.json:${flag})
    else()
        list(APPEND irx_images ${irx_dir}/${stem}.json)
    endif()
endforeach()
add_custom_command(
    OUTPUT ${irx_dir}/con_irx_images.cpp
    COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/con_irx_images.py" "${native_irx}" ${irx_dir}/con_irx_images.cpp ${irx_images}
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/con_irx_images.py" ${irx_sources}
    COMMENT "Writing CoN's IOP module images")
add_library(con_iop OBJECT ${irx_sources} ${irx_dir}/con_irx_images.cpp)
target_include_directories(con_iop PRIVATE "${CMAKE_SOURCE_DIR}/runtime")
target_link_libraries(con_iop PUBLIC bozo_runtime_headers bozo_libs)
target_compile_options(con_iop PRIVATE -w)

add_library(con_runtime OBJECT ${CON_RUNTIME_SOURCES})
target_include_directories(con_runtime PUBLIC "${CMAKE_SOURCE_DIR}/runtime" ${gen_dir} "${CMAKE_BINARY_DIR}/con_release")
target_link_libraries(con_runtime PUBLIC con_textures con_water bozo_port bozo_render bozo_libs bozo_runtime_core)
add_dependencies(con_runtime con_generated)
target_precompile_headers(con_runtime PRIVATE ${con_pch} "${gen_dir}/con_functions.h")
if(WIN32)
    target_link_libraries(con_runtime PUBLIC ws2_32) # con_net.cpp: Winsock
endif()

add_executable(con-headless ${CON_HEADLESS_SOURCES})
target_link_libraries(con-headless PRIVATE con_runtime con_textures con_water con_generated con_iop bozo_host)
target_compile_definitions(con-headless PRIVATE BOZO_RUN_DEFAULT_ELF="${CON_ELF}")


if(CON_WINDOW)
    # con_game, not con: CON is a reserved device name on Windows, CMakeFiles/con.dir included.
    add_executable(con_game ${CON_WINDOW_SOURCES})
    set_target_properties(con_game PROPERTIES OUTPUT_NAME con)
    target_link_libraries(con_game PRIVATE con_runtime con_textures con_water con_generated con_iop bozo_host bozo_app)
    target_compile_definitions(con_game PRIVATE BOZO_RUN_DEFAULT_ELF="${CON_ELF}")
    if(NOT WIN32)
        set(CON_ICON_RGBA "${CMAKE_SOURCE_DIR}/docs/branding/norrath_icon_128.rgba")
        target_compile_definitions(con_game PRIVATE CON_ICON_RGBA="${CON_ICON_RGBA}")
        set_source_files_properties(bozo/con_window.cpp PROPERTIES OBJECT_DEPENDS "${CON_ICON_RGBA}")
    endif()
    if(WIN32)
        set_target_properties(con_game PROPERTIES OUTPUT_NAME norrath)
        set(CON_ICON "${CMAKE_SOURCE_DIR}/docs/branding/norrath.ico")
        set(CON_MANIFEST "${CMAKE_SOURCE_DIR}/bozo/norrath.manifest")
        configure_file(bozo/norrath.rc.in "${CMAKE_BINARY_DIR}/norrath.rc" @ONLY)
        enable_language(RC)
        set_source_files_properties("${CMAKE_BINARY_DIR}/norrath.rc" PROPERTIES OBJECT_DEPENDS "${CON_ICON};${CON_MANIFEST}")
        target_sources(con_game PRIVATE "${CMAKE_BINARY_DIR}/norrath.rc")
        if(MINGW)
            target_link_options(con_game PRIVATE -static -Wl,--stack,268435456)
        endif()
        option(CON_GUI_SUBSYSTEM "norrath.exe without a console window (a player's build)" OFF)
        if(CON_GUI_SUBSYSTEM)
            set_target_properties(con_game PROPERTIES WIN32_EXECUTABLE ON)
        endif()
    endif()
endif()
