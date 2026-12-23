#!/usr/bin/env python3
"""make_build_kit: assembles the build kit scripts/con_build.py uses on a PC with nothing installed (no compiler, git,
network or Python): llvm-mingw's Clang, CMake and Ninja, a minimal static FFmpeg, the libraries' sources (SDL3, Dear ImGui)
and an embeddable Python. The game is built on BozoEngine, whose sources come with ChampionsOfNorrath_Recomp's (the release
cmake/bozo_engine.json pins, in BozoEngine/; a release's source/BozoEngine): its recompiler is built on the player's PC
with the rest. Made on Linux (the supported host: no Windows, MSYS2 or wine needed to make it; wine, when installed, only
runs the smoke tests of the Windows programs; make, sh and network for the downloads are needed); the kit is build
output, never committed.

  python3 scripts/make_build_kit.py --out ~/con_kit/kit [--downloads ~/con_kit/downloads] [--zip ~/con_kit/kit.zip]

The kit (con_build uses it when it sits in <ChampionsOfNorrath_Recomp>/kit or next to the ChampionsOfNorrath_Recomp folder, or with
--kit <dir>):
  toolchain/   llvm-mingw (mstorsjo, Clang + LLD + libc++ + the mingw-w64 UCRT runtime, the Windows-hosted x86_64 release,
               pinned, SHA-256 checked) with only the x86_64 target kept (no aarch64, armv7, i686, arm64ec, UWP; no
               debugger, language server, clang-tidy, sanitizer or fuzzer runtimes, IDL files, old / Store / API-set
               import libraries), plus the official CMake (cmake.exe and its share/cmake-<ver>) and Ninja. Everything
               a build runs is in toolchain/bin, which is also where the compiler finds its DLLs.
  ffmpeg/      FFmpeg (official release tarball, pinned, SHA-256 checked) configured LGPL-only with nothing but what
               the movies need: the MPEG-1/2 video decoders (BozoEngine's libmpeg, runtime/libs/mpeg_ffmpeg.cpp), with
               the MPEG program stream, raw MPEG video, ADX and AC-3 demuxers and parsers and the ADX decoder that
               SoulCaliburIII_Recomp's kit has too (one pinned configuration for The Bozos' kits),
               avformat, avcodec, swresample, swscale and avutil, built static: cross-compiled on this Linux PC by the
               same llvm-mingw release's Linux-hosted build (pinned too; work only, not in the kit)
  deps/        <name>-src: the FetchContent sources BozoEngine's CMake files pin (the same release archives, the same
               SHA-256), unpacked: sdl3-src (SDL 3.4.20) and imgui-src (Dear ImGui v1.92.7-docking, b1bcb12a)
  python/      the Windows embeddable Python (python.org, pinned, SHA-256 checked)
  sources/     the FFmpeg tarball the kit's FFmpeg is built from (LGPL: its corresponding source)
  licenses/    each package's license files (licenses/deps/<name>: SDL3's zlib licence, ImGui's MIT)
  kit_manifest.json   versions, sources, hashes, licenses, sizes

Steps (--only <step> runs one): toolchain, python, deps, ffmpeg, manifest; then --zip.
Standard library only.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import time
import urllib.error
import urllib.request
import zipfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.join(ROOT, 'scripts'))
from con_build import pe_imports  # noqa: E402

KIT_VERSION = 3  # 3: llvm-mingw (Clang) replaces MSYS2's GCC, made on Linux. 2: BozoEngine (SDL3 and ImGui sources, no prebuilt recompilers, no swscale)

# ---- pinned downloads (official upstream; a mirror of ours only as a fallback, held to the same SHA-256) ----
FFMPEG = {
    'version': '9.0.2',
    'url': 'https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz',
    # Tried only when the upstream address fails: the same file on our build-deps pre-release (ffmpeg.org dropped
    # the release runner's connections), held to the same SHA-256.
    'mirrors': ['https://github.com/TheBozos/TMB_Recomp/releases/download/build-deps/ffmpeg-9.0.2.tar.xz'],
    'sha256': '8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e',
    # ffmpeg-9.0.2.tar.xz.asc checked once with gpg against https://ffmpeg.org/ffmpeg-devel.asc:
    'signing_key': 'FCF986EA15E6E293A5644F10B4322F04D67658D8 (FFmpeg release signing key)',
    'license': 'LGPL-2.1-or-later',
}
PYTHON = {
    'version': '3.14.10',
    'url': 'https://www.python.org/ftp/python/3.14.10/python-3.14.10-embed-amd64.zip',
    'sha256': '90905e64a840557d8c1bc4f5b74db3d7ee85e3ffb217611cac1c7813acea4159',
    'license': 'PSF-2.0',
}
# llvm-mingw: the Windows-hosted x86_64 UCRT release goes in the kit; the Linux-hosted one of the same tag builds FFmpeg
# here. Every file's SHA-256 matches the digest GitHub shows for the release asset.
LLVM_MINGW_TAG = '20261215'
LLVM_MINGW_URL = 'https://github.com/mstorsjo/llvm-mingw/releases/download/%s/llvm-mingw-%s-ucrt-' % (
    LLVM_MINGW_TAG, LLVM_MINGW_TAG)
LLVM_MINGW = {
    'version': LLVM_MINGW_TAG + ' (LLVM/Clang 23.1.8, mingw-w64 UCRT)',
    'url': LLVM_MINGW_URL + 'x86_64.zip',
    'sha256': '3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797',
    'source_url': 'https://github.com/mstorsjo/llvm-mingw/archive/refs/tags/%s.tar.gz' % LLVM_MINGW_TAG,
    'license': 'Apache-2.0 WITH LLVM-exception (LLVM, libc++, libunwind, compiler-rt); mingw-w64: ZPL-2.1, '
               'public domain, MIT / BSD-style',
}
LLVM_MINGW_LINUX = {
    'url': LLVM_MINGW_URL + 'ubuntu-22.04-x86_64.tar.xz',
    'sha256': '7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be',
}
CMAKE = {
    'version': '4.5.2',
    'url': 'https://github.com/Kitware/CMake/releases/download/v4.5.2/cmake-4.5.2-windows-x86_64.zip',
    'sha256': '146cb18047db605762c0ac1297fc52236d6d03ac0b866a40bbd680534d96d01d',  # also in cmake-4.5.2-SHA-256.txt
    'source_url': 'https://github.com/Kitware/CMake/releases/download/v4.5.2/cmake-4.5.2.tar.gz',
    'license': 'BSD-3-Clause',
}
NINJA = {
    'version': '1.13.2',
    'url': 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip',
    'sha256': '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65',
    'source_url': 'https://github.com/ninja-build/ninja/archive/refs/tags/v1.13.2.tar.gz',
    'license': 'Apache-2.0',
}
# FetchContent sources: the release archives BozoEngine's CMake files pin (runtime/CMakeLists.txt: URL and URL_HASH),
# unpacked as deps/<name>-src for con_build's FETCHCONTENT_SOURCE_DIR_<NAME>. 'top': the archive's top folder.
DEPS = [
    {'name': 'sdl3', 'version': '3.4.20', 'top': 'SDL3-3.4.20',
     'url': 'https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz',
     'sha256': 'f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f',
     'cmake_file': 'BozoEngine/runtime/CMakeLists.txt', 'license': 'Zlib', 'license_files': ['LICENSE.txt']},
    {'name': 'imgui', 'version': 'v1.92.7-docking (b1bcb12a624af7509894c8e77dd47416997777fa)',
     'top': 'imgui-b1bcb12a624af7509894c8e77dd47416997777fa',
     'url': 'https://github.com/ocornut/imgui/archive/b1bcb12a624af7509894c8e77dd47416997777fa.tar.gz',
     'sha256': '123926eb22d4990dea06bec0739d92f7790c8ee505b3d903fe2de7e5940f2c27',
     'cmake_file': 'BozoEngine/runtime/CMakeLists.txt', 'license': 'MIT', 'license_files': ['LICENSE.txt']},
]

# What the build never reads in those sources (SDL3's tests and examples are only added with SDL_TESTS /
# SDL_EXAMPLES, which BozoEngine turns off; the IDE projects; ImGui is compiled from its top-level files and backends/).
DEP_PRUNE = {
    'sdl3': ['test', 'examples', 'docs', 'Xcode', 'VisualC', 'VisualC-GDK', 'android-project'],
    'imgui': ['examples', 'docs', 'misc/fonts'],
}


# ---- the toolchain ----
# What the kit leaves out of the llvm-mingw release (paths relative to its top folder). bin/ is a whitelist: the x86_64
# compiler launchers, Clang, LLD, the LLVM binutils and resource tools, CMake's and Ninja's, and the DLLs they load.
BIN_KEEP = re.compile(
    r'^bin/(?:x86_64-w64-mingw32-(?!widl)[^/]+\.exe|'
    r'(?:clang|clang\+\+|clang-\d+|clang-target-wrapper|clang-scan-deps(?:-real|-wrapper)?|cc|c\+\+|gcc|g\+\+|ld\.lld|'
    r'ar|ranlib|nm|strip|objcopy|windres|dlltool|addr2line|readelf|size|strings|'
    r'llvm-(?:ar|ranlib|nm|objcopy|strip|objdump|readobj|readelf|size|rc|windres|dlltool|lib|cvtres|cxxfilt|'
    r'addr2line|strings|symbolizer|wrapper))\.exe|'
    r'libLLVM-\d+\.dll|libclang-cpp\.dll|libc\+\+\.dll|libunwind\.dll|libwinpthread-1\.dll|'
    r'mingw32-common\.cfg|x86_64-[^/]+\.cfg)$')
# Umbrella import libraries for API sets nothing here links (-lonecore ...), and the import libraries of the older and
# the Store / debug C runtimes (msvcr80-120, msvcp60-140, *_app, *d): the UCRT build links ucrt (libmsvcrt.a and
# libucrt*.a stay).
CRT_DROP = re.compile(r'^x86_64-w64-mingw32/lib/lib(onecore|onecoreuap|windowsapp|mincore|nanosrv|wsmsvc|'
                      r'windowscoreheadless|api-ms-win-|ext-ms-win-|msvcr[0-9]+|msvcp[0-9]+|vcruntime140|concrt140|'
                      r'ucrtbased)[^/]*\.a$|^x86_64-w64-mingw32/lib/lib[^/]*_app\.a$')


def prune(rel):
    """True when the toolchain leaves rel (a path under llvm-mingw's top folder) out."""
    parts = rel.split('/')
    top = parts[0]
    if top == 'bin':
        return not BIN_KEEP.match(rel)
    if top == 'include':
        return rel.endswith('.idl')
    if top == 'lib':
        # clang's resource dir: the headers, and the one compiler-rt library a mingw x86_64 link needs
        return not (rel.startswith('lib/clang/') and (parts[3:4] == ['include'] or
                                                       re.match(r'lib/clang/[^/]+/lib/windows/libclang_rt\.builtins-x86_64\.a$', rel)))
    if top == 'x86_64-w64-mingw32':
        if parts[1] == 'bin':
            return True  # DLLs for running programs; the kit's own bin holds the ones the tools load
        return bool(CRT_DROP.match(rel))
    return rel != 'LICENSE.TXT'  # the other targets, share/, busybox/, python/, ...
class KitError(Exception):
    pass


def release_stamp():
    """<ROOT>/release.ini (scripts/make_release.py writes it in a release's source folder, which has no .git): the commits
    the kit's tools and manifest are made from."""
    out = {}
    path = os.path.join(ROOT, 'release.ini')
    if os.path.isfile(path):
        with open(path, encoding='utf-8') as f:
            for line in f:
                if '=' in line and not line.startswith('#'):
                    k, v = line.split('=', 1)
                    out[k.strip()] = v.strip()
    return out


def log(*a):
    print(*a, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def rmtree(path):
    """Removes a tree this script made (read-only files included); never follows a junction or symlink out."""
    if not os.path.lexists(path):
        return

    def onerror(func, p, _exc):
        os.chmod(p, stat.S_IWRITE)
        func(p)
    if os.path.islink(path) or (hasattr(os.path, 'isjunction') and os.path.isjunction(path)):
        os.unlink(path)
        return
    shutil.rmtree(path, onerror=onerror)


def dir_size(path):
    total = files = 0
    for dirpath, _dirs, names in os.walk(path):
        for n in names:
            total += os.path.getsize(os.path.join(dirpath, n))
            files += 1
    return total, files



def clean_env(extra_path=()):
    """A minimal environment: the system's tools plus extra_path first (nothing from the user's own compilers). Wine, for
    the Windows programs' smoke tests, keeps its prefix and a quiet log."""
    keep = ('HOME', 'USER', 'LANG', 'LC_ALL', 'TMPDIR', 'DISPLAY', 'WAYLAND_DISPLAY', 'XDG_RUNTIME_DIR', 'WINEPREFIX',
            'WINEARCH', 'WINEDLLOVERRIDES')
    env = {k: v for k, v in os.environ.items() if k in keep}
    env['PATH'] = os.pathsep.join(list(extra_path) + ['/usr/local/bin', '/usr/bin', '/bin'])
    env['WINEDEBUG'] = '-all'
    return env


def wine():
    return shutil.which('wine') or shutil.which('wine64')


def run(cmd, cwd=None, env=None, logfile=None):
    log('  $ ' + ' '.join(cmd))
    with open(logfile, 'a', encoding='utf-8', errors='replace') if logfile else open(os.devnull, 'w') as lf:
        p = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           universal_newlines=True, encoding='utf-8', errors='replace')
        if logfile:
            lf.write('$ %s\n%s\n' % (' '.join(cmd), p.stdout))
    if p.returncode != 0:
        sys.stderr.write(p.stdout[-6000:])
        raise KitError('%s failed (exit %d)' % (os.path.basename(cmd[0]), p.returncode))
    return p.stdout


def download(spec, downloads):
    os.makedirs(downloads, exist_ok=True)
    path = os.path.join(downloads, spec['url'].rsplit('/', 1)[1])
    if not (os.path.isfile(path) and sha256_file(path) == spec['sha256']):
        # A few tries, further apart each time: an upstream site sometimes drops or times out a CI runner's connection
        # (GitHub's release runs start with an empty download cache: a tag's run cannot read another tag's cache).
        # Then the spec's mirrors, if any; a file from any of them must have the pinned SHA-256.
        tmp = path + '.part'
        tries = [(spec['url'], wait) for wait in (0, 20, 60, 120)]
        tries += [(mirror, wait) for mirror in spec.get('mirrors', ()) for wait in (0, 20, 60)]
        error = None
        for url, wait in tries:
            if wait:
                log('  %s failed (%s): again in %d s' % (url, error, wait))
                time.sleep(wait)
            log('  downloading %s' % url)
            try:
                with urllib.request.urlopen(url, timeout=120) as r, open(tmp, 'wb') as f:
                    shutil.copyfileobj(r, f, 1 << 20)
            except (urllib.error.URLError, OSError) as e:
                error = e
                continue
            digest = sha256_file(tmp)
            if digest == spec['sha256']:
                break
            error = 'SHA-256 %s, expected %s' % (digest, spec['sha256'])
        else:
            raise KitError('%s: could not download (%s)' % (spec['url'], error))
        os.replace(tmp, path)
    digest = sha256_file(path)
    if digest != spec['sha256']:
        raise KitError('%s: SHA-256 %s, expected %s' % (path, digest, spec['sha256']))
    return path


# ---- steps ----

class Kit:
    def __init__(self, args):
        self.args = args
        self.out = os.path.abspath(args.out)
        self.downloads = os.path.abspath(args.downloads or os.path.join(os.path.dirname(self.out), 'downloads'))
        self.work = os.path.abspath(args.work or os.path.join(os.path.dirname(self.out), 'kit-work'))
        self.parts = os.path.join(self.out, '.parts')
        os.makedirs(self.parts, exist_ok=True)
        os.makedirs(self.work, exist_ok=True)
        self.toolchain = os.path.join(self.out, 'toolchain')
        self.bin = os.path.join(self.toolchain, 'bin')

    def part(self, name, data=None):
        p = os.path.join(self.parts, name + '.json')
        if data is None:
            with open(p) as f:
                return json.load(f)
        with open(p, 'w') as f:
            json.dump(data, f, indent=1)

    def licenses_dir(self, name):
        d = os.path.join(self.out, 'licenses', name)
        rmtree(d)
        os.makedirs(d)
        return d

    def run_windows(self, cmd, cwd=None):
        """A Windows program of the kit under wine; None (and a log line) when this PC has no wine."""
        w = wine()
        if not w:
            log('  no wine: not run: ' + os.path.basename(cmd[0]))
            return None
        env = clean_env()
        env['WINEPATH'] = 'Z:' + self.bin.replace('/', '\\')
        return run([w] + cmd, cwd=cwd, env=env)

    # -- toolchain

    def step_toolchain(self):
        rmtree(self.toolchain)
        dropped = 0
        z = download(LLVM_MINGW, self.downloads)
        with zipfile.ZipFile(z) as zf:
            for info in zf.infolist():
                rel = info.filename.split('/', 1)[1] if '/' in info.filename else ''
                if info.is_dir() or not rel:
                    continue
                if prune(rel):
                    dropped += info.file_size
                    continue
                self.extract_member(zf, info, rel)
        lic = self.licenses_dir(os.path.join('toolchain', 'llvm-mingw'))
        shutil.copy2(os.path.join(self.toolchain, 'LICENSE.TXT'), lic)
        mingw = os.path.join(self.toolchain, 'x86_64-w64-mingw32', 'share', 'mingw32')
        for n in os.listdir(mingw):
            shutil.copy2(os.path.join(mingw, n), os.path.join(lic, 'mingw-w64-' + n))
        # CMake: the program and its share/cmake-<ver> (modules, templates); without the GUI, ctest, cpack, docs, man
        # pages and the help files. Ninja: its one exe.
        cm = download(CMAKE, self.downloads)
        lic = self.licenses_dir(os.path.join('toolchain', 'cmake'))
        with zipfile.ZipFile(cm) as zf:
            for info in zf.infolist():
                rel = info.filename.split('/', 1)[1] if '/' in info.filename else ''
                if info.is_dir() or not rel:
                    continue
                if rel == 'doc/cmake/LICENSE.rst':
                    with zf.open(info) as s, open(os.path.join(lic, 'LICENSE.rst'), 'wb') as d:
                        shutil.copyfileobj(s, d)
                keep = rel == 'bin/cmake.exe' or (rel.startswith('share/cmake-') and '/Help/' not in rel)
                if keep:
                    self.extract_member(zf, info, rel)
                else:
                    dropped += info.file_size
        nz = download(NINJA, self.downloads)
        with zipfile.ZipFile(nz) as zf:
            self.extract_member(zf, zf.getinfo('ninja.exe'), 'bin/ninja.exe')
        lic = self.licenses_dir(os.path.join('toolchain', 'ninja'))
        with open(os.path.join(lic, 'NOTE.txt'), 'w') as f:
            f.write('Ninja %s is under the Apache License 2.0 (the full text is in ../llvm-mingw/LICENSE.TXT; '
                    '%s). The release holds ninja.exe only.\n' % (NINJA['version'], NINJA['source_url']))
        self.check_closure()
        size, nfiles = dir_size(self.toolchain)
        self.part('toolchain', {
            'llvm_mingw': LLVM_MINGW, 'cmake': CMAKE, 'ninja': NINJA, 'dropped_bytes': dropped, 'bytes': size,
            'files': nfiles,
            'pruned': ['the aarch64, armv7, i686 and arm64ec targets and the UWP variants (their sysroots and launchers)',
                       'share/, busybox/, python/', 'bin/ except the x86_64 launchers, clang, lld, the LLVM binutils and '
                       'resource tools and the DLLs they load (no lldb, clangd, clang-tidy, clang-format, widl, gendef, '
                       'llvm-pdbutil/cov/profdata, libomp, the address-sanitizer DLL, mingw32-make)',
                       '*.idl', 'compiler-rt except builtins-x86_64 (sanitizer, fuzzer, profile, orc and other-arch '
                       'libraries; the Linux runtimes)', "x86_64-w64-mingw32/bin (DLLs for running programs)",
                       'old, Store and debug C runtime import libraries (msvcr*, msvcp*, *_app, ucrtbased)',
                       'API-set umbrella import libraries (onecore, windowsapp, mincore, ...)',
                       'CMake: cmake-gui, ctest, cpack, cmcldeps, doc, man, share/cmake-*/Help']})
        log('  toolchain: %d files, %.1f MB (%.1f MB of the packages left out)' % (nfiles, size / 1e6, dropped / 1e6))
        self.smoke_test()

    def extract_member(self, zf, info, rel):
        dst = os.path.join(self.toolchain, *rel.split('/'))
        if '..' in rel.split('/'):
            raise KitError('unexpected entry %s' % info.filename)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with zf.open(info) as s, open(dst, 'wb') as d:
            shutil.copyfileobj(s, d, 1 << 20)

    def check_closure(self):
        """Every lib*.dll a kept program or DLL imports is in bin (what Windows would not find is a Windows system DLL's
        business, none of which starts with 'lib')."""
        have = {n.lower() for n in os.listdir(self.bin)}
        missing = set()
        for n in os.listdir(self.bin):
            if n.lower().endswith(('.exe', '.dll')):
                missing |= {m for m in pe_imports(os.path.join(self.bin, n))
                            if m.lower().startswith('lib') and m.lower() not in have}
        if missing:
            raise KitError('the toolchain\'s programs load DLLs it does not hold: %s' % ', '.join(sorted(missing)))

    def smoke_test(self):
        """The kit's own compiler (under wine), CMake and Ninja run; a C++ program compiled, linked static and run with
        them alone, and its imports checked: Windows system DLLs only, nothing of llvm-mingw's."""
        d = os.path.join(self.work, 'smoke')
        rmtree(d)
        os.makedirs(d)
        with open(os.path.join(d, 'hello.cpp'), 'w') as f:
            f.write('#include <cstdio>\n#include <string>\n#include <thread>\n#include <windows.h>\n'
                    'int main() { std::string s = "kit"; std::thread t([&] { s += " ok"; }); t.join();\n'
                    '  std::printf("%s %lu\\n", s.c_str(), GetCurrentProcessId() ? 1ul : 0ul); }\n')
        bin_ = self.bin
        out = self.run_windows([os.path.join(bin_, 'clang++.exe'), '-O2', '-static', 'hello.cpp', '-o', 'hello.exe'], cwd=d)
        if out is None:
            return
        extra = [m for m in pe_imports(os.path.join(d, 'hello.exe'))
                 if m.lower().startswith(('libc++', 'libunwind', 'libwinpthread', 'libgcc', 'libstdc++'))]
        if extra:
            raise KitError('the test program imports %s (not static)' % ', '.join(extra))
        out = self.run_windows([os.path.join(d, 'hello.exe')], cwd=d)
        if 'kit ok' not in out:
            raise KitError('the test program printed %r' % out)
        versions = [self.run_windows([os.path.join(bin_, t), '--version']).splitlines()[0]
                    for t in ('clang++.exe', 'cmake.exe', 'ninja.exe')]
        log('  smoke test: %s; %s' % (out.strip(), '; '.join(versions)))

    # -- python

    def step_python(self):
        z = download(PYTHON, self.downloads)
        dst = os.path.join(self.out, 'python')
        rmtree(dst)
        with zipfile.ZipFile(z) as zf:
            zf.extractall(dst)
        lic = self.licenses_dir('python')
        shutil.copy2(os.path.join(dst, 'LICENSE.txt'), lic)
        out = self.run_windows([os.path.join(dst, 'python.exe'), '-I', '-c', 'import sys, hashlib, lzma, zlib, json, '
                                'subprocess; print(sys.version.split()[0])'])
        self.part('python', dict(PYTHON, file=os.path.basename(z)))
        log('  python %s' % (out or 'not run').strip())

    # -- deps

    def step_deps(self):
        """The pinned archives (SHA-256 checked, the same BozoEngine's CMake files pin), unpacked as deps/<name>-src
        with what the build never reads left out; their licences in licenses/deps/<name>."""
        dst_root = os.path.join(self.out, 'deps')
        os.makedirs(dst_root, exist_ok=True)
        for old in os.listdir(dst_root):  # a kit of the fork's build (raylib, rlimgui, the recompilers' libraries)
            if old.endswith('-src') and old[:-4] not in [d['name'] for d in DEPS]:
                rmtree(os.path.join(dst_root, old))
        info = {}
        for dep in DEPS:
            name = dep['name']
            with open(os.path.join(ROOT, dep['cmake_file']), encoding='utf-8') as f:
                text = f.read()
            if dep['url'] not in text or ('SHA256=' + dep['sha256']) not in text:
                raise KitError('%s no longer pins %s (SHA-256 %s): update DEPS' % (dep['cmake_file'], dep['url'],
                                                                                  dep['sha256']))
            archive = download(dep, self.downloads)
            dst = os.path.join(dst_root, name + '-src')
            rmtree(dst)
            tmp = os.path.join(self.work, 'deps-' + name)
            rmtree(tmp)
            os.makedirs(tmp)
            with tarfile.open(archive) as tf:
                for m in tf.getmembers():
                    parts = m.name.split('/')
                    if m.name.startswith('/') or '..' in parts or not (m.isfile() or m.isdir()):
                        if m.issym() or m.islnk():
                            continue  # no links in a kit (none of these archives needs one)
                        raise KitError('%s: unexpected entry %s' % (archive, m.name))
                tf.extractall(tmp, **({'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}))
            top = os.path.join(tmp, dep['top'])
            if not os.path.isdir(top):
                raise KitError('%s has no %s/' % (archive, dep['top']))
            shutil.move(top, dst)
            rmtree(tmp)
            for rel in DEP_PRUNE.get(name, []):
                p = os.path.join(dst, *rel.split('/'))
                if os.path.isdir(p):
                    rmtree(p)
                elif os.path.isfile(p):
                    os.remove(p)
            lic = self.licenses_dir(os.path.join('deps', name))
            for n in dep['license_files']:
                shutil.copy2(os.path.join(dst, n), lic)
            size, nfiles = dir_size(dst)
            info[name] = {'version': dep['version'], 'url': dep['url'], 'sha256': dep['sha256'],
                          'pinned_by': dep['cmake_file'], 'license': dep['license'],
                          'left_out': DEP_PRUNE.get(name, []), 'bytes': size, 'files': nfiles}
            log('  %s %s (%.1f MB)' % (name, dep['version'], size / 1e6))
        self.part('deps', info)


    # -- ffmpeg

    def step_ffmpeg(self):
        """FFmpeg cross-compiled here: its own configure and make with the Linux-hosted llvm-mingw (the same release as
        the kit's compiler), installed into a staging folder and moved into the kit as ffmpeg/{include,lib}."""
        tarball = download(FFMPEG, self.downloads)
        host = download(LLVM_MINGW_LINUX, self.downloads)
        host_root = os.path.join(self.work, 'llvm-mingw-host')
        if not os.path.isfile(os.path.join(host_root, '.done')):
            rmtree(host_root)
            os.makedirs(host_root)
            with tarfile.open(host) as tf:
                tf.extractall(host_root, **({'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}))
            open(os.path.join(host_root, '.done'), 'w').close()
        top = [n for n in os.listdir(host_root) if n.startswith('llvm-mingw-')][0]
        env = clean_env([os.path.join(host_root, top, 'bin')])
        src_root = os.path.join(self.work, 'ffmpeg')
        rmtree(src_root)
        os.makedirs(src_root)
        with tarfile.open(tarball) as tf:
            tf.extractall(src_root, **({'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}))
        src = os.path.join(src_root, 'ffmpeg-' + FFMPEG['version'])
        logf = os.path.join(self.work, 'ffmpeg.log')
        if os.path.exists(logf):
            os.remove(logf)
        flags = FFMPEG_CONFIGURE
        out = run(['sh', './configure'] + flags, cwd=src, env=env, logfile=logf)
        license_line = re.search(r'^License: (.*)$', out, re.M)
        if not license_line or 'LGPL' not in license_line.group(1):
            raise KitError('FFmpeg configure reports %r' % (license_line.group(0) if license_line else out[-300:]))
        with open(os.path.join(src, 'ffbuild', 'config.mak'), encoding='utf-8') as f:
            config_mak = f.read()
        for bad in ('CONFIG_GPL=yes', 'CONFIG_NONFREE=yes', 'CONFIG_VERSION3=yes'):
            if re.search('^' + bad + '$', config_mak, re.M):
                raise KitError('FFmpeg configured with ' + bad)
        stage = os.path.join(src_root, 'stage')
        run(['make', '-j%d' % self.args.jobs, 'install', 'DESTDIR=' + stage], cwd=src, env=env, logfile=logf)
        dst = os.path.join(self.out, 'ffmpeg')
        rmtree(dst)
        shutil.move(os.path.join(stage, 'kit', 'ffmpeg'), dst)
        rmtree(os.path.join(dst, 'share'))  # FFmpeg's examples
        version, objects = {}, {}
        for lib in FFMPEG_LIBS:
            pc = os.path.join(dst, 'lib', 'pkgconfig', 'lib%s.pc' % lib)
            with open(pc, encoding='utf-8') as f:
                text = f.read()
            # the install prefix the build used becomes the .pc file's own folder, so the kit moves
            for key, value in (('prefix', '${pcfiledir}/../..'), ('libdir', '${prefix}/lib'),
                               ('includedir', '${prefix}/include')):
                text = re.sub(r'^%s=.*$' % key, '%s=%s' % (key, value), text, count=1, flags=re.M)
            with open(pc, 'w', newline='\n') as f:
                f.write(text)
            version[lib] = re.search(r'^Version: (\S+)', text, re.M).group(1)
            objects[lib] = len(run(['llvm-ar', 't', os.path.join(dst, 'lib', 'lib%s.a' % lib)], env=env).split())
        lic = self.licenses_dir('ffmpeg')
        for n in ('COPYING.LGPLv2.1', 'LICENSE.md', 'CREDITS'):
            shutil.copy2(os.path.join(src, n), lic)
        os.makedirs(os.path.join(self.out, 'sources'), exist_ok=True)
        shutil.copy2(tarball, os.path.join(self.out, 'sources'))
        size, nfiles = dir_size(dst)
        self.part('ffmpeg', dict(FFMPEG, configure=flags, configure_license=license_line.group(1), libraries=version,
                                 bytes=size, files=nfiles, objects=objects, built_with=LLVM_MINGW_TAG + ' (Linux-hosted)'))
        log('  ffmpeg %s: %s, %.1f MB' % (FFMPEG['version'], ', '.join('%s %d objects' % (lib, objects[lib])
                                                                     for lib in FFMPEG_LIBS), size / 1e6))

    # -- manifest

    def step_manifest(self):
        parts = {n: self.part(n) for n in ('toolchain', 'python', 'deps', 'ffmpeg')}
        sizes = {}
        for d in ('toolchain', 'ffmpeg', 'deps', 'python', 'sources', 'licenses'):
            sizes[d] = dir_size(os.path.join(self.out, d))[0]
        manifest = {
            'kit': 'ChampionsOfNorrath_Recomp build kit', 'kit_version': KIT_VERSION, 'engine': 'BozoEngine',
            'made': time.strftime('%Y-%m-%d %H:%M:%S'), 'made_from': self.source_commit(),
            'layout': {
                'toolchain': 'llvm-mingw (Clang, LLD, libc++, mingw-w64 UCRT; x86_64 only), CMake, Ninja',
                'ffmpeg': 'static FFmpeg for the movies (SFD: MPEG program stream, MPEG-1/2 video, ADX sound): '
                          'avformat, avcodec, swresample, swscale, avutil',
                'deps': '<name>-src FetchContent sources: sdl3 (SDL 3.4.20), imgui (Dear ImGui b1bcb12a)',
                'python': 'Windows embeddable Python',
                'sources': 'FFmpeg source tarball',
                'licenses': 'license files per component'},
            'toolchain': parts['toolchain'], 'ffmpeg': parts['ffmpeg'], 'python': parts['python'],
            'deps': parts['deps'], 'bytes': sizes, 'total_bytes': sum(sizes.values()),
            'licenses': {
                'llvm-mingw': 'Apache-2.0 WITH LLVM-exception (Clang, LLD, LLVM, libc++, libunwind, compiler-rt: the '
                              'exception covers what the compiler links into a program, which needs no notice); the '
                              'mingw-w64 runtime and headers: ZPL-2.1 / public domain / MIT-style (see licenses)',
                'cmake': 'BSD-3-Clause', 'ninja': 'Apache-2.0',
                'ffmpeg': 'LGPL-2.1-or-later, configured without --enable-gpl / --enable-version3 / '
                          '--enable-nonfree; its source in sources/',
                'python': 'PSF-2.0',
                'deps': {d['name']: d['license'] for d in DEPS},
                'gpl_source_note': 'The kit holds no GPL program (llvm-mingw, CMake and Ninja are permissive; the GPL '
                                   'parts of the llvm-mingw release, busybox and mingw32-make, are left out). The '
                                   'corresponding sources of what it redistributes: llvm-mingw %s, CMake %s, Ninja %s '
                                   '(toolchain.*.source_url), FFmpeg (sources/)' %
                                   (LLVM_MINGW_TAG, CMAKE['version'], NINJA['version'])},
        }
        with open(os.path.join(self.out, 'kit_manifest.json'), 'w') as f:
            json.dump(manifest, f, indent=1)
        log('  kit: %.1f MB (%s)' % (sum(sizes.values()) / 1e6,
                                     ', '.join('%s %.1f' % (k, v / 1e6) for k, v in sizes.items())))

    @staticmethod
    def git():
        g = shutil.which('git')
        if not g:
            raise KitError('git is needed to read the commit the kit is made from')
        return g

    def source_commit(self):
        if release_stamp().get('commit'):
            return release_stamp()['commit']
        try:
            return run([self.git(), '-C', ROOT, 'rev-parse', 'HEAD']).strip()
        except KitError:
            return None

    def make_zip(self, path):
        t = time.time()
        tmp = path + '.part'
        top = os.path.basename(self.out)
        with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
            for dirpath, dirs, names in os.walk(self.out):
                dirs[:] = sorted(d for d in dirs if d != '.parts')
                for n in sorted(names):
                    p = os.path.join(dirpath, n)
                    zf.write(p, os.path.join(top, os.path.relpath(p, self.out)))
        os.replace(tmp, path)
        log('  %s: %.1f MB (%.0f s)' % (path, os.path.getsize(path) / 1e6, time.time() - t))


FFMPEG_LIBS = ['avformat', 'avcodec', 'swresample', 'swscale', 'avutil']  # link order
# Cross-compiled with llvm-mingw's x86_64-w64-mingw32-* tools (on PATH): Clang as the compiler, llvm-ar and friends.
FFMPEG_CONFIGURE = [
    '--prefix=/kit/ffmpeg', '--arch=x86_64', '--target-os=mingw32', '--cross-prefix=x86_64-w64-mingw32-',
    '--cc=x86_64-w64-mingw32-clang', '--cxx=x86_64-w64-mingw32-clang++',
    '--pkg-config=false',
    '--enable-static', '--disable-shared', '--disable-programs', '--disable-doc', '--disable-debug',
    '--disable-everything', '--disable-autodetect', '--disable-network',
    '--disable-avdevice', '--disable-avfilter',
    '--enable-avcodec', '--enable-avutil', '--enable-avformat', '--enable-swresample', '--enable-swscale',
    '--enable-decoder=mpeg1video', '--enable-decoder=mpeg2video', '--enable-decoder=adpcm_adx',
    '--enable-parser=mpegvideo', '--enable-parser=adx', '--enable-parser=ac3',
    '--enable-demuxer=mpegps', '--enable-demuxer=mpegvideo', '--enable-demuxer=adx', '--enable-demuxer=ac3',
    '--enable-w32threads', '--disable-x86asm',
]


STEPS = ['toolchain', 'python', 'deps', 'ffmpeg', 'manifest']


def main():
    ap = argparse.ArgumentParser(description='Assembles the ChampionsOfNorrath_Recomp build kit (see the docstring).')
    ap.add_argument('--out', required=True, help='the kit folder to write (outside the repository, or under build/)')
    ap.add_argument('--downloads', help='where the downloads are kept (default: next to --out)')
    ap.add_argument('--work', help='scratch folder for the FFmpeg build and the archives (default: next to --out)')
    ap.add_argument('--only', choices=STEPS, action='append', help='run only these steps')
    ap.add_argument('--zip', help='also write the kit as this .zip')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    out = os.path.normcase(os.path.abspath(args.out))
    if out.startswith(os.path.normcase(ROOT) + os.sep) and \
            not out.startswith(os.path.normcase(os.path.join(ROOT, 'build')) + os.sep):
        sys.exit('--out inside the repository must be under build/ (the kit is never committed)')
    kit = Kit(args)
    t0 = time.time()
    try:
        for step in STEPS:
            if args.only and step not in args.only:
                continue
            log('[%s]' % step)
            t = time.time()
            getattr(kit, 'step_' + step)()
            log('  %.1f s' % (time.time() - t))
        if args.zip:
            log('[zip]')
            kit.make_zip(os.path.abspath(args.zip))
    except KitError as e:
        sys.exit('make_build_kit: %s' % e)
    log('done in %.1f s' % (time.time() - t0))


if __name__ == '__main__':
    main()
