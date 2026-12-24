#!/usr/bin/env python3
"""apply_update: installs a downloaded release over this one, for the launcher's Update button.

  python -I scripts/apply_update.py --zip <ChampionsOfNorrath_Recomp-x.y.z.zip> --sha256 <its .sha256 file> --version x.y.z
                                  --install <the release folder> [--keep-zip] [--restart <launcher> <its arguments>]
  python3 -I scripts/apply_update.py --zip <ChampionsOfNorrath_Recomp-x.y.z-linux.tar.gz> ...       (the Linux release)

Checks the zip's SHA-256 against the release's .sha256, checks every name in it (one top folder ChampionsOfNorrath_Recomp/, no
absolute or parent paths, nothing under build/, game/ or update/, the launcher and source/release.ini of the version
asked for), extracts the files that differ from the installed ones to <install>/update/staging, and only then moves them
over the release folder. A file in use (the kit's Python running this, when a release changes it; on Linux the launcher)
is renamed to <name>.con-old first, as Windows lets a running program's file be renamed but not replaced; those are listed
in update/old_files.txt for the launcher to delete at its next start. The player's own folders (build/, game/) and saves (%APPDATA%) are never
touched; con_build removes the source files a release no longer has (source/release_files.txt).

Prints one line per event for the launcher: "step <verify|extract|install|clean>", "progress <done> <total>" (bytes),
"done <version>", or "error <message>" (exit code 1).

With --restart (Windows) it runs in a window of its own, in plain words: the launcher has closed itself, so its exe is
replaced like any file, and is started again at the end. Rewriting every file and swapping a running program from a hidden
process is also what malware does, and Defender may take it for that.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import time
import zipfile

TOP = 'ChampionsOfNorrath_Recomp/'  # scripts/make_release.py's TOP
LAUNCHERS = {'zip': 'CoN Launcher.exe', 'tar': 'con-launcher'}
PROTECTED = ('build/', 'game/', 'update/')  # the player's build and game, and this update's own folder


class UpdateError(Exception):
    pass


STEPS = {'verify': 'Checking the download...', 'extract': 'Taking out the changed files...',
         'install': 'Installing them...', 'clean': 'Cleaning up...'}
in_window = False  # --restart: a person reads this, not the launcher


def say(*parts):
    if not in_window:
        print(*parts, flush=True)
    elif parts[0].startswith('step '):
        print(STEPS[parts[0][5:]], flush=True)
    elif parts[0] == 'done':
        print('Version %s is installed. The launcher opens again.' % parts[1], flush=True)
    elif parts[0] == 'error':
        print('\nThe update did not finish: %s' % parts[1], flush=True)


def sha256_of(path):
    h = hashlib.sha256()
    total = os.path.getsize(path)
    done = 0
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
            done += len(block)
            if done % (16 << 20) < (1 << 20):
                say('progress', done, total)
    return h.hexdigest()


def expected_sha256(path):
    with open(path, 'r', encoding='utf-8', errors='replace') as f:
        token = f.read().split()
    if not token or len(token[0]) != 64 or any(c not in '0123456789abcdefABCDEF' for c in token[0]):
        raise UpdateError('the .sha256 file does not hold a SHA-256')
    return token[0].lower()


class Archive:
    """A release's zip (Windows) or .tar.gz (Linux): its entries as (name, is_dir, size, mode), read the same way."""

    def __init__(self, path):
        if tarfile.is_tarfile(path):
            self.kind, self.tf = 'tar', tarfile.open(path, 'r:*')
            self.members = {}
            for m in self.tf.getmembers():
                if not (m.isfile() or m.isdir()):
                    raise UpdateError('unexpected entry in the archive: %r (a link or device)' % m.name)
                name = m.name + ('/' if m.isdir() and not m.name.endswith('/') else '')
                self.members[name] = m
        else:
            self.kind, self.zf = 'zip', zipfile.ZipFile(path)

    def entries(self):
        if self.kind == 'tar':
            return [(n, m.isdir(), m.size, m.mode) for n, m in self.members.items()]
        return [(i.filename, i.filename.endswith('/'), i.file_size, None) for i in self.zf.infolist()]

    def open(self, name):
        return self.tf.extractfile(self.members[name]) if self.kind == 'tar' else self.zf.open(name)

    def read(self, name):
        with self.open(name) as f:
            return f.read()

    def close(self):
        (self.tf if self.kind == 'tar' else self.zf).close()


def checked_names(archive, version):
    """The archive's file entries as (name, size, mode, path under the top folder), after checking every name."""
    files = []
    for name, is_dir, size, mode in archive.entries():
        if not name.startswith(TOP) or '\\' in name or ':' in name or name.startswith('/'):
            raise UpdateError('unexpected name in the zip: %r' % name)
        rel = name[len(TOP):]
        if any(part in ('..', '.') for part in rel.split('/')):
            raise UpdateError('unexpected name in the zip: %r' % name)
        if rel.startswith(PROTECTED) or rel.rstrip('/') in ('build', 'game', 'update'):
            raise UpdateError('the zip holds %r, a folder of the player\'s own' % name)
        if not is_dir:
            files.append((name, size, mode, rel))
    rels = {f[3] for f in files}
    if LAUNCHERS[archive.kind] not in rels or 'source/release.ini' not in rels:
        raise UpdateError('this is not a ChampionsOfNorrath_Recomp release (no launcher or source/release.ini)')
    stamp = archive.read(TOP + 'source/release.ini').decode('utf-8', 'replace')
    found = ''
    for line in stamp.splitlines():
        key, _, value = line.partition('=')
        if key.strip() == 'version':
            found = value.strip()
    if found != version:
        raise UpdateError('the zip is version %r, not %r' % (found, version))
    return files


def same_file(archive, name, size, path):
    """Whether the installed file already is the archive's: most of a release (the compiler, the libraries) never changes."""
    try:
        if os.path.getsize(path) != size:
            return False
        with archive.open(name) as a, open(path, 'rb') as b:
            while True:
                block = a.read(1 << 20)
                if block != b.read(1 << 20):
                    return False
                if not block:
                    return True
    except OSError:
        return False


def wait_until_closed(exe, wait=30):
    """Until the launcher that started this has ended: Windows refuses to open a running program's file for writing."""
    end = time.monotonic() + wait
    while os.path.exists(exe):
        try:
            with open(exe, 'r+b'):
                return
        except PermissionError:
            if time.monotonic() > end:
                raise UpdateError('the launcher is still open: close it, then update again')
            time.sleep(0.25)


def remove_tree(path):
    def onerror(func, p, _exc):
        os.chmod(p, 0o666)
        func(p)
    if os.path.isdir(path):
        shutil.rmtree(path, onerror=onerror)


def replace(src, dst, old_files, wait=15, aside_ok=True):
    """Moves src over dst; a dst in use is renamed aside first (<dst>.con-old, or .con-old2... if that one is too).
    An antivirus scan can hold the new file for a moment: tried again for <wait> seconds, then dst is put back, so a
    failed update never leaves the folder without its launcher. Without <aside_ok> dst is never renamed, only tried again."""
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    end = time.monotonic() + (0 if aside_ok else wait)
    while True:
        try:
            os.replace(src, dst)
            return
        except PermissionError as e:
            if time.monotonic() < end:
                time.sleep(0.25)
            elif aside_ok:
                break
            else:
                raise UpdateError('%s could not be replaced, the old one was kept: %s' % (os.path.basename(dst), e))
    for n in range(1, 100):
        aside = dst + ('.con-old' if n == 1 else '.con-old%d' % n)
        try:
            if os.path.exists(aside):
                os.remove(aside)
            os.rename(dst, aside)
            break
        except OSError:
            continue
    else:
        raise UpdateError('%s is in use and could not be set aside' % dst)
    end = time.monotonic() + wait
    while True:
        try:
            os.replace(src, dst)
            break
        except OSError as e:
            if isinstance(e, PermissionError) and time.monotonic() < end:
                time.sleep(0.25)
                continue
            os.rename(aside, dst)
            raise UpdateError('%s could not be replaced, the old one was kept (an antivirus may be blocking the new '
                              'one): %s' % (os.path.basename(dst), e))
    old_files.append(aside)


def restore_missing(old_files):
    """Puts back each file set aside whose new version is gone again (an antivirus removed it after the move)."""
    lost = []
    for aside in old_files:
        dst = aside[:aside.rindex('.con-old')]
        if not os.path.exists(dst):
            os.rename(aside, dst)
            lost.append(os.path.basename(dst))
    if lost:
        raise UpdateError('the new %s was removed right after it was installed, the old one was put back: look in your '
                          "antivirus's history" % ', '.join(lost))


def main():
    global in_window
    ap = argparse.ArgumentParser()
    ap.add_argument('--zip', required=True)
    ap.add_argument('--sha256', required=True)
    ap.add_argument('--version', required=True)
    ap.add_argument('--install', required=True)
    ap.add_argument('--keep-zip', action='store_true')
    ap.add_argument('--restart', nargs=argparse.REMAINDER, help='the launcher and its arguments; the last option')
    args = ap.parse_args()
    in_window = bool(args.restart)
    if in_window:
        print('Champions of Norrath: updating to version %s.\nPlease leave this window open.\n' % args.version, flush=True)
    install = os.path.abspath(args.install)
    work = os.path.join(install, 'update')
    staging = os.path.join(work, 'staging')

    say('step verify')
    want = expected_sha256(args.sha256)
    got = sha256_of(args.zip)
    if got != want:
        raise UpdateError('the download is damaged (SHA-256 %s, expected %s): try again' % (got, want))

    say('step extract')
    remove_tree(staging)
    archive = Archive(args.zip)
    try:
        files = [f for f in checked_names(archive, args.version)
                 if not same_file(archive, f[0], f[1], os.path.join(install, *f[3].split('/')))]
        total = sum(f[1] for f in files)
        if shutil.disk_usage(install).free < total + (256 << 20):
            raise UpdateError('not enough free space: %d MB needed' % ((total >> 20) + 256))
        done = 0
        for name, size, mode, rel in files:
            target = os.path.join(staging, *rel.split('/'))
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with archive.open(name) as src, open(target, 'wb') as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
            if mode is not None:
                os.chmod(target, 0o755 if mode & 0o111 else 0o644)
            done += size
            say('progress', done, total)
    finally:
        archive.close()

    # Everything is extracted and checked: only moves on the same disk from here.
    if args.restart:
        wait_until_closed(args.restart[0])
    say('step install')
    old_files = []
    # The version stamp last: an update that stops half way still has the old version, and is offered again.
    files.sort(key=lambda f: f[3] == 'source/release.ini')
    for n, (_name, _size, _mode, rel) in enumerate(files):
        replace(os.path.join(staging, *rel.split('/')), os.path.join(install, *rel.split('/')), old_files,
                aside_ok=not (in_window and rel == LAUNCHERS['zip']))
        if n % 200 == 0:
            say('progress', n, len(files))
    say('progress', len(files), len(files))
    restore_missing(old_files)
    if old_files:
        with open(os.path.join(work, 'old_files.txt'), 'a', encoding='utf-8') as f:
            f.write(''.join(path + '\n' for path in old_files))

    say('step clean')
    remove_tree(staging)
    if not args.keep_zip:
        for path in (args.zip, args.sha256):
            try:
                os.remove(path)
            except OSError:
                pass
    say('done', args.version)


def restart():
    """The launcher again, as it was started: the new one, or after an error the old one."""
    args = sys.argv[sys.argv.index('--restart') + 1:]
    if os.path.exists(args[0]):
        subprocess.Popen(args, cwd=os.path.dirname(args[0]))


if __name__ == '__main__':
    code = 0
    try:
        main()
    except (UpdateError, OSError, zipfile.BadZipFile, tarfile.TarError) as e:
        say('error', e)
        code = 1
        if in_window:
            input('Your game and saves were not touched. Press Enter to open the launcher again. ')
    if in_window:
        restart()
    sys.exit(code)
