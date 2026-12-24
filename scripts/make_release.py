#!/usr/bin/env python3
"""make_release: the player's download, from a commit of this repository: ChampionsOfNorrath_Recomp-<version>.zip (the game
built on BozoEngine; its folder ChampionsOfNorrath_Recomp) with the launcher, the code and the build kit, its SHA-256, the
licences and the corresponding sources of what the kit redistributes.

  python3 scripts/make_release.py --version 0.1.0 --kit ~/con_kit/kit --out ~/con_release [--with-sources]
  python3 scripts/make_release.py --out ~/con_release --publish --dry-run       (the version from the commit's tag)

Made on Linux, Windows release included (the supported host): the launcher is cross-built there with llvm-mingw's
Linux-hosted Clang (the kit's release, pinned in make_build_kit.py), and nothing in it runs on Windows. Needs git, cmake,
ninja, make and sh (and gh for --publish).

What it does, from <commit> (default HEAD; only committed files count, the working tree is never read):
  export     git archive of the commit -> source\\ (no .git, no build/, nothing generated), and the BozoEngine
             release its cmake/bozo_engine.json pins -> source\\BozoEngine (cmake/bozo_engine_fetch.cmake: the
             release's archive, SHA-256 checked); source\\release.ini stamps the version, the commit and the
             engine's. The tree is audited: no ELF, IRX, disc image, pack, generated code or disc file name may be in it.
  kit        the build kit (--kit <dir>: an existing one, hard-linked into the release; else assembled by
             scripts/make_build_kit.py, which needs the network): CoN's kit (llvm-mingw's Clang, CMake and Ninja, SDL3 and
             ImGui sources, no prebuilt recompilers, FFmpeg with what the movies need). The pins of the toolchain,
             FFmpeg, Python and the library archives are checked against the exported make_build_kit.py. The staged copy
             is trimmed to the files a verified Windows player build reads (scripts/release_trim.py): the unused
             toolchain, CMake, header and library files stay in the full kit on the build machine.
  prebuilt   kit\\deps\\prebuilt: SDL3, and for Windows Dear ImGui, BozoEngine and its recompiler, compiled here so a
             player's PC does not have to (scripts/prebuild.py; nothing of the game)
  launcher   launcher/ configured and cross-built for Windows (CMAKE_SYSTEM_NAME=Windows) with llvm-mingw's Linux-hosted
             Clang, offline (the kit's SDL3 and ImGui, BozoEngine's PNG writer; the Exo 2 font from --font-dir or
             downloaded and SHA-256 checked), with LAUNCHER_VERSION / LAUNCHER_COMMIT: the footer, the update check,
             the exe's version information. Its imports are checked: nothing of llvm-mingw's.
  trim       after the launcher is built: the staged source/ and (Windows) kit/ are trimmed to what the player's
             build reads (scripts/release_trim.py); the tests, docs, tools, the launcher's sources and the other
             platforms' library sources are not shipped.
  licences   LICENSES\\: each component's licence files (ChampionsOfNorrath_Recomp's own code: MIT, the repository's LICENSE;
             BozoEngine: MIT; the kit's components, the libraries and the launcher's font) and SOURCES.txt: where the
             source of llvm-mingw, CMake, Ninja and FFmpeg is, the libraries' repositories and commits.
  changelog  CHANGELOG.md's section for the version (## [x.y.z], Keep a Changelog), from the commit: the release
             refuses to be made without one (an empty one, or only "Unreleased", too) unless
             --allow-missing-changelog (test builds). CHANGELOG.md is shipped at the zip's top (the launcher's
             "What's new" reads it) and the section is the release notes' "What's new". recomplauncher.json (the
             commit's) is shipped at the top too, where RecompLauncher reads it.
  zip        ChampionsOfNorrath_Recomp-<version>.zip (deflate, entries sorted, every timestamp the commit's), <zip>.sha256,
             RELEASE_NOTES.md (the changelog section, the hashes, the source offer: the GitHub release's body). The
             zip's names are audited again.

  python scripts/make_release.py --check-changelog --version 0.1.0     the section, printed (exit 1 when missing)
  python scripts/make_release.py --verify-zip <out>/ChampionsOfNorrath_Recomp-0.1.0.zip    names and contents audited once more
  sources    --with-sources: the source tarballs of llvm-mingw, CMake and Ninja (their GitHub releases only, cached in
             --downloads, SHA-256 recorded) and FFmpeg's tarball in ChampionsOfNorrath_Recomp-<version>-sources.zip (stored: they are
             compressed already), to attach to the same release: the LGPL corresponding source of FFmpeg shipped
             alongside, and the toolchain's, though its licences do not ask for it.
  publish    --publish: a DRAFT GitHub release (gh release create --draft) with the zips, their .sha256 and the notes;
             --dry-run prints the command only. Nothing is ever pushed; the owner reviews and publishes the draft.

Standard library only (Python 3.8+; the kit's embeddable Python runs it too). Needs git; gh only for --publish.
"""
import argparse
import gzip
import hashlib
import importlib.util
import json
import os
import prebuild
import re
import release_trim
import shutil
import stat
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
REPO = 'ai-recomps/ChampionsOfNorrath_Recomp'
ENGINE_REPO = 'TheBozos/BozoEngine'
ENGINE_DIR = 'BozoEngine'  # the release cmake/bozo_engine.json pins
NAME = 'ChampionsOfNorrath_Recomp'
# The zips are <NAME>-<version>(.zip, -sources.zip), the folder in them TOP.
TOP = NAME
# The Linux release: <NAME>-<version>-linux.tar.gz, the same top folder, the launcher built for Linux.
LINUX_SUFFIX = '-linux.tar.gz'
# RecompLauncher's manifest (recomplauncher.com/sdk): at the repo's top, shipped at the archive's top.
RECOMPLAUNCHER_JSON = 'recomplauncher.json'
RECOMPLAUNCHER_DONE = b'"{install}/game/built_from.ini"'
LINUX_LAUNCHER = 'con-launcher'
LINUX_EDITOR = 'con-editor'  # mods.ini's editor, a program of its own
LINUX_PROGRAMS = (LINUX_LAUNCHER, LINUX_EDITOR)
VERSION_RE = re.compile(r'^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?$')
SOURCES_FROM = 'https://github.com/'  # the toolchain's source tarballs (make_build_kit.py's source_url)
# The launcher's font (launcher/CMakeLists.txt pins the same commit and hash).
EXO2_COMMIT = '1796e34455b893092713d206e7f23e3e07699f00'
EXO2_SHA256 = '205a448676a2586f9c57c25f3d5c58ca8db7e6cf5edf7506783a010c6fe2bfb5'
CINZEL_SHA256 = 'f4d83d34d1f6c741193e4acf4b3dff9531e5a67b6aa65228d00a7db72a4e0f34'  # the headings, same commit


def release_manifest(manifest, version):
    """The shipped recomplauncher.json: prepare's done names game/built_<version>.ini (the build writes it beside
    built_from.ini), so after an update RecompLauncher finds it missing and builds the game again. The repository's
    manifest keeps built_from.ini (a checkout's builds are not versioned)."""
    if manifest.count(RECOMPLAUNCHER_DONE) != 1:
        raise ReleaseError('recomplauncher.json: prepare.done must be ["{install}/game/built_from.ini"]')
    return manifest.replace(RECOMPLAUNCHER_DONE, b'"{install}/game/built_%s.ini"' % version.encode())


# Nothing derived from the game may be in a release: file names and contents that would be.
GAME_EXTENSIONS = ('.elf', '.irx', '.iso', '.bin', '.cue', '.img', '.mdf', '.nrg', '.chd', '.pack', '.pss', '.vag',
                   '.tex', '.gob', '.vat', '.afs', '.olk',
                   '.str', '.vb', '.dat', '.cnf', '.mc2', '.ps2')
DISC_NAME_RE = re.compile(r'(^|/)(SCUS|SLUS|SCES|SLES|SCKA)[_-][0-9]{3}\.?[0-9]{2}(\.[0-9]+)?$', re.I)
# The folders the build makes (generated code, the disc's files, the game): never in the code or at the top. The
# kit's third-party sources have folders of their own called "generated" (rabbitizer's tables): kit\ is not checked.
GAME_DIR_RE = re.compile(r'(^|/)(generated|generated_[a-z]+|game_us|game_eu|game|disc|build)/', re.I)


def game_name(rel):
    """True when a release path is named like the game's files or the build's output folders."""
    return bool(DISC_NAME_RE.search(rel) or (not rel.startswith('kit/') and GAME_DIR_RE.search(rel)))


class ReleaseError(Exception):
    pass


def log(*a):
    print(*a, flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def find_git():
    c = shutil.which('git')
    if not c:
        raise ReleaseError('git is needed')
    return c


def git(*args, cwd=ROOT, binary=False):
    p = subprocess.run([find_git(), '-C', cwd] + list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise ReleaseError('git %s: %s' % (' '.join(args), p.stderr.decode('utf-8', 'replace').strip()))
    return p.stdout if binary else p.stdout.decode('utf-8').strip()


def rmtree(path):
    """Removes a tree this script made; a junction or symlink is unlinked, never followed."""
    if not os.path.lexists(path):
        return
    if os.path.islink(path) or (hasattr(os.path, 'isjunction') and os.path.isjunction(path)):
        os.unlink(path)
        return

    def onerror(func, p, _exc):
        os.chmod(p, stat.S_IWRITE)
        func(p)
    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=onerror)
    else:
        shutil.rmtree(path, onerror=onerror)


def dir_size(path):
    total = 0
    for dirpath, _dirs, names in os.walk(path):
        for n in names:
            total += os.path.getsize(os.path.join(dirpath, n))
    return total


def clean_env(extra_path=()):
    """Only the system's folders, plus extra_path first (as make_build_kit): nothing from the user's own compilers.
    (check_toolchain.py runs this under Windows, or wine, too.)"""
    if os.name != 'nt':
        keep = ('HOME', 'USER', 'LANG', 'LC_ALL', 'TMPDIR')
        env = {k: v for k, v in os.environ.items() if k in keep}
        env['PATH'] = os.pathsep.join(list(extra_path) + ['/usr/local/bin', '/usr/bin', '/bin'])
        return env
    sysroot = os.environ.get('SystemRoot', r'C:\Windows')
    keep = ('SystemRoot', 'SystemDrive', 'windir', 'TEMP', 'TMP', 'USERPROFILE', 'APPDATA', 'LOCALAPPDATA',
            'NUMBER_OF_PROCESSORS', 'PROCESSOR_ARCHITECTURE', 'PROCESSOR_IDENTIFIER', 'ComSpec', 'PATHEXT',
            'HOMEDRIVE', 'HOMEPATH', 'USERNAME', 'ProgramData', 'OS')
    env = {k: v for k, v in os.environ.items() if k in keep}
    env['PATH'] = os.pathsep.join(list(extra_path) + [os.path.join(sysroot, 'System32'), sysroot,
                                                      os.path.join(sysroot, 'System32', 'Wbem')])
    return env


def run(cmd, cwd=None, env=None, logfile=None):
    log('  $ ' + subprocess.list2cmdline(cmd))
    p = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       universal_newlines=True, encoding='utf-8', errors='replace')
    if logfile:
        with open(logfile, 'a', encoding='utf-8') as f:
            f.write('$ %s\n%s\n' % (subprocess.list2cmdline(cmd), p.stdout))
    if p.returncode != 0:
        sys.stderr.write(p.stdout[-6000:])
        raise ReleaseError('%s failed (exit %d)' % (os.path.basename(cmd[0]), p.returncode))
    return p.stdout


def link_tree(src, dst, skip=(), copy=()):
    """dst as a copy of src made of hard links (a copy where linking fails: another drive), but the relative paths in
    `copy` (files something will rewrite in place) copied, and the top-level names in `skip` left out."""
    for dirpath, dirs, names in os.walk(src):
        rel_dir = os.path.relpath(dirpath, src)
        if rel_dir == '.':
            dirs[:] = [d for d in dirs if d not in skip]
            names = [n for n in names if n not in skip]
        os.makedirs(os.path.join(dst, rel_dir), exist_ok=True)
        for n in names:
            s = os.path.join(dirpath, n)
            d = os.path.join(dst, rel_dir, n)
            rel = os.path.normpath(os.path.join(rel_dir, n)).replace('\\', '/')
            if rel in copy:
                shutil.copy2(s, d)
                continue
            try:
                os.link(s, d)
            except OSError:
                shutil.copy2(s, d)


def extract_tar_stream(cmd, dst, cwd):
    """A `git archive` (tar on stdout) unpacked into dst; links and absolute or parent paths refused."""
    p = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        with tarfile.open(fileobj=p.stdout, mode='r|') as tf:
            for m in tf:
                name = m.name
                if name.startswith('/') or '..' in name.split('/') or m.issym() or m.islnk():
                    raise ReleaseError('unexpected entry in the archive: %s' % name)
                target = os.path.join(dst, *name.split('/'))
                if m.isdir():
                    os.makedirs(target, exist_ok=True)
                elif m.isfile():
                    os.makedirs(os.path.dirname(target), exist_ok=True)
                    with tf.extractfile(m) as src, open(target, 'wb') as out:
                        shutil.copyfileobj(src, out)
                    if m.mode & 0o111:
                        os.chmod(target, 0o755)
                    os.utime(target, (m.mtime, m.mtime))
    except BaseException:
        p.kill()
        p.communicate()
        raise
    # Tar readers stop at the end marker before all record padding has necessarily left stdout. Drain stdout and
    # stderr together: waiting on stderr alone can deadlock git archive on Windows' small pipe buffer.
    _padding, err = p.communicate()
    err = err.decode('utf-8', 'replace')
    if p.returncode != 0:
        raise ReleaseError('%s: %s' % (' '.join(cmd[1:4]), err.strip()))


def audit_tree(folder, allow_pe=False, rel_prefix=''):
    """The problems that would put something of the game in the release: names (disc files, generated folders, the
    game's file types) and contents (ELF, a PS2 IRX, an ISO9660 volume, a pack's magic). Returns a list of strings."""
    problems = []
    for dirpath, _dirs, names in os.walk(folder):
        for n in names:
            p = os.path.join(dirpath, n)
            rel = os.path.relpath(p, folder).replace('\\', '/')
            low = n.lower()
            if low.endswith(GAME_EXTENSIONS) and not allowed_extension(rel):
                problems.append('%s: a file type of the game' % rel)
            if game_name(rel_prefix + rel):
                problems.append('%s: a disc file name or a generated / game folder' % rel)
            with open(p, 'rb') as f:
                head = f.read(4)
                if head == b'\x7fELF':
                    problems.append('%s: an ELF file' % rel)
                if not allow_pe and head[:2] == b'MZ':
                    problems.append('%s: an executable' % rel)
                if os.path.getsize(p) > 0x8006:
                    f.seek(0x8001)
                    if f.read(5) == b'CD001':
                        problems.append('%s: an ISO9660 volume' % rel)
    return problems


def allowed_extension(rel):
    """Files of the toolchain or the libraries that share an extension with the game's (none so far but these)."""
    return rel.startswith(('kit/toolchain/', 'kit/deps/', 'kit/python/', 'kit/ffmpeg/', 'kit/sources/')) and \
        not rel.lower().endswith(('.elf', '.irx', '.iso', '.pack', '.pss', '.vag', '.cue'))


def parse_ini(path):
    out = {}
    if os.path.isfile(path):
        with open(path, encoding='utf-8') as f:
            for line in f:
                if '=' in line and not line.lstrip().startswith('#'):
                    k, v = line.split('=', 1)
                    out[k.strip()] = v.strip()
    return out


def pe_imports_of(path, tools_dir):
    sys.path.insert(0, tools_dir)
    try:
        from con_build import pe_imports
    finally:
        sys.path.pop(0)
    return pe_imports(path)


def download(url, dest, expect_sha256=None, allowed_prefix=None):
    if allowed_prefix and not url.startswith(allowed_prefix):
        raise ReleaseError('refusing to download %s (only %s)' % (url, allowed_prefix))
    if os.path.isfile(dest) and (not expect_sha256 or sha256_file(dest) == expect_sha256):
        return dest
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    log('  downloading %s' % url)
    tmp = dest + '.part'
    req = urllib.request.Request(url, headers={'User-Agent': 'ChampionsOfNorrath_Recomp-make_release'})
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, 'wb') as f:
        shutil.copyfileobj(r, f, 1 << 20)
    if expect_sha256 and sha256_file(tmp) != expect_sha256:
        os.remove(tmp)
        raise ReleaseError('%s: SHA-256 differs from the pinned one' % url)
    os.replace(tmp, dest)
    return dest


def zip_dir(folder, zip_path, top, date_time, compress=True):
    """A reproducible zip: entries sorted, every timestamp date_time, fixed permissions; directories as entries."""
    tmp = zip_path + '.part'
    method = zipfile.ZIP_DEFLATED if compress else zipfile.ZIP_STORED
    entries = []
    for dirpath, dirs, names in os.walk(folder):
        dirs.sort()
        rel_dir = os.path.relpath(dirpath, folder).replace('\\', '/')
        rel_dir = '' if rel_dir == '.' else rel_dir + '/'
        entries.append((top + '/' + rel_dir, None))
        for n in sorted(names):
            entries.append((top + '/' + rel_dir + n, os.path.join(dirpath, n)))
    entries.sort(key=lambda e: e[0])
    with zipfile.ZipFile(tmp, 'w', method, compresslevel=9 if compress else None) as zf:
        for name, path in entries:
            info = zipfile.ZipInfo(name, date_time)
            info.create_system = 0  # MS-DOS: no Unix permissions to differ between machines
            if path is None:
                info.external_attr = 0x10  # directory
                zf.writestr(info, b'')
                continue
            info.compress_type = method
            if compress:  # a hand-made ZipInfo has no level: the ZipFile's is not applied to it
                info.compress_level = 9
                info._compresslevel = 9
            info.external_attr = 0x20  # archive bit
            with open(path, 'rb') as src, zf.open(info, 'w', force_zip64=True) as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
    os.replace(tmp, zip_path)


def write_sha256(path):
    digest = sha256_file(path)
    with open(path + '.sha256', 'w', newline='\n') as f:
        f.write('%s *%s\n' % (digest, os.path.basename(path)))
    return digest


def sha256_matches(path):
    """True when <path>.sha256 holds path's SHA-256."""
    with open(path + '.sha256') as f:
        return f.read().split()[0].lower() == sha256_file(path)


def write_text(path, text, crlf=False, bom=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8-sig' if bom else 'utf-8', newline='\r\n' if crlf else '\n') as f:
        f.write(text)


# ---- the release ----

class Release:
    def __init__(self, args):
        self.args = args
        self.out = os.path.abspath(args.out)
        root_n = os.path.normcase(ROOT) + os.sep
        if (os.path.normcase(self.out) + os.sep).startswith(root_n) and \
                not os.path.normcase(self.out).startswith(os.path.normcase(os.path.join(ROOT, 'build')) + os.sep):
            raise ReleaseError('--out inside the repository must be under build/ (a release is never committed)')
        self.commit = git('rev-parse', '--verify', (args.commit or 'HEAD') + '^{commit}')
        self.version = args.version or self.tag_version()
        if not VERSION_RE.match(self.version):
            raise ReleaseError('version %r: expected MAJOR.MINOR.PATCH[-prerelease]' % self.version)
        self.name = '%s-%s' % (NAME, self.version)
        self.downloads = os.path.abspath(args.downloads or os.path.join(self.out, 'downloads'))
        self.work = os.path.join(self.out, 'work', self.version)
        self.stage = os.path.join(self.out, self.name)
        self.source = os.path.join(self.stage, 'source')
        self.kit = os.path.join(self.stage, 'kit')
        self.zip = os.path.join(self.out, self.name + '.zip')
        self.sources_zip = os.path.join(self.out, self.name + '-sources.zip')
        self.commit_date = int(git('show', '-s', '--format=%ct', self.commit))
        self.engine_version = None
        self.manifest = None
        self.source_tarballs = []  # (name, version, licence, url, file, sha256)

    def tag_version(self):
        try:
            tag = git('describe', '--tags', '--exact-match', self.commit)
        except ReleaseError:
            raise ReleaseError('the commit has no tag: pass --version')
        return tag[1:] if tag[:1] in 'vV' else tag

    def zip_time(self):
        t = time.gmtime(max(self.commit_date, 315532800 + 86400))  # a zip cannot hold dates before 1980
        return t[:6]

    # -- export

    def step_export(self):
        rmtree(self.stage)
        os.makedirs(self.source)
        extract_tar_stream([find_git(), 'archive', '--format=tar', self.commit], self.source, ROOT)
        with open(os.path.join(self.source, 'cmake', 'bozo_engine.json'), encoding='utf-8') as f:
            self.engine_version = json.load(f)['version']
        cmake = shutil.which('cmake')
        if not cmake:
            raise ReleaseError('no cmake on PATH: it fetches the BozoEngine release (cmake/bozo_engine_fetch.cmake)')
        os.makedirs(self.downloads, exist_ok=True)
        run([cmake, '-DBOZO_ENGINE_DOWNLOADS=' + self.downloads, '-P',
             os.path.join(self.source, 'cmake', 'bozo_engine_fetch.cmake')])
        # The list of the source's files: con_build removes the ones a newer release unzipped over this one no longer
        # has (CMake globs runtime/*.cpp: a deleted file left behind would still be compiled).
        files = sorted(os.path.relpath(os.path.join(d, n), self.source).replace('\\', '/')
                       for d, _s, names in os.walk(self.source) for n in names)
        files += ['release.ini', 'release_files.txt']
        write_text(os.path.join(self.source, 'release_files.txt'), '\n'.join(sorted(set(files))) + '\n')
        write_text(os.path.join(self.source, 'release.ini'),
                   '# The ChampionsOfNorrath_Recomp release this folder is (scripts/make_release.py writes this file).\n'
                   'version = %s\ncommit = %s\nengine = BozoEngine\nengine_version = %s\ndate = %s\n'
                   % (self.version, self.commit, self.engine_version,
                      time.strftime('%Y-%m-%d', time.gmtime(self.commit_date))))
        problems = audit_tree(self.source, rel_prefix='source/')
        if problems:
            raise ReleaseError('the source export holds what looks like game data:\n  ' + '\n  '.join(problems[:20]))
        n = sum(len(f) for _d, _s, f in os.walk(self.source))
        log('  source: %s + BozoEngine %s, %d files, %.1f MB, audited' % (self.commit[:12], self.engine_version, n,
                                                                         dir_size(self.source) / 1e6))

    # -- the kit

    def kit_tool(self):
        return [sys.executable, '-I', os.path.join(self.source, 'scripts', 'make_build_kit.py')]

    def step_kit(self):
        rmtree(self.kit)
        if self.args.kit:
            src = os.path.abspath(self.args.kit)
            if not os.path.isfile(os.path.join(src, 'kit_manifest.json')):
                raise ReleaseError('%s has no kit_manifest.json (--kit)' % src)
            # Hard links: 460 MB not copied. What make_build_kit rewrites in place is copied, so the original kit
            # never changes; its tools/ folder is replaced as a whole when rebuilt (links only removed).
            parts = [os.path.join('.parts', n).replace('\\', '/') for n in os.listdir(os.path.join(src, '.parts'))] \
                if os.path.isdir(os.path.join(src, '.parts')) else []
            link_tree(src, self.kit, copy=set(['kit_manifest.json'] + parts))
        else:
            run(self.kit_tool() + ['--out', self.kit, '--downloads', self.downloads,
                                   '--work', os.path.join(self.work, 'kit-work'), '--jobs', str(self.args.jobs)])
        with open(os.path.join(self.kit, 'kit_manifest.json')) as f:
            self.manifest = json.load(f)
        if self.manifest.get('kit') != NAME + ' build kit' or self.manifest.get('engine') != 'BozoEngine':
            raise ReleaseError('%s is not a %s kit (%s, kit_version %s): make one with scripts/make_build_kit.py at '
                               'this commit' % (self.args.kit or self.kit, NAME, self.manifest.get('kit'),
                                                self.manifest.get('kit_version')))
        self.check_kit_pins()
        self.prune_kit_deps()
        rmtree(os.path.join(self.kit, '.parts'))
        removed, removed_bytes = release_trim.prune_windows_kit(self.kit, self.manifest)
        with open(os.path.join(self.kit, 'kit_manifest.json'), 'w') as f:
            json.dump(self.manifest, f, indent=1)
        log('  kit: %.1f MB (%d files, %.1f MB the Windows player build never reads left out)'
            % (dir_size(self.kit) / 1e6, removed, removed_bytes / 1e6))

    def prune_kit_deps(self):
        """What this commit's make_build_kit.py leaves out of the libraries' sources (DEP_PRUNE), out of the release's
        copy of a kit made before (its links removed; the kit itself unchanged), and the manifest's left_out with it."""
        text = open(os.path.join(self.source, 'scripts', 'make_build_kit.py'), encoding='utf-8').read()
        block = re.search(r'^DEP_PRUNE = (\{.*?^\})', text, re.M | re.S)
        prune = eval(block.group(1), {'__builtins__': {}}) if block else {}  # a dict literal of string lists
        removed = 0
        for name, rels in prune.items():
            for rel in rels:
                p = os.path.join(self.kit, 'deps', name + '-src', rel)
                if os.path.isdir(p):
                    rmtree(p)
                    removed += 1
                elif os.path.isfile(p):
                    os.remove(p)
                    removed += 1
            if name in self.manifest['deps']:
                self.manifest['deps'][name]['left_out'] = list(rels)
        if removed:
            with open(os.path.join(self.kit, 'kit_manifest.json'), 'w') as f:
                json.dump(self.manifest, f, indent=1)
            log('  kit deps: %d folders / files the build never reads left out (DEP_PRUNE)' % removed)

    def kit_pins(self):
        """This commit's make_build_kit.py loaded (the release's own code, exported from the commit): its pins."""
        path = os.path.join(self.source, 'scripts', 'make_build_kit.py')
        spec = importlib.util.spec_from_file_location('exported_make_build_kit', path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def check_kit_pins(self):
        """The kit's toolchain, FFmpeg, Python and library sources are the ones this commit's make_build_kit.py pins."""
        pins = self.kit_pins()
        m = self.manifest
        wrong = []
        if m.get('kit_version') != pins.KIT_VERSION:
            wrong.append('kit version %s (this commit\'s make_build_kit.py makes %s)' % (m.get('kit_version'),
                                                                                       pins.KIT_VERSION))
        else:
            tc = m['toolchain']
            for what, pinned, have in (('llvm-mingw', pins.LLVM_MINGW, tc['llvm_mingw']), ('cmake', pins.CMAKE, tc['cmake']),
                                       ('ninja', pins.NINJA, tc['ninja']), ('ffmpeg', pins.FFMPEG, m['ffmpeg']),
                                       ('python', pins.PYTHON, m['python'])):
                if have.get('sha256') != pinned['sha256']:
                    wrong.append('%s %s (pinned %s)' % (what, have.get('version'), pinned['version']))
            for dep in pins.DEPS:
                if m['deps'].get(dep['name'], {}).get('sha256') != dep['sha256']:
                    wrong.append('%s %s' % (dep['name'], dep['version']))
        if wrong:
            raise ReleaseError('the kit does not match this commit\'s pins (%s): make a new kit (make_build_kit.py)'
                               % ', '.join(wrong))

    def step_prebuilt(self):
        """kit/deps/prebuilt: what is the same in every player's build, compiled here (scripts/prebuild.py)."""
        toolchain = self.prebuilt_toolchain()
        logf = os.path.join(self.work, 'prebuilt.log')
        made = prebuild.prebuild(self.source, self.kit, os.path.join(self.work, 'prebuilt'), toolchain,
                                 clean_env([toolchain] if toolchain else []), self.args.jobs,
                                 run=lambda cmd, env: run(cmd, env=env, logfile=logf))
        self.manifest.setdefault('layout', {})['deps/prebuilt'] = \
            'libraries (and on Windows the recompiler) compiled from these sources and source/BozoEngine'
        with open(os.path.join(self.kit, 'kit_manifest.json'), 'w') as f:
            json.dump(self.manifest, f, indent=1)
        log('  kit/deps/prebuilt: %.1f MB' % (dir_size(made) / 1e6))

    def prebuilt_toolchain(self):
        return self.cross_toolchain()

    def cross_toolchain(self):
        """The bin folder of llvm-mingw's Linux-hosted release (the kit's tag, pinned in make_build_kit.py, SHA-256
        checked), unpacked once in --downloads: the compiler that cross-builds the launcher here."""
        pin = self.kit_pins().LLVM_MINGW_LINUX
        archive = download(pin['url'], os.path.join(self.downloads, pin['url'].rsplit('/', 1)[1]), pin['sha256'],
                           allowed_prefix='https://github.com/mstorsjo/llvm-mingw/')
        dest = archive[:-len('.tar.xz')] + '-unpacked'
        if not os.path.isfile(os.path.join(dest, '.done')):
            rmtree(dest)
            os.makedirs(dest)
            with tarfile.open(archive) as tf:
                tf.extractall(dest, **({'filter': 'data'} if hasattr(tarfile, 'data_filter') else {}))
            open(os.path.join(dest, '.done'), 'w').close()
        top = [n for n in os.listdir(dest) if n.startswith('llvm-mingw-')][0]
        return os.path.join(dest, top, 'bin')

    # -- the launcher

    def font_dir(self):
        if self.args.font_dir:
            return os.path.abspath(self.args.font_dir)
        d = os.path.join(self.downloads, 'exo2-' + EXO2_COMMIT[:8])
        raw = 'https://raw.githubusercontent.com/google/fonts/%s/ofl/exo2/' % EXO2_COMMIT
        download(raw + 'Exo2%5Bwght%5D.ttf', os.path.join(d, 'Exo2[wght].ttf'), EXO2_SHA256)
        download(raw + 'OFL.txt', os.path.join(d, 'OFL.txt'))
        raw = 'https://raw.githubusercontent.com/google/fonts/%s/ofl/cinzel/' % EXO2_COMMIT
        download(raw + 'Cinzel%5Bwght%5D.ttf', os.path.join(d, 'Cinzel[wght].ttf'), CINZEL_SHA256)
        download(raw + 'OFL.txt', os.path.join(d, 'OFL-Cinzel.txt'))
        return d

    def step_launcher(self):
        build = os.path.join(self.work, 'launcher-build')
        rmtree(build)
        tc = self.cross_toolchain()
        cmake, ninja = shutil.which('cmake'), shutil.which('ninja')
        if not cmake or not ninja:
            raise ReleaseError('the launcher is cross-built with the PATH\'s cmake and ninja: not found')
        kbin = os.path.join(self.kit, 'toolchain', 'bin')
        deps = os.path.join(self.kit, 'deps')
        logf = os.path.join(self.work, 'launcher.log')
        env = clean_env([tc])
        t = lambda n: os.path.join(tc, 'x86_64-w64-mingw32-' + n)  # noqa: E731
        run([cmake, '-S', os.path.join(self.source, 'launcher'), '-B', build, '-G', 'Ninja',
             '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_SYSTEM_NAME=Windows', '-DCMAKE_SYSTEM_PROCESSOR=x86_64',
             '-DCMAKE_C_COMPILER=' + t('clang'), '-DCMAKE_CXX_COMPILER=' + t('clang++'),
             '-DCMAKE_RC_COMPILER=' + t('windres'), '-DCMAKE_MAKE_PROGRAM=' + ninja,
             '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
             '-DFETCHCONTENT_SOURCE_DIR_SDL3=' + os.path.join(deps, 'sdl3-src'),
             '-DFETCHCONTENT_SOURCE_DIR_IMGUI=' + os.path.join(deps, 'imgui-src'),
             '-DLAUNCHER_FONT_DIR=' + self.font_dir(),
             # The exe reads the version from source/release.ini: the same file in every release until its code changes.
             '-DLAUNCHER_VERSION=installed'],
            env=env, logfile=logf)
        run([cmake, '--build', build, '-j', str(self.args.jobs)], env=env, logfile=logf)
        for name in ('CoN Launcher.exe', 'CoN Editor.exe'):
            exe = os.path.join(build, name)
            imports = pe_imports_of(exe, os.path.join(self.source, 'tools'))
            local = [n for n in imports if os.path.isfile(os.path.join(kbin, n))]
            if local:
                raise ReleaseError('%s loads %s (it must be static)' % (name, ', '.join(local)))
            shutil.copy2(exe, os.path.join(self.stage, name))
            log('  %s: %.1f MB, imports %s' % (name, os.path.getsize(exe) / 1e6, ', '.join(sorted(imports))))
        self.launcher_fonts = os.path.join(build, 'fonts')

    # -- licences and sources

    def step_trim(self):
        """After the launcher is built from the whole staged tree: the player's source/ only (scripts/release_trim.py).
        The Linux release keeps its kit whole: its compiler, Python and FFmpeg are the system's; the libraries' sources
        are trimmed for the Windows kit only."""
        removed, removed_bytes = release_trim.prune_source(self.source)
        left = sum(len(f) for _d, _s, f in os.walk(self.source))
        log('  source trimmed: %d files left out (%.1f MB); %d files left'
            % (removed, removed_bytes / 1e6, left))

    def step_licenses(self):
        lic = os.path.join(self.stage, 'LICENSES')
        rmtree(lic)
        # The code: ChampionsOfNorrath_Recomp's own files are MIT (the repository's LICENSE); BozoEngine, the recompiler and runtime
        # in source\BozoEngine, is MIT too.
        for name, src in (('ChampionsOfNorrath_Recomp', os.path.join(self.source, 'LICENSE')),
                          ('BozoEngine', os.path.join(self.source, ENGINE_DIR, 'LICENSE'))):
            if not os.path.isfile(src):
                raise ReleaseError('%s has no LICENSE at this commit (%s)' % (name, src))
            os.makedirs(os.path.join(lic, name))
            shutil.copy2(src, os.path.join(lic, name, 'LICENSE'))
        # The kit's components: their own licence folders (make_build_kit).
        shutil.copytree(os.path.join(self.kit, 'licenses'), os.path.join(lic, 'kit'))
        # The libraries built into the game and the launcher (kit\deps), and the launcher's font.
        for name in sorted(os.listdir(os.path.join(self.kit, 'deps'))):
            src = os.path.join(self.kit, 'deps', name)
            files = [n for n in os.listdir(src) if re.match(r'(LICEN[CS]E|COPYING|NOTICE)', n, re.I)
                     and os.path.isfile(os.path.join(src, n))]
            if files:
                d = os.path.join(lic, 'libraries', name[:-4] if name.endswith('-src') else name)
                os.makedirs(d, exist_ok=True)
                for n in files:
                    shutil.copy2(os.path.join(src, n), d)
        os.makedirs(os.path.join(lic, 'launcher-font-exo2'))
        shutil.copy2(os.path.join(self.launcher_fonts, 'OFL.txt'), os.path.join(lic, 'launcher-font-exo2', 'OFL.txt'))
        os.makedirs(os.path.join(lic, 'launcher-font-cinzel'))
        shutil.copy2(os.path.join(self.launcher_fonts, 'OFL-Cinzel.txt'), os.path.join(lic, 'launcher-font-cinzel', 'OFL.txt'))
        self.write_sources_txt(lic)
        write_text(os.path.join(lic, 'README.txt'), LICENSES_README.format(name=self.name), crlf=True)
        log('  LICENSES: %d files' % sum(len(f) for _d, _s, f in os.walk(lic)))

    def write_sources_txt(self, lic):
        m = self.manifest
        tc = m['toolchain']
        by_name = {e[0]: e for e in self.source_tarballs}
        lines = [
            '%s: where the source of everything in this download is' % self.name,
            '',
            'ChampionsOfNorrath_Recomp (source\\, this release\'s code; MIT, LICENSES\\ChampionsOfNorrath_Recomp)',
            '  https://github.com/%s/tree/v%s' % (REPO, self.version),
            'BozoEngine, the recompiler and runtime the game is built on (source\\BozoEngine; MIT, LICENSES\\BozoEngine)',
            '  https://github.com/%s/releases/tag/v%s' % (ENGINE_REPO, self.engine_version),
            '  The game\'s source is in source\\; the tests, docs, tools and the launcher\'s source are at that address.',
            '',
            'The build kit (kit\\) redistributes these programs and libraries unmodified. Where their source is:',
            '',
        ]
        n = 0
        for label, key, what in (('llvm-mingw', 'llvm_mingw', 'Clang, LLD, the LLVM tools, libc++, libunwind, compiler-rt '
                                  'and the mingw-w64 UCRT runtime; kit\\toolchain, the x86_64 files of the release'),
                                 ('CMake', 'cmake', 'kit\\toolchain\\bin\\cmake.exe and kit\\toolchain\\share\\cmake-*'),
                                 ('Ninja', 'ninja', 'kit\\toolchain\\bin\\ninja.exe')):
            n += 1
            info = tc[key]
            lines += ['%d. %s %s (%s): %s' % (n, label, info['version'], info['license'], what),
                      '   built by its authors, redistributed unmodified: %s  SHA-256 %s' % (info['url'], info['sha256']),
                      '   source: %s' % info['source_url']]
            if label in by_name:
                lines.append('   SHA-256 of that file %s (also in %s-sources.zip)' % (by_name[label][5], self.name))
            if key == 'llvm_mingw':
                lines.append('   (its scripts build the LLVM and mingw-w64 releases they name: github.com/llvm/llvm-project, '
                             'mingw-w64.org)')
            lines.append('')
        ff = m['ffmpeg']
        lines += [
            '4. FFmpeg %s (LGPL-2.1-or-later), built static into the game from the official release tarball:' % ff['version'],
            '   kit\\sources\\%s (also in %s-sources.zip)' % (os.path.basename(ff['url']), self.name),
            '   %s  SHA-256 %s' % (ff['url'], ff['sha256']),
            '   configured: %s' % ' '.join(ff['configure']),
            '',
            '5. Python %s (PSF-2.0, not copyleft): %s' % (m['python']['version'], m['python']['url']),
            '',
            '6. Libraries (kit\\deps, the sources themselves; kit\\deps\\prebuilt has them and BozoEngine already compiled):',
        ]
        for name, info in sorted(m['deps'].items()):
            lines.append('   %-6s %s (%s)' % (name, info['version'], info['license']))
            lines.append('          %s  SHA-256 %s' % (info['url'], info['sha256']))
        lines += [
            '',
            'Written offer: for at least three years from the date of this release, the publishers (not The Bozos;',
            'https://github.com/%s/issues) will provide anyone with a copy of the corresponding source' % REPO,
            'of the LGPL binary in this download (FFmpeg), on a medium customarily used for software interchange, for',
            'no more than the cost of providing it. The sources zip attached to the release is that source.',
            '',
        ]
        write_text(os.path.join(lic, 'SOURCES.txt'), '\n'.join(lines), crlf=True)

    def step_sources(self):
        """The toolchain's source tarballs (their GitHub releases only; cached), FFmpeg's from the kit, SOURCES.txt and
        SHA256SUMS: the sources zip."""
        cache = os.path.join(self.downloads, 'toolchain-sources')
        os.makedirs(cache, exist_ok=True)
        self.source_tarballs = []
        for label, key in (('llvm-mingw', 'llvm_mingw'), ('CMake', 'cmake'), ('Ninja', 'ninja')):
            info = self.manifest['toolchain'][key]
            base = info['source_url'].rsplit('/', 1)[1]
            fname = base if base.lower().startswith(label.lower()) else '%s-%s' % (label.lower(), base)
            dest = download(info['source_url'], os.path.join(cache, fname), allowed_prefix=SOURCES_FROM)
            self.source_tarballs.append((label, info['version'], info['license'], info['source_url'], fname,
                                         sha256_file(dest)))
        # SOURCES.txt again, with the hashes.
        self.write_sources_txt(os.path.join(self.stage, 'LICENSES'))
        root = os.path.join(self.work, 'sources-zip')
        rmtree(root)
        os.makedirs(os.path.join(root, 'toolchain'))
        for e in self.source_tarballs:
            link_tree_file(os.path.join(cache, e[4]), os.path.join(root, 'toolchain', e[4]))
        os.makedirs(os.path.join(root, 'ffmpeg'))
        ff = os.path.join(self.kit, 'sources', os.path.basename(self.manifest['ffmpeg']['url']))
        link_tree_file(ff, os.path.join(root, 'ffmpeg', os.path.basename(ff)))
        shutil.copy2(os.path.join(self.stage, 'LICENSES', 'SOURCES.txt'), os.path.join(root, 'SOURCES.txt'))
        with open(os.path.join(root, 'SHA256SUMS'), 'w', newline='\n') as f:
            for dirpath, _d, names in sorted(os.walk(root)):
                for n in sorted(names):
                    if n != 'SHA256SUMS':
                        p = os.path.join(dirpath, n)
                        f.write('%s *%s\n' % (sha256_file(p), os.path.relpath(p, root).replace('\\', '/')))
        zip_dir(root, self.sources_zip, self.name + '-sources', self.zip_time(), compress=False)
        digest = write_sha256(self.sources_zip)
        log('  %s: %d toolchain source tarballs + FFmpeg, %.1f MB, SHA-256 %s'
            % (os.path.basename(self.sources_zip), len(self.source_tarballs), os.path.getsize(self.sources_zip) / 1e6,
               digest))
        rmtree(root)

    # -- player files, zip, notes

    def step_readme(self):
        write_text(os.path.join(self.stage, 'README.txt'),
                   PLAYER_README.format(version=self.version, name=self.name, repo=REPO), crlf=True, bom=True)
        # The changelog at the top, for players (Notepad) and the launcher's "What's new": the commit's, CRLF.
        text = self.changelog_text()
        if text is not None:
            text = text.replace('\r\n', '\n')
            if changelog_section(text, self.version) is None and self.args.allow_missing_changelog:
                # A test build (--allow-missing-changelog): a section of its own, so "What's new" and the launcher's
                # self-check find one for this version.
                at = text.find('\n## ')
                at = at + 1 if at >= 0 else len(text)
                text = text[:at] + '## [%s] - test build\n\n%s\n\n' % (self.version, self.changelog_section) + text[at:]
            write_text(os.path.join(self.stage, 'CHANGELOG.md'), text, crlf=True)
        # RecompLauncher's manifest at the top, next to the launcher, where RecompLauncher reads it: the commit's.
        manifest = git('show', '%s:%s' % (self.commit, RECOMPLAUNCHER_JSON), binary=True)
        manifest = release_manifest(manifest, self.version)
        with open(os.path.join(self.stage, RECOMPLAUNCHER_JSON), 'wb') as f:
            f.write(manifest)

    # -- the changelog

    def changelog_text(self):
        """CHANGELOG.md as committed at the release's commit (None when the commit has none)."""
        try:
            return git('show', '%s:CHANGELOG.md' % self.commit, binary=True).decode('utf-8')
        except ReleaseError:
            return None

    def changelog(self):
        """The section of CHANGELOG.md for this version, or a placeholder with --allow-missing-changelog."""
        text = self.changelog_text()
        section = changelog_section(text, self.version) if text is not None else None
        if section:
            return section
        why = ('the commit has no CHANGELOG.md' if text is None else
               'CHANGELOG.md has no section "## [%s]" with content (move the Unreleased entries under it, with the '
               'date)' % self.version)
        if not self.args.allow_missing_changelog:
            raise ReleaseError(why + ': a release needs its changelog (--allow-missing-changelog for a test build)')
        log('  WARNING: %s; a placeholder is used (--allow-missing-changelog)' % why)
        return '_A test build: no changelog entry for %s._' % self.version

    def step_zip(self):
        problems = [p for p in audit_tree(self.stage, allow_pe=True)]
        if problems:
            raise ReleaseError('the release folder holds what looks like game data:\n  ' + '\n  '.join(problems[:20]))
        t = time.time()
        # The folder in the zip is ChampionsOfNorrath_Recomp, not ChampionsOfNorrath_Recomp-<version>: a new release unzipped
        # where the last one was replaces it (and keeps build\ and game\, so Rebuild only does what changed).
        zip_dir(self.stage, self.zip, TOP, self.zip_time())
        # The names once more, as the zip has them.
        with zipfile.ZipFile(self.zip) as zf:
            names = zf.namelist()
        bad = [n for n in names if game_name(n.split('/', 1)[1]) or
               (n.lower().endswith(GAME_EXTENSIONS) and not allowed_extension(n.split('/', 1)[1]))]
        if bad:
            raise ReleaseError('the zip has names of the game\'s files: %s' % ', '.join(bad[:10]))
        self.zip_sha256 = write_sha256(self.zip)
        log('  %s: %d entries, %.1f MB (unpacked %.1f MB), %.0f s, SHA-256 %s'
            % (os.path.basename(self.zip), len(names), os.path.getsize(self.zip) / 1e6, dir_size(self.stage) / 1e6,
               time.time() - t, self.zip_sha256))

    def step_notes(self):
        sources = os.path.isfile(self.sources_zip + '.sha256')
        tc = self.manifest['toolchain']
        lines = [
            '# ChampionsOfNorrath_Recomp %s' % self.version, '',
            'Champions of Norrath (USA) as a native PC game, built on your PC from **your own disc**: nothing of the '
            'game is in this download.', '',
            "## What's new", '', self.changelog_section.strip(), '',
            '## Download', '',
            '1. `%s.zip` below. Check its SHA-256 before running anything:' % self.name,
            '   `Get-FileHash .\\%s.zip` (PowerShell) must print' % self.name, '',
            '   ```', '   %s' % self.zip_sha256.upper(), '   ```', '',
            'Requires Windows 10 version 1903 or newer (or Windows 11), a 64-bit CPU and OpenGL 3.3.', '',
            '2. Unzip it anywhere you like except Program Files, with about 15 GB free, and double-click '
            '**CoN Launcher.exe**. It is not signed: on *Windows protected your PC*, click **More info**, then '
            '**Run anyway**.',
            '3. Select your disc image (USA, SLUS-20565, the whole dual-layer DVD), **Prepare the game** '
            '(once; the compile takes a while), **Play**.', '',
            'Saves and settings are in `%APPDATA%\\CoN_Recomp`; they stay across updates.',
            '',
        ]
        linux = self.linux_archive()
        if linux:
            lines += linux_download_lines(self.name, sha256_of_file_record(linux))
        lines += [
            '## Build information', '',
            '- Code: %s (`%s`), BozoEngine %s' % (REPO, self.commit, self.engine_version),
            '- Build kit: llvm-mingw %s, CMake %s, Ninja %s, FFmpeg %s (LGPL, static), Python %s'
            % (tc['llvm_mingw']['version'], tc['cmake']['version'], tc['ninja']['version'],
               self.manifest['ffmpeg']['version'], self.manifest['python']['version']),
            '- `%s.zip`: %.1f MB, SHA-256 `%s`' % (self.name, os.path.getsize(self.zip) / 1e6, self.zip_sha256),
        ]
        if sources:
            with open(self.sources_zip + '.sha256') as f:
                sdig = f.read().split()[0]
            lines.append('- `%s-sources.zip`: %.1f MB, SHA-256 `%s`' % (self.name, os.path.getsize(self.sources_zip) / 1e6,
                                                                      sdig))
        if linux:
            lines.append('- `%s`: %.1f MB, SHA-256 `%s`' % (os.path.basename(linux), os.path.getsize(linux) / 1e6,
                                                           sha256_of_file_record(linux)))
        lines += [
            '', '## Source code and licences', '',
            'The game\'s code is in the zip (`source\\`) and the whole repository (tests, docs, tools and the launcher\'s '
            'source too) is at the commit above: our own code and BozoEngine (the recompiler and runtime it is built on) '
            'under the MIT licence. The build kit redistributes unmodified '
            'llvm-mingw (Clang, LLD, libc++, mingw-w64: Apache-2.0 with the LLVM exception and permissive '
            'licences), CMake (BSD-3-Clause), Ninja (Apache-2.0) and FFmpeg (LGPL-2.1+): '
            '`LICENSES\\` in the zip has their licences, and `LICENSES\\SOURCES.txt` says where each one\'s source is.' +
            (' Their corresponding source is attached to this release as `%s-sources.zip`.' % self.name
             if sources else ' **Attach `%s-sources.zip` (make_release.py --with-sources) before publishing.**'
             % self.name) +
            ' For three years from this release we also provide it on request (GitHub issues).',
            '',
            'Champions of Norrath © Sony Online Entertainment, developed by Snowblind Studios. An unofficial fan project, '
            'not affiliated with or endorsed by them. Based on The Bozos\' port (boubou666 & Arzaroth), but a separate version: '
            'not made or supported by them.', '']
        write_text(os.path.join(self.out, 'RELEASE_NOTES.md'), '\n'.join(lines))
        log('  RELEASE_NOTES.md (the changelog section for %s, the hashes, the source offer)' % self.version)

    def linux_archive(self):
        """The Linux release a run with --linux left in --out (with its .sha256), else None."""
        path = os.path.join(self.out, self.name + LINUX_SUFFIX)
        return path if os.path.isfile(path) and os.path.isfile(path + '.sha256') else None

    def publish(self):
        assets = [self.zip, self.zip + '.sha256']
        if os.path.isfile(self.sources_zip):
            assets += [self.sources_zip, self.sources_zip + '.sha256']
        else:
            log('  WARNING: no %s: the GPL source would not be attached' % os.path.basename(self.sources_zip))
        linux = self.linux_archive()
        if linux:
            assets += [linux, linux + '.sha256']
        else:
            log('  WARNING: no %s: the release would have no Linux download' % (self.name + LINUX_SUFFIX))
        cmd = ['gh', 'release', 'create', 'v' + self.version, '--repo', REPO, '--draft', '--target', self.commit,
               '--title', '%s %s' % (NAME, self.version), '--notes-file', os.path.join(self.out, 'RELEASE_NOTES.md')]
        if '-' in self.version:
            cmd.append('--prerelease')
        cmd += assets
        if self.args.dry_run:
            log('  dry run, not run:\n  ' + subprocess.list2cmdline(cmd))
            return
        gh = shutil.which('gh')
        if not gh:
            raise ReleaseError('gh (GitHub CLI) is needed for --publish')
        # A second run for the same tag would make a second draft: refuse while one exists (draft or published).
        p = subprocess.run([gh, 'release', 'view', 'v' + self.version, '--repo', REPO, '--json', 'isDraft'],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if p.returncode == 0:
            raise ReleaseError('a release v%s exists already (%s): delete the draft on GitHub first'
                               % (self.version, p.stdout.decode('utf-8', 'replace').strip()))
        # The commit has to be on GitHub for --target: say so instead of pushing anything.
        log('  creating a DRAFT release (nothing is pushed; the commit must already be on GitHub)')
        run([gh] + cmd[1:])

    def publish_made(self):
        """--publish-only: the draft from what an earlier run left in --out, after its checks."""
        notes = os.path.join(self.out, 'RELEASE_NOTES.md')
        for p in (self.zip, self.zip + '.sha256', notes):
            if not os.path.isfile(p):
                raise ReleaseError('%s is missing: make the release first (without --publish-only)' % p)
        with open(notes, encoding='utf-8') as f:
            if not f.readline().strip().endswith(' ' + self.version):
                raise ReleaseError('%s is not the notes of %s' % (notes, self.version))
        problems = verify_zip(self.zip)
        if problems:
            raise ReleaseError('%s:\n  %s' % (self.zip, '\n  '.join(problems[:40])))
        if not sha256_matches(self.zip):
            raise ReleaseError('%s does not match its .sha256' % self.zip)
        linux = self.linux_archive()
        if linux:
            problems = verify_tar(linux)
            if problems:
                raise ReleaseError('%s:\n  %s' % (linux, '\n  '.join(problems[:40])))
            if not sha256_matches(linux):
                raise ReleaseError('%s does not match its .sha256' % linux)
        self.publish()

    def main(self):
        os.makedirs(self.work, exist_ok=True)
        log('%s from %s' % (self.name, self.commit))
        # First, so a release without its changelog stops before the long steps.
        self.changelog_section = self.changelog()
        steps = [('export', self.step_export), ('kit', self.step_kit), ('prebuilt', self.step_prebuilt),
                 ('launcher', self.step_launcher),
                 ('trim', self.step_trim), ('licenses', self.step_licenses), ('readme', self.step_readme)]
        if self.args.with_sources:
            steps.append(('sources', self.step_sources))
        steps += [('zip', self.step_zip), ('notes', self.step_notes)]
        if self.args.publish:
            steps.append(('publish', self.publish))
        t0 = time.time()
        for name, fn in steps:
            log('[%s]' % name)
            t = time.time()
            fn()
            log('  %.1f s' % (time.time() - t))
        if not self.args.keep_work:
            rmtree(self.work)
        log('done in %.0f s: %s' % (time.time() - t0, self.zip))


class LinuxRelease(Release):
    """--linux: <name>-linux.tar.gz, the Linux player's download. The same source/ as the zip's, a kit/ with only
    the libraries' sources (deps/: SDL3, Dear ImGui; the compiler, Python and FFmpeg are the system's), the launcher
    and the editor
    built for Linux (con-launcher, con-editor), the licences and a README. No GPL binary is redistributed: no sources zip."""

    def __init__(self, args):
        super().__init__(args)
        self.archive = os.path.join(self.out, self.name + LINUX_SUFFIX)
        self.stage = os.path.join(self.out, self.name + '-linux')
        self.source = os.path.join(self.stage, 'source')
        self.kit = os.path.join(self.stage, 'kit')

    def step_kit(self):
        rmtree(self.kit)
        if self.args.kit:
            src = os.path.join(os.path.abspath(self.args.kit), 'deps')
            if not os.path.isdir(src):
                raise ReleaseError('%s has no deps/ (--kit)' % self.args.kit)
            link_tree(src, os.path.join(self.kit, 'deps'))
            deps = {}
        else:
            work = os.path.join(self.work, 'kit-work')
            run(self.kit_tool() + ['--out', self.kit, '--only', 'deps', '--downloads', self.downloads, '--work', work])
            with open(os.path.join(self.kit, '.parts', 'deps.json')) as f:
                deps = json.load(f)
            rmtree(os.path.join(self.kit, '.parts'))
        for name in ('sdl3', 'imgui'):
            if not os.path.isdir(os.path.join(self.kit, 'deps', name + '-src')):
                raise ReleaseError('the Linux kit has no deps/%s-src' % name)
        # recomplauncher.json's prepare runs kit/python/python.exe on Windows and this on Linux: the system's python3.
        write_text(os.path.join(self.kit, 'python3'), LINUX_PYTHON3)
        os.chmod(os.path.join(self.kit, 'python3'), 0o755)
        self.manifest = {'kit': NAME + ' build kit', 'kit_version': self.kit_version(), 'engine': 'BozoEngine',
                         'platform': 'linux', 'made_from': self.commit,
                         'layout': {'deps': '<name>-src FetchContent sources: sdl3, imgui (the compiler, Python and '
                                            'FFmpeg are the system\'s)',
                                    'licenses': 'license files per component'},
                         'deps': deps}
        with open(os.path.join(self.kit, 'kit_manifest.json'), 'w') as f:
            json.dump(self.manifest, f, indent=1)
        log('  kit (Linux, libraries\' sources only): %.1f MB' % (dir_size(self.kit) / 1e6))

    def prebuilt_toolchain(self):
        return None  # this system's Clang

    def kit_version(self):
        text = open(os.path.join(self.source, 'scripts', 'make_build_kit.py'), encoding='utf-8').read()
        m = re.search(r'^KIT_VERSION = (\d+)', text, re.M)
        return int(m.group(1)) if m else None

    def step_launcher(self):
        build = os.path.join(self.work, 'launcher-build')
        rmtree(build)
        deps = os.path.join(self.kit, 'deps')
        logf = os.path.join(self.work, 'launcher.log')
        cmake = shutil.which('cmake')
        if not cmake or not shutil.which('ninja'):
            raise ReleaseError('the Linux launcher needs cmake and ninja on the PATH')
        run([cmake, '-S', os.path.join(self.source, 'launcher'), '-B', build, '-G', 'Ninja',
             '-DCMAKE_BUILD_TYPE=Release', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
             '-DFETCHCONTENT_SOURCE_DIR_SDL3=' + os.path.join(deps, 'sdl3-src'),
             '-DFETCHCONTENT_SOURCE_DIR_IMGUI=' + os.path.join(deps, 'imgui-src'),
             '-DLAUNCHER_FONT_DIR=' + self.font_dir(),
             '-DLAUNCHER_VERSION=' + self.version, '-DLAUNCHER_COMMIT=' + self.commit], logfile=logf)
        run([cmake, '--build', build, '-j', str(self.args.jobs)], logfile=logf)
        strip = shutil.which('strip')
        for name in LINUX_PROGRAMS:
            exe = os.path.join(build, name)
            if not os.path.isfile(exe):
                raise ReleaseError('the launcher build made no %s' % exe)
            dest = os.path.join(self.stage, name)
            if strip:
                run([strip, '-o', dest, exe], logfile=logf)
            else:
                shutil.copy2(exe, dest)
            os.chmod(dest, 0o755)
            libs = linked_libraries(dest)
            log('  %s: %.1f MB, needs %s' % (name, os.path.getsize(dest) / 1e6, ', '.join(libs) or '?'))

    def step_licenses(self):
        lic = os.path.join(self.stage, 'LICENSES')
        rmtree(lic)
        for name, src in (('ChampionsOfNorrath_Recomp', os.path.join(self.source, 'LICENSE')),
                          ('BozoEngine', os.path.join(self.source, ENGINE_DIR, 'LICENSE'))):
            if not os.path.isfile(src):
                raise ReleaseError('%s has no LICENSE at this commit (%s)' % (name, src))
            os.makedirs(os.path.join(lic, name))
            shutil.copy2(src, os.path.join(lic, name, 'LICENSE'))
        for name in sorted(os.listdir(os.path.join(self.kit, 'deps'))):
            src = os.path.join(self.kit, 'deps', name)
            files = [n for n in os.listdir(src) if re.match(r'(LICEN[CS]E|COPYING|NOTICE)', n, re.I)
                     and os.path.isfile(os.path.join(src, n))]
            if files:
                d = os.path.join(lic, 'libraries', name[:-4] if name.endswith('-src') else name)
                os.makedirs(d, exist_ok=True)
                for n in files:
                    shutil.copy2(os.path.join(src, n), d)
        os.makedirs(os.path.join(lic, 'launcher-font-exo2'))
        shutil.copy2(os.path.join(self.font_dir(), 'OFL.txt'), os.path.join(lic, 'launcher-font-exo2', 'OFL.txt'))
        os.makedirs(os.path.join(lic, 'launcher-font-cinzel'))
        shutil.copy2(os.path.join(self.font_dir(), 'OFL-Cinzel.txt'), os.path.join(lic, 'launcher-font-cinzel', 'OFL.txt'))
        write_text(os.path.join(lic, 'README.txt'), LINUX_LICENSES_README.format(name=self.name))
        log('  LICENSES: %d files' % sum(len(f) for _d, _s, f in os.walk(lic)))

    def step_readme(self):
        write_text(os.path.join(self.stage, 'README.txt'),
                   LINUX_README.format(version=self.version, name=self.name, repo=REPO,
                                       archive=os.path.basename(self.archive)))
        text = self.changelog_text()
        if text is not None:
            text = text.replace('\r\n', '\n')
            if changelog_section(text, self.version) is None and self.args.allow_missing_changelog:
                at = text.find('\n## ')
                at = at + 1 if at >= 0 else len(text)
                text = text[:at] + '## [%s] - test build\n\n%s\n\n' % (self.version, self.changelog_section) + text[at:]
            write_text(os.path.join(self.stage, 'CHANGELOG.md'), text)
        manifest = git('show', '%s:%s' % (self.commit, RECOMPLAUNCHER_JSON), binary=True)
        manifest = release_manifest(manifest, self.version)
        with open(os.path.join(self.stage, RECOMPLAUNCHER_JSON), 'wb') as f:
            f.write(manifest)

    def step_tar(self):
        problems = audit_tree(self.stage, allow_pe=True)
        problems = [p for p in problems if not p.startswith(tuple(name + ':' for name in LINUX_PROGRAMS))]
        if problems:
            raise ReleaseError('the release folder holds what looks like game data:\n  ' + '\n  '.join(problems[:20]))
        t = time.time()
        tar_dir(self.stage, self.archive, TOP, self.commit_date)
        problems = verify_tar(self.archive)
        if problems:
            raise ReleaseError('%s:\n  %s' % (self.archive, '\n  '.join(problems[:40])))
        digest = write_sha256(self.archive)
        with tarfile.open(self.archive) as tf:
            n = len(tf.getmembers())
        log('  %s: %d entries, %.1f MB (unpacked %.1f MB), %.0f s, SHA-256 %s'
            % (os.path.basename(self.archive), n, os.path.getsize(self.archive) / 1e6, dir_size(self.stage) / 1e6,
               time.time() - t, digest))

    def main(self):
        os.makedirs(self.work, exist_ok=True)
        log('%s from %s' % (os.path.basename(self.archive), self.commit))
        self.changelog_section = self.changelog()
        t0 = time.time()
        for name, fn in (('export', self.step_export), ('kit', self.step_kit), ('prebuilt', self.step_prebuilt),
                 ('launcher', self.step_launcher),
                         ('trim', self.step_trim), ('licenses', self.step_licenses), ('readme', self.step_readme),
                         ('tar', self.step_tar)):
            log('[%s]' % name)
            t = time.time()
            fn()
            log('  %.1f s' % (time.time() - t))
        if not self.args.keep_work:
            rmtree(self.work)
        log('done in %.0f s: %s' % (time.time() - t0, self.archive))


def linked_libraries(path):
    """The shared libraries an ELF program needs (its DT_NEEDED entries, from readelf), or [] without readelf."""
    readelf = shutil.which('readelf')
    if not readelf:
        return []
    out = subprocess.run([readelf, '-d', path], stdout=subprocess.PIPE, universal_newlines=True).stdout
    return re.findall(r'\(NEEDED\)\s+Shared library: \[([^\]]+)\]', out)


def tar_dir(folder, path, top, mtime):
    """A reproducible .tar.gz of folder under top/: entries sorted, every time mtime, owner root, modes 755 / 644
    (755 for what is executable in folder), no link, gzip without a name or time."""
    entries = []
    for dirpath, dirnames, filenames in os.walk(folder):
        dirnames.sort()
        rel_dir = os.path.relpath(dirpath, folder).replace('\\', '/')
        rel_dir = '' if rel_dir == '.' else rel_dir
        entries.append((rel_dir, dirpath, True))
        for n in sorted(filenames):
            entries.append(((rel_dir + '/' if rel_dir else '') + n, os.path.join(dirpath, n), False))
    entries.sort(key=lambda e: e[0])
    with open(path, 'wb') as raw, gzip.GzipFile(filename='', mode='wb', fileobj=raw, mtime=0) as gz, \
            tarfile.open(fileobj=gz, mode='w', format=tarfile.PAX_FORMAT) as tf:
        for rel, full, is_dir in entries:
            if os.path.islink(full):
                raise ReleaseError('%s is a link: a release holds none' % full)
            info = tarfile.TarInfo(top + ('/' + rel if rel else ''))
            info.mtime, info.uid, info.gid, info.uname, info.gname = mtime, 0, 0, '', ''
            if is_dir:
                info.type, info.mode = tarfile.DIRTYPE, 0o755
                tf.addfile(info)
            else:
                info.size = os.path.getsize(full)
                info.mode = 0o755 if os.stat(full).st_mode & 0o111 else 0o644
                with open(full, 'rb') as f:
                    tf.addfile(info, f)


def sha256_of_file_record(path):
    with open(path + '.sha256') as f:
        return f.read().split()[0]


def linux_download_lines(name, digest):
    return [
        '## Linux', '',
        '1. `%s%s` below. Check it: `sha256sum %s%s` must print' % (name, LINUX_SUFFIX, name, LINUX_SUFFIX), '',
        '   ```', '   %s' % digest, '   ```', '',
        '2. Install what the build needs (Clang or GCC, CMake, Ninja, pkg-config, Python 3, the FFmpeg, X11/Wayland, OpenGL and '
        'audio development files). On Debian or Ubuntu:', '',
        '   ```', '   %s' % LINUX_APT, '   ```', '',
        '   The launcher names the packages for Fedora, Arch and openSUSE when one is missing.',
        '3. `tar xzf %s%s`, then run `ChampionsOfNorrath_Recomp/%s`, select your disc image, **Prepare the game**, **Play**.'
        % (name, LINUX_SUFFIX, LINUX_LAUNCHER), '',
        'Saves and settings are in `~/.local/share/con_recomp`.', '']


LINUX_APT = ('sudo apt install build-essential cmake ninja-build pkg-config python3 libavformat-dev libavcodec-dev '
             'libswresample-dev libswscale-dev libavutil-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev '
             'libxi-dev libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev libdecor-0-dev libegl-dev '
             'libgl-dev '
             'libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev')


CHANGELOG_HEADING = re.compile(r'^##[ \t]+\[?([^\]\s]+)\]?(.*)$', re.M)


def changelog_section(text, version):
    """The body of the "## [version] - date" section of a Keep a Changelog text (up to the next "## " heading), the
    link references removed, stripped; None when missing, empty, or the version is "Unreleased"."""
    if version.lower() == 'unreleased':
        return None
    text = text.replace('\r\n', '\n')
    heads = list(CHANGELOG_HEADING.finditer(text))
    for i, m in enumerate(heads):
        if m.group(1).lstrip('vV') != version:
            continue
        end = heads[i + 1].start() if i + 1 < len(heads) else len(text)
        body = re.sub(r'^\[[^\]]+\]:\s*\S+\s*$', '', text[m.end():end], flags=re.M).strip()
        return body if re.search(r'\w', body) else None
    return None


def verify_zip(path, top=TOP):
    """The zip audited as the release folder is (--verify-zip): names of the game's files or the build's folders, ELF
    and ISO9660 contents, the top folder, the files a release must have. Problems as a list of strings."""
    problems = []
    with zipfile.ZipFile(path) as zf:
        names = zf.namelist()
        tops = set(n.split('/', 1)[0] for n in names)
        if tops != {top}:
            problems.append('the zip\'s top folders are %s, expected %s only' % (sorted(tops), top))
        for info in zf.infolist():
            n = info.filename
            rel = n.split('/', 1)[1] if '/' in n else n
            if rel.replace('\\', '/').lower().startswith('source/ps2recomp/'):
                problems.append('%s: PS2Recomp in a BozoEngine release' % n)
            if n.endswith('/'):
                if game_name(rel):
                    problems.append('%s: a generated / game folder' % n)
                continue
            if game_name(rel) or (rel.lower().endswith(GAME_EXTENSIONS) and not allowed_extension(rel)):
                problems.append('%s: named like a file of the game' % n)
            with zf.open(info) as f:
                head = f.read(0x8006)
            if head[:4] == b'\x7fELF':
                problems.append('%s: an ELF file' % n)
            if len(head) >= 0x8006 and head[0x8001:0x8006] == b'CD001':
                problems.append('%s: an ISO9660 volume' % n)
        for need in ('CoN Launcher.exe', 'CoN Editor.exe', 'README.txt', 'CHANGELOG.md', RECOMPLAUNCHER_JSON, 'LICENSES/ChampionsOfNorrath_Recomp/LICENSE',
                     'LICENSES/BozoEngine/LICENSE', 'source/release.ini', 'kit/kit_manifest.json',
                     'kit/python/python.exe', 'source/scripts/con_build.py', 'source/BozoEngine/CMakeLists.txt',
                     'kit/deps/sdl3-src/CMakeLists.txt', 'kit/deps/imgui-src/imgui.cpp'):
            if '%s/%s' % (top, need) not in names:
                problems.append('%s/%s is missing' % (top, need))
    return problems


# kit/python3 (Linux): what recomplauncher.json's prepare runs after kit/python/python.exe, the system's python3.
LINUX_PYTHON3 = '''#!/bin/sh
# The system's Python 3, for recomplauncher.json's prepare (Windows: kit/python/python.exe).
exec python3 "$@"
'''

LINUX_REQUIRED = LINUX_PROGRAMS + ('README.txt', 'CHANGELOG.md', RECOMPLAUNCHER_JSON, 'kit/python3',
                  'LICENSES/ChampionsOfNorrath_Recomp/LICENSE',
                  'LICENSES/BozoEngine/LICENSE', 'source/release.ini', 'kit/kit_manifest.json',
                  'source/scripts/con_build.py', 'source/BozoEngine/CMakeLists.txt', 'kit/deps/sdl3-src/CMakeLists.txt',
                  'kit/deps/imgui-src/imgui.cpp')


def verify_tar(path, top=TOP):
    """The Linux release audited as verify_zip audits the zip: one top folder, only files and folders, no game file,
    no ELF but the launcher and the editor, the files a Linux release must have."""
    problems = []
    with tarfile.open(path) as tf:
        members = tf.getmembers()
        names = set()
        tops = set(m.name.split('/', 1)[0] for m in members)
        if tops != {top}:
            problems.append('the archive\'s top folders are %s, expected %s only' % (sorted(tops), top))
        for m in members:
            n = m.name
            rel = n.split('/', 1)[1] if '/' in n else ''
            names.add(rel)
            if not (m.isfile() or m.isdir()):
                problems.append('%s: not a file or a folder' % n)
                continue
            if n.startswith('/') or '..' in n.split('/'):
                problems.append('%s: an absolute or parent path' % n)
            if rel.lower().startswith('source/ps2recomp/'):
                problems.append('%s: PS2Recomp in a BozoEngine release' % n)
            if m.isdir():
                if rel and game_name(rel + '/'):
                    problems.append('%s: a generated / game folder' % n)
                continue
            if game_name(rel) or (rel.lower().endswith(GAME_EXTENSIONS) and not allowed_extension(rel)):
                problems.append('%s: named like a file of the game' % n)
            head = tf.extractfile(m).read(0x8006)
            if head[:4] == b'\x7fELF' and rel not in LINUX_PROGRAMS:
                problems.append('%s: an ELF file' % n)
            if len(head) >= 0x8006 and head[0x8001:0x8006] == b'CD001':
                problems.append('%s: an ISO9660 volume' % n)
        for need in LINUX_REQUIRED:
            if need not in names:
                problems.append('%s/%s is missing' % (top, need))
    return problems


def link_tree_file(src, dst):
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


LICENSES_README = """{name}: licences

ChampionsOfNorrath_Recomp\\LICENSE    ChampionsOfNorrath_Recomp's own code in source\\ (MIT)
BozoEngine\\LICENSE    BozoEngine, the recompiler and runtime in source\\BozoEngine (MIT)
kit\\                 the build kit's components: toolchain\\ (llvm-mingw's Clang and mingw-w64, CMake, Ninja),
                      ffmpeg\\, python\\
libraries\\            the libraries compiled into the game and the launcher (SDL3, Dear ImGui)
launcher-font-exo2\\   the launcher's font, Exo 2 (SIL Open Font License 1.1)
launcher-font-cinzel\\ the launcher's heading font, Cinzel (SIL Open Font License 1.1)
SOURCES.txt           where the source of every component is

Champions of Norrath is (c) Sony Online Entertainment. Nothing of the game is in this download.
"""

PLAYER_README = """Champions of Norrath - PC port ({name})
Based on The Bozos' port (boubou666 & Arzaroth), but a separate version: not made or supported by them.

[English]

What this is
  A native PC version of Champions of Norrath (PS2), built on your own PC from YOUR OWN disc.
  Nothing of the game is in this download: no game files, no code taken from the game.
  Requires Windows 10 version 1903 or newer (or Windows 11), a 64-bit CPU and OpenGL 3.3.
  You need a disc image of the USA release (SLUS-20565): a .iso of the whole dual-layer DVD, both layers.
  Discs of the other regions are not supported.

Before you start: check the download
  The release page gives the SHA-256 of {name}.zip. In PowerShell:
      Get-FileHash .\\{name}.zip
  The hash printed must be the same as on the release page (and in {name}.zip.sha256).

Install
  1. Unzip the whole zip anywhere you like, with about 15 GB free, for example into D:\\Games: that makes
     D:\\Games\\ChampionsOfNorrath_Recomp. Not in "Program Files" (the launcher writes the game next to itself).
     Keep the folders together: CoN Launcher.exe, source\\ and kit\\.
  2. Double-click "CoN Launcher.exe". It is not signed, so Windows may show
     "Windows protected your PC": click "More info", then "Run anyway".
  3. Click "Select your disc image..." and pick your disc image.
  4. Click "Prepare the game". It takes a while, once (compiling the game's code). You can stop it; it continues
     later. The game keeps your disc image as game\\disc.iso: a link when it is on the same drive, else a copy.
  5. Click "Play". The settings are in the game's own Options menu (main or pause menu).

Your saves and settings
  %APPDATA%\\CoN_Recomp (the launcher's Maintenance tab opens it). They stay when you update.

Your own items, abilities and classes
  "CoN Editor.exe", next to the launcher, makes them. The full guide (on the web):
  https://github.com/{repo}/blob/HEAD/docs/MODS.md

Updates
  The launcher tells you when a new version is out (Settings: turn that check off; it only asks GitHub
  for the latest version number). Download the new zip and unzip it where you unzipped this one
  (replace the files when Windows asks), then click "Rebuild now" in the launcher: only what changed
  is built again. Your saves stay.

Uninstall
  Delete this folder. Your saves and settings are in %APPDATA%\\CoN_Recomp: delete it too to remove everything.

Help
  https://github.com/{repo}/issues
  When preparing fails, the launcher's "Copy details" button copies what we need to know.

Licences and source code: LICENSES\\ (SOURCES.txt says where every source is). Our code is MIT, and so is
BozoEngine, the recompiler and runtime it is built on.
Champions of Norrath (c) Sony Online Entertainment, developed by Snowblind Studios.
An unofficial fan project, not affiliated with or endorsed by them.

[Français]

De quoi s'agit-il
  Une version PC native de Champions of Norrath (PS2), construite sur votre PC à partir de VOTRE PROPRE disque.
  Rien du jeu n'est dans ce téléchargement : aucun fichier du jeu, aucun code issu du jeu.
  Nécessite Windows 10 version 1903 ou ultérieure (ou Windows 11), un processeur 64 bits et OpenGL 3.3.
  Il vous faut une image disque de la version américaine (SLUS-20565) : un .iso du DVD double couche entier, les deux
  couches.
  Les disques des autres régions ne sont pas pris en charge.

Avant de commencer : vérifiez le téléchargement
  La page de la version donne le SHA-256 de {name}.zip. Dans PowerShell :
      Get-FileHash .\\{name}.zip
  L'empreinte affichée doit être la même que sur la page de la version (et dans {name}.zip.sha256).

Installation
  1. Décompressez tout le zip où vous voulez, avec environ 15 Go libres, par exemple dans D:\\Jeux : cela donne
     D:\\Jeux\\ChampionsOfNorrath_Recomp. Pas dans « Program Files » (le lanceur écrit le jeu à côté de lui).
     Gardez les dossiers ensemble : CoN Launcher.exe, source\\ et kit\\.
  2. Double-cliquez sur « CoN Launcher.exe ». Il n'est pas signé : si Windows affiche
     « Windows a protégé votre ordinateur », cliquez sur « Informations complémentaires », puis « Exécuter quand même ».
  3. Cliquez sur « Choisir votre image disque... » et choisissez votre image disque.
  4. Cliquez sur « Préparer le jeu ». Cela prend un moment, une seule fois (compilation du code du jeu). Vous pouvez
     l'arrêter ; la suite reprendra. Le jeu garde votre image disque en game\\disc.iso : un lien si elle est sur le même
     disque, sinon une copie.
  5. Cliquez sur « Jouer ». Les réglages sont dans le menu Options du jeu (menu principal ou pause).

Vos sauvegardes et réglages
  %APPDATA%\\CoN_Recomp (l'onglet Maintenance du lanceur l'ouvre). Ils restent lors d'une mise à jour.

Vos propres objets, capacités et classes
  Le programme « CoN Editor.exe » (en anglais), à côté du lanceur, sert à les créer. Le guide complet (en ligne) :
  https://github.com/{repo}/blob/HEAD/docs/MODS.md

Mises à jour
  Le lanceur vous prévient quand une nouvelle version sort (Réglages : désactivez cette vérification ; elle demande
  seulement à GitHub le numéro de la dernière version). Téléchargez le nouveau zip et décompressez-le au même endroit
  que celui-ci (remplacez les fichiers quand Windows le demande), puis cliquez sur « Reconstruire maintenant » dans le
  lanceur : seul ce qui a changé est refait. Vos sauvegardes restent.

Désinstallation
  Supprimez ce dossier. Vos sauvegardes et réglages sont dans %APPDATA%\\CoN_Recomp : supprimez-le aussi pour tout enlever.

Aide
  https://github.com/{repo}/issues
  Si la préparation échoue, le bouton « Copier les détails » du lanceur copie ce dont nous avons besoin.

Licences et code source : LICENSES\\ (SOURCES.txt indique où se trouve chaque source). Notre code est sous
licence MIT, tout comme BozoEngine, le recompilateur et le moteur sur lesquels il repose.
Champions of Norrath (c) Sony Online Entertainment, développé par Snowblind Studios.
Un projet de fans non officiel, ni affilié ni approuvé par eux.

Version {version}
"""

LINUX_LICENSES_README = """{name} (Linux): licences

ChampionsOfNorrath_Recomp/LICENSE   ChampionsOfNorrath_Recomp's own code in source/ (MIT)
BozoEngine/LICENSE              BozoEngine, the recompiler and runtime in source/BozoEngine (MIT)
libraries/                      the libraries compiled into the game and the launcher (SDL3, Dear ImGui), their
                                sources in kit/deps
launcher-font-exo2/             the launcher's font, Exo 2 (SIL Open Font License 1.1)
launcher-font-cinzel/           the launcher's heading font, Cinzel (SIL Open Font License 1.1)

kit/deps/prebuilt holds SDL3 already compiled, from those sources.
No GPL program is redistributed: the compiler, Python and FFmpeg are your system's.
Champions of Norrath is (c) Sony Online Entertainment. Nothing of the game is in this download.
"""

LINUX_README = """Champions of Norrath - PC port ({name}, Linux)
Based on The Bozos' port (boubou666 & Arzaroth), but a separate version: not made or supported by them.

What this is
  A native PC version of Champions of Norrath (PS2), built on your own PC from YOUR OWN disc.
  Nothing of the game is in this download: no game files, no code taken from the game.
  Requires a 64-bit Linux with X11 or Wayland and OpenGL 3.3.
  You need a disc image of the USA release (SLUS-20565): a .iso of the whole dual-layer DVD, both layers.
  Discs of the other regions are not supported.

Before you start: check the download
      sha256sum {archive}
  The hash printed must be the same as on the release page (and in {archive}.sha256).

What the build needs
  Clang or GCC (C++20), CMake 3.21 or newer, Ninja, pkg-config, Python 3, and the development files of FFmpeg, X11 or
  Wayland, OpenGL (EGL or GLX) and PipeWire, PulseAudio or ALSA. On Debian or Ubuntu:
      sudo apt install build-essential cmake ninja-build pkg-config python3 libavformat-dev libavcodec-dev \\
          libswresample-dev libswscale-dev libavutil-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev \\
          libxi-dev libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev libdecor-0-dev libegl-dev \\
          libgl-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libudev-dev
  On Fedora, Arch or openSUSE, "Prepare the game" names the packages to install when one is missing.
  The disc picker uses your desktop's file dialog (xdg-desktop-portal) or zenity.

Install
  1. tar xzf {archive} wherever you like, with about 15 GB free: that makes ChampionsOfNorrath_Recomp/.
     Keep the folders together: con-launcher, source/ and kit/.
  2. Run ChampionsOfNorrath_Recomp/con-launcher.
  3. Click "Select your disc image..." and pick your disc image.
  4. Click "Prepare the game". It takes a while, once (compiling the game's code). You can stop it; it continues
     later. The game keeps your disc image as game/disc.iso: a link when it is on the same drive, else a copy.
  5. Click "Play". The settings are in the game's own Options menu (main or pause menu).
  Without the launcher: python3 source/scripts/con_build.py --disc <your image> --out build --game game, then
  game/play_con.sh.

Your saves and settings
  ~/.local/share/con_recomp (the launcher's Maintenance tab opens it). They stay when you update.

Your own items, abilities and classes
  con-editor, next to the launcher, makes them. The full guide (on the web):
  https://github.com/{repo}/blob/HEAD/docs/MODS.md

Updates
  The launcher tells you when a new version is out, and its Update button installs it. Or extract the new archive
  where you extracted this one and click "Rebuild now": only what changed is built again. Your saves stay.

Uninstall
  Delete this folder, and ~/.local/share/con_recomp to remove your saves and settings too.

Help
  https://github.com/{repo}/issues
  When preparing fails, the launcher's "Copy details" button copies what we need to know.

Licences and source code: LICENSES/. Our code is MIT, and so is BozoEngine, the recompiler and runtime it is built on.
Champions of Norrath (c) Sony Online Entertainment, developed by Snowblind Studios.
An unofficial fan project, not affiliated with or endorsed by them.

Version {version}
"""


def main():
    ap = argparse.ArgumentParser(description='Makes the ChampionsOfNorrath_Recomp release zip (see the docstring).')
    ap.add_argument('--version', help='MAJOR.MINOR.PATCH[-pre] (default: the commit\'s tag, v stripped)')
    ap.add_argument('--commit', help='the commit to release (default HEAD); only committed files count')
    ap.add_argument('--out', help='the folder for the zips and the work (outside the repository)')
    ap.add_argument('--kit', help='an existing build kit to ship (default: assembled with make_build_kit.py)')
    ap.add_argument('--downloads', help='download cache: BozoEngine, the font, the Linux llvm-mingw, the toolchain sources (default <out>/downloads)')
    ap.add_argument('--font-dir', help='a folder with Exo2[wght].ttf, OFL.txt, Cinzel[wght].ttf and OFL-Cinzel.txt (default: downloaded, SHA-256 checked)')
    ap.add_argument('--with-sources', action='store_true', help='download the toolchain\'s source tarballs and write '
                    '<name>-sources.zip (with FFmpeg\'s LGPL source, attached to the release)')
    ap.add_argument('--publish', action='store_true', help='create a DRAFT GitHub release with gh (never published, '
                    'nothing pushed)')
    ap.add_argument('--dry-run', action='store_true', help='with --publish: print the gh command only')
    ap.add_argument('--publish-only', action='store_true', help='the draft from a release already made in --out (the '
                    'zips and RELEASE_NOTES.md of this version): the release workflow checks the zip in between')
    ap.add_argument('--keep-work', action='store_true', help='keep <out>/work (the launcher build)')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--allow-missing-changelog', action='store_true', help='a test build: a placeholder when '
                    'CHANGELOG.md has no section for the version (never for a real release)')
    ap.add_argument('--check-changelog', action='store_true', help='only print CHANGELOG.md\'s section for the version '
                    '(--version or the commit\'s tag) at the commit; exit 1 when it is missing')
    ap.add_argument('--verify-zip', metavar='ZIP', help='only audit a release zip or Linux .tar.gz (no game file, the '
                    'expected files)')
    ap.add_argument('--linux', action='store_true', help='the Linux release (<name>-linux.tar.gz) instead of the zip')
    args = ap.parse_args()
    try:
        if args.verify_zip:
            problems = (verify_tar if args.verify_zip.endswith('.tar.gz') else verify_zip)(args.verify_zip)
            if problems:
                raise ReleaseError('%s:\n  %s' % (args.verify_zip, '\n  '.join(problems[:40])))
            log('%s: no game file, the expected files present' % args.verify_zip)
            return
        if args.check_changelog:
            commit = git('rev-parse', '--verify', (args.commit or 'HEAD') + '^{commit}')
            version = args.version
            if not version:
                try:
                    tag = git('describe', '--tags', '--exact-match', commit)
                except ReleaseError:
                    raise ReleaseError('the commit has no tag: pass --version')
                version = tag[1:] if tag[:1] in 'vV' else tag
            try:
                text = git('show', '%s:CHANGELOG.md' % commit, binary=True).decode('utf-8')
            except ReleaseError:
                raise ReleaseError('%s has no CHANGELOG.md' % commit[:12])
            section = changelog_section(text, version)
            if not section:
                raise ReleaseError('CHANGELOG.md at %s has no section "## [%s]" with content' % (commit[:12], version))
            log(section)
            return
        if not args.out:
            ap.error('--out is needed')
        if args.publish_only:
            Release(args).publish_made()
            return
        (LinuxRelease if args.linux else Release)(args).main()
    except ReleaseError as e:
        sys.exit('make_release: %s' % e)


if __name__ == '__main__':
    main()
