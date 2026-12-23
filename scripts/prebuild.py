"""prebuild: the parts of a player's build that are the same for everybody, compiled when a release is made and put in
the kit's deps/prebuilt/ (scripts/make_release.py calls it; cmake/bozo_prebuilt.cmake uses it):

  Linux    SDL3. BozoEngine is not: it depends on the player's own C++ library and FFmpeg.
  Windows  SDL3, Dear ImGui, BozoEngine and its recompiler: the kit pins the compiler and FFmpeg.

Nothing of the game is in it. A build that cannot use it compiles the same things from their sources, as before."""

import os
import re
import shutil
import subprocess
import sys

PREBUILT = 'prebuilt'


def relocatable(text, places):
    """CMake export files with each folder of `places` [(folder, what to write)] replaced; ValueError when a path of
    this machine is left."""
    for folder, name in sorted(places, key=lambda p: -len(p[0])):
        text = text.replace(folder.rstrip('/') + '/', name + '/').replace(folder.rstrip('/') + '"', name + '"') \
                   .replace(folder.rstrip('/') + ';', name + ';')
    left = re.search(r'["; ]((?:/|[A-Za-z]:/)[^";\n]*)', re.sub(r'#.*', '', text))
    if left:
        raise ValueError('a path of this machine in the prebuilt parts: %s' % left.group(1))
    return text


def prebuild(source, kit, build, windows_toolchain=None, env=None, jobs=None, run=subprocess.check_call):
    """Compile into <kit>/deps/prebuilt, from <source>/BozoEngine and the kit's deps/. windows_toolchain: the bin
    folder of the kit's llvm-mingw for this machine (cross-built)."""
    source, kit, build = (os.path.realpath(p) for p in (source, kit, build))
    engine, deps = os.path.join(source, 'BozoEngine'), os.path.join(kit, 'deps')
    out = os.path.join(deps, PREBUILT)
    for d in (build, out):
        shutil.rmtree(d, ignore_errors=True)
    cmd = [shutil.which('cmake'), '-S', os.path.join(source, 'cmake', 'prebuilt'), '-B', build, '-G', 'Ninja',
           '-DCMAKE_BUILD_TYPE=Release', '-DBOZO_ENGINE_DIR=' + engine, '-DBOZO_BUILD_TOOLS=OFF', '-DBUILD_TESTING=OFF',
           '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', '-DFETCHCONTENT_SOURCE_DIR_SDL3=' + os.path.join(deps, 'sdl3-src'),
           '-DFETCHCONTENT_SOURCE_DIR_IMGUI=' + os.path.join(deps, 'imgui-src')]
    if windows_toolchain:
        # <windows.h> is <Windows.h> in ReShade's headers: the same file on Windows only.
        case = os.path.join(build + '-include')
        os.makedirs(case, exist_ok=True)
        with open(os.path.join(case, 'Windows.h'), 'w') as f:
            f.write('#include <windows.h>\n')
        t = lambda n: os.path.join(windows_toolchain, 'x86_64-w64-mingw32-' + n)  # noqa: E731
        cmd += ['-DCON_PREBUILT_ENGINE=ON', '-DCMAKE_SYSTEM_NAME=Windows', '-DCMAKE_SYSTEM_PROCESSOR=x86_64',
                '-DCMAKE_C_COMPILER=' + t('clang'), '-DCMAKE_CXX_COMPILER=' + t('clang++'),
                '-DCMAKE_RC_COMPILER=' + t('windres'), '-DCMAKE_CXX_FLAGS=-idirafter ' + case,
                '-DCMAKE_EXE_LINKER_FLAGS=-static', '-DBOZO_FFMPEG_ROOT=' + os.path.join(kit, 'ffmpeg'),
                '-DBOZO_REQUIRE_FFMPEG=ON']
    else:
        cmd += ['-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++']
    run(cmd, env=env)
    run([shutil.which('cmake'), '--build', build, '--target', 'prebuilt'] + (['-j', str(jobs)] if jobs else []), env=env)

    sdl = os.path.join(build, '_deps', 'sdl3-build')
    shutil.copytree(os.path.join(sdl, 'include-revision'), os.path.join(out, 'include'))
    exports = {'sdl3.cmake': [os.path.join(sdl, n) for n in ('SDL3headersTargets.cmake', 'SDL3staticTargets.cmake')]}
    if windows_toolchain:
        exports['engine.cmake'] = [os.path.join(build, 'engine.cmake')]
    places = [(os.path.join(sdl, 'include-revision'), '${CON_PREBUILT}/include'),
              (os.path.join(deps, 'sdl3-src'), '${CON_PREBUILT}/../sdl3-src'),
              (os.path.join(deps, 'imgui-src'), '${CON_PREBUILT}/../imgui-src'),
              (os.path.join(kit, 'ffmpeg'), '${CON_PREBUILT}/../../ffmpeg'), (engine, '${BOZO_ENGINE_DIR}')]
    for name, files in exports.items():
        text = ''.join(open(f, encoding='utf-8').read() for f in files)
        for path in re.findall(r'IMPORTED_LOCATION_RELEASE "([^"]+)"', text):
            os.makedirs(os.path.join(out, 'lib'), exist_ok=True)
            shutil.copy2(path, os.path.join(out, 'lib'))
            text = text.replace(path, '${CON_PREBUILT}/lib/' + os.path.basename(path))
        with open(os.path.join(out, name), 'w', encoding='utf-8') as f:
            f.write(relocatable(text, places))
    # The engine release and fixes this is of: cmake/bozo_prebuilt.cmake compares it with the source tree's.
    shutil.copyfile(os.path.join(engine, '.release'), os.path.join(out, 'engine.release'))
    return out


if __name__ == '__main__':
    if len(sys.argv) not in (4, 5):
        sys.exit('usage: prebuild.py <source> <kit> <build folder> [<llvm-mingw bin folder, for Windows>]')
    print(prebuild(*sys.argv[1:]))
