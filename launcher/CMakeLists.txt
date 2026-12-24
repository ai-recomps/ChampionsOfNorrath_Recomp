cmake_minimum_required(VERSION 3.21)
project(CoN_Launcher LANGUAGES C CXX)

# No C++ modules are used: no module scan (a compiler-independent setting, kept for spaced/non-ASCII kit paths).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# CoN Launcher.exe (con-launcher on Linux): what a player double-clicks. It checks their disc image, runs
# scripts/con_build.py with the build kit's Python (the system's python3 on Linux), shows its progress, and starts the
# game. Its own small project (the game's CMake needs the disc): SDL3 and Dear ImGui at the releases BozoEngine pins
# (its runtime/CMakeLists.txt: the same archives and SHA-256), ImGui's own SDL3 and OpenGL 3 backends, BozoEngine's PNG
# writer (the selftest's screenshots). On Windows a static GUI-subsystem exe that needs no DLL; on Linux libstdc++ and
# libgcc linked in, libcurl loaded when the update check runs.
#
# CoN Editor.exe (con-editor) beside it edits the player's own items, abilities and classes (mods.ini): the same window
# and look, src/editor_main.cpp instead of the launcher.
#
#   cmake -S launcher -B build/launcher -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/launcher        -> build/launcher/CoN Launcher.exe, or build/launcher/con-launcher
#
# Offline (the build kit): -DFETCHCONTENT_SOURCE_DIR_SDL3=<kit>/deps/sdl3-src -DFETCHCONTENT_SOURCE_DIR_IMGUI=<kit>/deps/
# imgui-src and -DLAUNCHER_FONT_DIR=<dir with Exo2[wght].ttf and OFL.txt, and optionally Cinzel[wght].ttf and OFL-Cinzel.txt>.

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# BozoEngine's tree (the pinned release beside launcher/): its PNG writer only.
set(LAUNCHER_BOZO_DIR "" CACHE PATH "BozoEngine's source tree (default: the release cmake/bozo_engine.json pins)")
if(NOT LAUNCHER_BOZO_DIR OR LAUNCHER_BOZO_DIR STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/../BozoEngine")
    include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/bozo_engine_fetch.cmake")
    set(LAUNCHER_BOZO_DIR "${bozo_engine_tree}")
endif()
if(NOT EXISTS "${LAUNCHER_BOZO_DIR}/runtime/render/png_write.cpp")
    message(FATAL_ERROR "No BozoEngine at ${LAUNCHER_BOZO_DIR}")
endif()

include(FetchContent)
# SDL3, static, without audio, camera, GPU or renderer (the launcher starts only the video subsystem: mouse and
# keyboard, OpenGL).
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
FetchContent_MakeAvailable(SDL3)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/b1bcb12a624af7509894c8e77dd47416997777fa.tar.gz
    URL_HASH SHA256=123926eb22d4990dea06bec0739d92f7790c8ee505b3d903fe2de7e5940f2c27
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
FetchContent_MakeAvailable(imgui) # no CMakeLists.txt of its own: only fetched

add_library(launcher_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp" "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp" "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp" "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp")
target_include_directories(launcher_imgui PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
# No demo window, no debug tools.
target_compile_definitions(launcher_imgui PUBLIC IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS
                                                 IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(launcher_imgui PUBLIC SDL3::SDL3-static)
target_compile_options(launcher_imgui PRIVATE -w)

# The type: Exo 2 (SIL Open Font License 1.1) from google/fonts at a pinned commit, embedded as a resource with its
# licence. Downloaded at configure time (never committed) unless LAUNCHER_FONT_DIR has the two files.
set(LAUNCHER_FONT_COMMIT "1796e34455b893092713d206e7f23e3e07699f00")
set(LAUNCHER_FONT_SHA256 "205a448676a2586f9c57c25f3d5c58ca8db7e6cf5edf7506783a010c6fe2bfb5")
set(LAUNCHER_FONT_DIR "" CACHE PATH "A folder with Exo2[wght].ttf and OFL.txt (google/fonts ofl/exo2) instead of the download")
set(_font_dir "${CMAKE_BINARY_DIR}/fonts")
if(LAUNCHER_FONT_DIR)
    file(COPY "${LAUNCHER_FONT_DIR}/Exo2[wght].ttf" "${LAUNCHER_FONT_DIR}/OFL.txt" DESTINATION "${_font_dir}")
elseif(NOT EXISTS "${_font_dir}/Exo2[wght].ttf")
    set(_raw "https://raw.githubusercontent.com/google/fonts/${LAUNCHER_FONT_COMMIT}/ofl/exo2")
    file(DOWNLOAD "${_raw}/Exo2%5Bwght%5D.ttf" "${_font_dir}/Exo2[wght].ttf"
        EXPECTED_HASH SHA256=${LAUNCHER_FONT_SHA256} STATUS _st)
    file(DOWNLOAD "${_raw}/OFL.txt" "${_font_dir}/OFL.txt")
endif()
file(SHA256 "${_font_dir}/Exo2[wght].ttf" _got)
if(NOT _got STREQUAL LAUNCHER_FONT_SHA256)
    message(FATAL_ERROR "Exo2[wght].ttf: SHA-256 ${_got}, expected ${LAUNCHER_FONT_SHA256} (google/fonts ${LAUNCHER_FONT_COMMIT})")
endif()
# windres does not like brackets in names.
configure_file("${_font_dir}/Exo2[wght].ttf" "${_font_dir}/exo2.ttf" COPYONLY)

# Cinzel (SIL OFL 1.1), the title and card headings only, same pinned google/fonts commit. Optional: if it is neither in
# LAUNCHER_FONT_DIR nor downloadable (and the hash matches), the launcher builds without it and uses Exo 2 for them.
set(LAUNCHER_CINZEL_SHA256 "f4d83d34d1f6c741193e4acf4b3dff9531e5a67b6aa65228d00a7db72a4e0f34")
set(_cz "${_font_dir}/Cinzel[wght].ttf")
set(_cz_ofl "${_font_dir}/OFL-Cinzel.txt")
if(LAUNCHER_FONT_DIR)
    if(EXISTS "${LAUNCHER_FONT_DIR}/Cinzel[wght].ttf" AND EXISTS "${LAUNCHER_FONT_DIR}/OFL-Cinzel.txt")
        file(COPY "${LAUNCHER_FONT_DIR}/Cinzel[wght].ttf" "${LAUNCHER_FONT_DIR}/OFL-Cinzel.txt" DESTINATION "${_font_dir}")
    endif()
elseif(NOT EXISTS "${_cz}" OR NOT EXISTS "${_cz_ofl}")
    set(_raw "https://raw.githubusercontent.com/google/fonts/${LAUNCHER_FONT_COMMIT}/ofl/cinzel")
    file(DOWNLOAD "${_raw}/Cinzel%5Bwght%5D.ttf" "${_cz}" EXPECTED_HASH SHA256=${LAUNCHER_CINZEL_SHA256} STATUS _st1)
    file(DOWNLOAD "${_raw}/OFL.txt" "${_cz_ofl}" STATUS _st2)
endif()
set(LAUNCHER_CINZEL "")
set(LAUNCHER_CINZEL_OFL "")
if(EXISTS "${_cz}" AND EXISTS "${_cz_ofl}")
    file(SHA256 "${_cz}" _got)
    if(_got STREQUAL LAUNCHER_CINZEL_SHA256)
        configure_file("${_cz}" "${_font_dir}/cinzel.ttf" COPYONLY)
        set(LAUNCHER_CINZEL "${_font_dir}/cinzel.ttf")
        set(LAUNCHER_CINZEL_OFL "${_cz_ofl}")
    endif()
endif()
if(NOT LAUNCHER_CINZEL)
    file(REMOVE "${_cz}" "${_cz_ofl}")
    message(WARNING "Cinzel[wght].ttf not available (or SHA-256 not ${LAUNCHER_CINZEL_SHA256}): the title and headings use Exo 2")
endif()

# The icon: the port's (docs/branding/norrath_icon_256.png and norrath_icon_1024.png), as a multi-size .ico.
set(_icon "${CMAKE_CURRENT_SOURCE_DIR}/../docs/branding/norrath.ico")

# The release's version and source commit (scripts/make_release.py passes them): shown in the footer, compared with
# GitHub's latest release by the update check, in the exe's version information. "dev" builds skip the check at start.
set(LAUNCHER_VERSION "dev" CACHE STRING "The release version (scripts/make_release.py: the tag or --version)")
set(LAUNCHER_COMMIT "" CACHE STRING "The ChampionsOfNorrath_Recomp commit the release is made from")
if(NOT LAUNCHER_VERSION MATCHES "^[A-Za-z0-9._+-]+$" OR NOT LAUNCHER_COMMIT MATCHES "^[0-9a-f]*$")
    message(FATAL_ERROR "LAUNCHER_VERSION / LAUNCHER_COMMIT: unexpected characters")
endif()
set(LAUNCHER_VERSION_NUMBERS 0 0 0)
if(LAUNCHER_VERSION MATCHES "^v?([0-9]+)[.]([0-9]+)[.]([0-9]+)")
    set(LAUNCHER_VERSION_NUMBERS ${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3})
endif()
set(LAUNCHER_FILE_TEXT "${LAUNCHER_VERSION}")
if(LAUNCHER_VERSION STREQUAL "installed") # src/main.cpp reads the release's; the exe has a number of its own
    set(LAUNCHER_VERSION_NUMBERS 1 0 0)
    set(LAUNCHER_FILE_TEXT "1.0.0")
endif()
list(JOIN LAUNCHER_VERSION_NUMBERS "," LAUNCHER_FILEVERSION)

set(LAUNCHER_EXO2 "${_font_dir}/exo2.ttf")
set(LAUNCHER_OFL "${_font_dir}/OFL.txt")
# The order decides the file: the launcher stays the same one in a release that does not change its code.
set(LAUNCHER_SOURCES src/main.cpp src/ui.cpp src/window.cpp src/build_model.cpp src/config.cpp
    "${LAUNCHER_BOZO_DIR}/runtime/render/png_write.cpp")
set(EDITOR_SOURCES src/editor_main.cpp src/mods_editor.cpp src/ui.cpp src/window.cpp src/config.cpp
    "${LAUNCHER_BOZO_DIR}/runtime/render/png_write.cpp")

if(WIN32)
    set(LAUNCHER_ICON "${_icon}")
    set(LAUNCHER_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/launcher.manifest")
    set(LAUNCHER_CINZEL_RC "")
    if(LAUNCHER_CINZEL)
        set(LAUNCHER_CINZEL_RC "CINZEL RCDATA \"${LAUNCHER_CINZEL}\"\nOFL_CINZEL RCDATA \"${LAUNCHER_CINZEL_OFL}\"")
    endif()
    set(PROGRAM_NAME "CoN Launcher")
    configure_file(launcher.rc.in "${CMAKE_BINARY_DIR}/launcher.rc" @ONLY)
    set(PROGRAM_NAME "CoN Editor")
    configure_file(launcher.rc.in "${CMAKE_BINARY_DIR}/editor.rc" @ONLY)
    set_source_files_properties("${CMAKE_BINARY_DIR}/launcher.rc" "${CMAKE_BINARY_DIR}/editor.rc" PROPERTIES OBJECT_DEPENDS "${_icon};${LAUNCHER_EXO2};${LAUNCHER_CINZEL};${LAUNCHER_MANIFEST}")
    enable_language(RC)

    add_executable(con_launcher WIN32 ${LAUNCHER_SOURCES} src/platform_win.cpp "${CMAKE_BINARY_DIR}/launcher.rc")
    set_target_properties(con_launcher PROPERTIES OUTPUT_NAME "CoN Launcher")
    add_executable(con_editor WIN32 ${EDITOR_SOURCES} src/platform_win.cpp "${CMAKE_BINARY_DIR}/editor.rc")
    set_target_properties(con_editor PROPERTIES OUTPUT_NAME "CoN Editor")
    target_link_libraries(con_editor PRIVATE launcher_imgui comdlg32 shell32 ole32 winhttp)
    target_link_libraries(con_launcher PRIVATE launcher_imgui comdlg32 shell32 ole32 winhttp)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        # No DLL besides Windows' own: libc++, libunwind (llvm-mingw) or libstdc++, libgcc, winpthread linked in; no debug information.
        # No link time in it: the same code gives the same file.
        target_link_options(con_launcher PRIVATE -static -s -Wl,--no-insert-timestamp)
        target_link_options(con_editor PRIVATE -static -s -Wl,--no-insert-timestamp)
    endif()
else()
    # The font and its licence assembled into the executable (.incbin), read back by plat::resource.
    add_executable(con_launcher ${LAUNCHER_SOURCES} src/platform_linux.cpp)
    set_target_properties(con_launcher PROPERTIES OUTPUT_NAME "con-launcher")
    add_executable(con_editor ${EDITOR_SOURCES} src/platform_linux.cpp)
    set_target_properties(con_editor PROPERTIES OUTPUT_NAME "con-editor")
    set(_icon_rgba "${CMAKE_CURRENT_SOURCE_DIR}/../docs/branding/norrath_icon_128.rgba")
    set(_linux_defs "LAUNCHER_EXO2_FILE=\"${LAUNCHER_EXO2}\";LAUNCHER_OFL_FILE=\"${LAUNCHER_OFL}\";LAUNCHER_ICON_FILE=\"${_icon_rgba}\"")
    if(LAUNCHER_CINZEL)
        list(APPEND _linux_defs "LAUNCHER_CINZEL_FILE=\"${LAUNCHER_CINZEL}\"" "LAUNCHER_CINZEL_OFL_FILE=\"${LAUNCHER_CINZEL_OFL}\"")
    endif()
    set_source_files_properties(src/platform_linux.cpp PROPERTIES
        COMPILE_DEFINITIONS "${_linux_defs}"
        OBJECT_DEPENDS "${LAUNCHER_EXO2};${LAUNCHER_OFL};${_icon_rgba};${LAUNCHER_CINZEL};${LAUNCHER_CINZEL_OFL}")
    find_package(Threads REQUIRED)
    target_link_libraries(con_launcher PRIVATE launcher_imgui Threads::Threads ${CMAKE_DL_LIBS})
    target_link_options(con_launcher PRIVATE -static-libstdc++ -static-libgcc -s)
    target_link_libraries(con_editor PRIVATE launcher_imgui Threads::Threads ${CMAKE_DL_LIBS})
    target_link_options(con_editor PRIVATE -static-libstdc++ -static-libgcc -s)
endif()
target_include_directories(con_launcher PRIVATE "${LAUNCHER_BOZO_DIR}/runtime/include")
# ../runtime: con_mods_file.h alone, the game's reader of mods.ini.
target_include_directories(con_editor PRIVATE "${LAUNCHER_BOZO_DIR}/runtime/include" "${CMAKE_CURRENT_SOURCE_DIR}/../runtime")
target_compile_definitions(con_launcher PRIVATE CON_VERSION="${LAUNCHER_VERSION}" CON_COMMIT="${LAUNCHER_COMMIT}")

# The update check's version order and release choice, without a display or the network (src/update_order.h).
option(LAUNCHER_TESTS "Build the launcher's unit tests" OFF)
if(LAUNCHER_TESTS)
    enable_testing()
    add_executable(launcher-update-tests tests/update_order_tests.cpp)
    target_include_directories(launcher-update-tests PRIVATE src)
    add_test(NAME launcher-update-tests COMMAND launcher-update-tests)
endif()
