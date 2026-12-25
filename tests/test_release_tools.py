"""The release tools (scripts/con_build.py, make_release.py, apply_update.py) without game data."""
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import time
import unittest
import zipfile
from contextlib import redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import apply_update
import make_release
import prebuild  # noqa: E402
import make_build_kit
import release_trim
import con_build

REQUIRED = (
    'CoN Launcher.exe', 'CoN Editor.exe', 'README.txt', 'CHANGELOG.md', 'recomplauncher.json', 'LICENSES/ChampionsOfNorrath_Recomp/LICENSE',
    'LICENSES/BozoEngine/LICENSE', 'source/release.ini', 'kit/kit_manifest.json',
    'kit/python/python.exe', 'source/scripts/con_build.py', 'source/BozoEngine/CMakeLists.txt',
    'kit/deps/sdl3-src/CMakeLists.txt', 'kit/deps/imgui-src/imgui.cpp',
)
ENGINE = Path(os.environ.get('BOZO_ENGINE_DIR') or ROOT / 'BozoEngine')


def release_zip(path, extra=()):
    with zipfile.ZipFile(path, 'w') as archive:
        for name in REQUIRED:
            archive.writestr('ChampionsOfNorrath_Recomp/' + name, b'fixture')
        for name, data in extra:
            archive.writestr(name, data)


class BuildTests(unittest.TestCase):
    def test_configure_starts_afresh_after_a_toolchain_change(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            cache = root / 'CMakeCache.txt'
            cache.write_text('CMAKE_HOME_DIRECTORY:INTERNAL=' + con_build.ROOT +
                             '\nBOZO_ENGINE_DIR:PATH=engine\nHAVE_XINPUT_H:INTERNAL=\n', encoding='utf-8')
            (root / 'CMakeFiles').mkdir()
            (root / 'CMakeFiles/old-check').write_bytes(b'failed check')
            stamp = root / '.con-toolchain-key'
            stamp.write_text('before', encoding='utf-8')
            build = con_build.Build.__new__(con_build.Build)
            build.cmake_build = folder
            build.disc_dir = folder
            build.args = SimpleNamespace(build_type='Release', debug_info='no')
            build.ffmpeg_root = folder
            build.kit = ''
            build.toolchain_key = lambda: 'after'
            build.tool = lambda name: name
            build.elf = lambda: str(root / 'own-elf')
            build.fetch_args = lambda: []
            commands = []

            def configure(command):
                self.assertFalse(cache.exists())
                self.assertFalse((root / 'CMakeFiles').exists())
                commands.append(command)
            build.run = configure
            build.step_configure()
            self.assertEqual(stamp.read_text(encoding='utf-8').strip(), 'after')
            self.assertIn('-DCON_WINDOW=ON', commands[0])
            self.assertIn('-DCON_GUI_SUBSYSTEM=ON', commands[0])
            self.assertIn('-DBOZO_FFMPEG_ROOT=' + folder.replace('\\', '/'), commands[0])

    def test_steams_overlay_stays_out_of_the_build(self):
        steam = '/s/ubuntu12_32/gameoverlayrenderer.so:/s/ubuntu12_64/gameoverlayrenderer.so'
        env = con_build.build_env({'A': '1', 'LD_PRELOAD': steam})
        self.assertEqual(env.get('LD_PRELOAD', ''), '')
        self.assertEqual(env['A'], '1')
        self.assertEqual(con_build.build_env({'LD_PRELOAD': steam + ':/opt/other.so'})['LD_PRELOAD'], '/opt/other.so')

    def test_prebuilt_libraries_only_for_a_players_build(self):
        with tempfile.TemporaryDirectory() as folder:
            build = con_build.Build.__new__(con_build.Build)
            build.kit = folder
            build.kit_unchanged = lambda: True
            build.args = SimpleNamespace(build_type='Release', debug_info='no')
            self.assertEqual(build.prebuilt(), '')
            path = Path(folder) / 'deps/prebuilt'
            path.mkdir(parents=True)
            self.assertEqual(build.prebuilt(), str(path))
            for other in (dict(build_type='Debug', debug_info='no'), dict(build_type='Release', debug_info='yes')):
                build.args = SimpleNamespace(**other)
                self.assertEqual(build.prebuilt(), '')

    def test_prebuilt_libraries_name_no_folder_of_the_release_machine(self):
        text = 'A "/w/kit/deps/sdl3-src/include;/w/kit/deps/sdl3-src"\nB "${CON_PREBUILT}/lib/libSDL3.a"\n'
        places = [('/w/kit', 'KIT'), ('/w/kit/deps/sdl3-src', '${CON_PREBUILT}/../sdl3-src')]
        self.assertEqual(prebuild.relocatable(text, places), 'A "${CON_PREBUILT}/../sdl3-src/include;'
                         '${CON_PREBUILT}/../sdl3-src"\nB "${CON_PREBUILT}/lib/libSDL3.a"\n')
        with self.assertRaises(ValueError):
            prebuild.relocatable('A "bozo;/home/x/libz.a"\n', places)

    def test_extract_takes_only_what_the_build_reads(self):
        build = con_build.Build.__new__(con_build.Build)
        build.state, build.disc_dir = {'boot': 'SLUS_205.65'}, ''
        wanted = [n for n in ('SLUS_205.65', 'SLES_123.45', 'BG/0MOD/LIBSD.IRX', 'BG/0MOD/SDRDRV.IRX', 'BG\\0MOD\\HELLO.IRX',
                              'BG/0MOD/MCMAN.IRX', 'LIBSD.IRX', 'BG/KELETHIN.GOB', 'SYSTEM.CNF')
                  if build.wanted(n)]
        self.assertEqual(wanted, ['SLUS_205.65', 'BG/0MOD/LIBSD.IRX', 'BG/0MOD/SDRDRV.IRX', 'BG\\0MOD\\HELLO.IRX'])

    def test_a_locked_game_exe_asks_the_player_to_close_the_game(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder) / 'game'
            game.mkdir()
            (game / 'norrath.exe').write_bytes(b'old')
            exe = Path(folder) / 'build' / 'norrath.exe'
            exe.parent.mkdir()
            exe.write_bytes(b'new')
            build = con_build.Build.__new__(con_build.Build)
            build.game = str(game)
            build.exe_path = lambda: str(exe)
            build.find_toolchain = lambda: folder
            build.args = SimpleNamespace(debug_info='yes')
            with patch.object(con_build.os, 'replace', side_effect=PermissionError('in use')):
                with self.assertRaises(con_build.BuildError) as caught:
                    build.step_stage()
            self.assertIn('norrath.exe is in use', str(caught.exception))
            self.assertIn('close Champions of Norrath', str(caught.exception))
            self.assertEqual((game / 'norrath.exe').read_bytes(), b'old')

    def built(self, folder, disc):
        """A finished build whose steps only write their outputs; ran: the steps that ran."""
        args = SimpleNamespace(out=folder, game=None, disc=str(disc), kit=None, no_kit=True, debug_info='yes',
                               toolchain=None, fetch_cache=None, redo=None, stop_after=None)
        build = con_build.Build(args)
        build.ran = []
        build.state.setdefault('boot', 'SLUS_205.65')
        build.key = lambda step: step
        for step in con_build.STEPS:
            def run(step=step):
                build.ran.append(step)
                for path in build.outputs(step):
                    Path(path).parent.mkdir(parents=True, exist_ok=True)
                    Path(path).write_bytes(step.encode())
            setattr(build, 'step_' + step, run)
        return build

    def run_built(self, folder, disc):
        build = self.built(folder, disc)
        with redirect_stdout(io.StringIO()) as printed, patch.object(con_build, 'linux_missing', lambda _t: []), \
                patch.object(con_build, 'clamp_future_mtimes', lambda _p: 0):
            code = build.main()
        return build, code, printed.getvalue()

    def test_a_missing_file_runs_its_step_again(self):
        with tempfile.TemporaryDirectory() as folder:
            build, code, _out = self.run_built(folder, 'player.iso')
            self.assertEqual((code, build.ran), (0, list(con_build.STEPS)))
            self.assertEqual(self.run_built(folder, 'player.iso')[0].ran, [])
            for step in ('extract', 'configure', 'compile', 'stage'):
                for path in build.outputs(step):
                    os.remove(path)
                    again = self.run_built(folder, 'player.iso')[0]
                    self.assertEqual(again.ran, list(con_build.STEPS)[con_build.STEPS.index(step):], path)
                    self.assertTrue(os.path.isfile(path), path)

    def test_a_full_disk_at_the_last_file_is_an_error_line(self):
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(con_build.Build, 'write_built_from', side_effect=OSError(28, 'No space left on device')):
                _build, code, out = self.run_built(folder, 'player.iso')
            self.assertEqual(code, 1)
            self.assertIn('ERROR stage', out)
            self.assertIn('No space left', out)

    def test_the_kept_disc_stands_in_for_a_moved_one(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.built(folder, Path(folder) / 'moved.iso')
            with self.assertRaises(con_build.BuildError):
                build.disc_input()
            kept = Path(build.game) / 'disc.iso'
            kept.parent.mkdir()
            kept.write_bytes(b'disc')
            self.assertEqual(build.disc_input(), str(kept))
            (Path(folder) / 'moved.iso').write_bytes(b'back')
            self.assertEqual(build.disc_input(), str(Path(folder) / 'moved.iso'))

    def test_an_incomplete_disc_is_refused(self):
        def disc(sectors, volumes):
            return SimpleNamespace(image=SimpleNamespace(size=sectors * 2048, sector_size=2048), volumes=volumes,
                                   entries=lambda: [SimpleNamespace(lba=10, size=2049)])
        con_build.check_complete(disc(12, [0, 1]), 'whole.iso')
        for bad in (disc(11, [0, 1]), disc(12, [0])):
            with self.assertRaises(con_build.BuildError) as caught:
                con_build.check_complete(bad, 'cut.iso')
            self.assertIn('cut.iso is incomplete', str(caught.exception))

    def test_source_cleanup_cannot_escape_the_installation(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'source'
            root.mkdir()
            outside = Path(folder) / 'outside'
            outside.mkdir()
            (outside / 'keep.txt').write_bytes(b'outside source')
            (root / 'release_files.txt').write_text('../outside/keep.txt\n', encoding='utf-8')
            with patch.object(con_build, 'ROOT', str(root)), self.assertRaises(con_build.BuildError):
                con_build.remove_stale_sources()
            self.assertEqual((outside / 'keep.txt').read_bytes(), b'outside source')

    def test_update_removes_files_a_release_dropped_and_keeps_player_data(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'source'
            root.mkdir()
            (root / 'release_files.txt').write_text('scripts/kept.py\n', encoding='utf-8')
            for name in ('scripts/kept.py', 'scripts/removed.py', 'custom/untouched.txt', 'game/save.dat'):
                file = root / name
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes(b'player data or source')
            with patch.object(con_build, 'ROOT', str(root)):
                con_build.remove_stale_sources()
            self.assertFalse((root / 'scripts/removed.py').exists())
            for name in ('scripts/kept.py', 'custom/untouched.txt', 'game/save.dat'):
                self.assertEqual((root / name).read_bytes(), b'player data or source')

    def test_update_never_follows_a_source_directory_link(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'source'
            external = Path(folder) / 'external'
            root.mkdir()
            external.mkdir()
            (root / 'scripts').mkdir()
            (root / 'release_files.txt').write_text('scripts/kept.py\n', encoding='utf-8')
            (external / 'keep.txt').write_bytes(b'outside source')
            if sys.platform == 'win32':
                import _winapi
                _winapi.CreateJunction(str(external), str(root / 'scripts/linked'))
            else:
                (root / 'scripts/linked').symlink_to(external, target_is_directory=True)
            with patch.object(con_build, 'ROOT', str(root)):
                con_build.remove_stale_sources()
            self.assertEqual((external / 'keep.txt').read_bytes(), b'outside source')
            self.assertTrue((root / 'scripts/linked').exists())

    def test_build_dates_future_files_back_to_now_once(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'source'
            external = Path(folder) / 'external'
            (root / 'runtime').mkdir(parents=True)
            external.mkdir()
            now = con_build.time.time() + 60
            future, past = now + 12 * 3600, now - 3600
            for path, when in ((root / 'CMakeLists.txt', future), (root / 'runtime/a.cpp', future),
                               (root / 'runtime/b.cpp', past), (external / 'keep.txt', future)):
                path.write_bytes(b'x')
                os.utime(path, (when, when))
            os.utime(root / 'runtime', (future, future))
            if sys.platform == 'win32':
                import _winapi
                _winapi.CreateJunction(str(external), str(root / 'linked'))
            else:
                (root / 'linked').symlink_to(external, target_is_directory=True)
            self.assertEqual(con_build.clamp_future_mtimes([str(root), str(root / 'runtime')], now), 3)
            for name in ('CMakeLists.txt', 'runtime/a.cpp', 'runtime'):
                self.assertEqual(os.stat(root / name).st_mtime, now)
            self.assertEqual(os.stat(root / 'runtime/b.cpp').st_mtime, past)
            self.assertEqual(os.stat(external / 'keep.txt').st_mtime, future)
            stamp = con_build.tree_stamp(str(root), con_build.SOURCE_EXTS)
            self.assertEqual(con_build.clamp_future_mtimes([str(root)], now), 0)
            self.assertEqual(con_build.tree_stamp(str(root), con_build.SOURCE_EXTS), stamp)

    @staticmethod
    def release_source(folder, files):
        root = Path(folder) / 'source'
        for name, data in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_bytes(data)
        (root / 'release_files.txt').write_text(''.join(n + '\n' for n in sorted(files)) + 'release_files.txt\n',
                                                encoding='utf-8')
        return root

    @staticmethod
    def date(root, ns):
        for p in root.rglob('*'):
            if p.is_file():
                os.utime(p, ns=(ns, ns))

    @staticmethod
    def settle(root, out, now, kit=None):
        with patch.object(con_build, 'ROOT', str(root)), redirect_stdout(io.StringIO()):
            con_build.settle_source_times(str(out), kit, now_ns=now)

    def test_update_over_a_newer_build_dates_changed_files_now_and_restores_the_others(self):
        built, commit, now = 1_800_000_000 * 10**9, 1_799_990_000 * 10**9, 1_800_100_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/same.cpp': b'same', 'runtime/fixed.cpp': b'old',
                                                'BozoEngine/.release': b'0.1.0', 'BozoEngine/runtime/gs.cpp': b'old'})
            kit = Path(folder) / 'kit'
            (kit / 'deps/sdl3-src').mkdir(parents=True)
            (kit / 'deps/sdl3-src/SDL.c').write_bytes(b'old')
            (kit / 'deps/imgui-src').mkdir()
            (kit / 'deps/imgui-src/imgui.cpp').write_bytes(b'same')
            self.date(root, built - 10**12)
            self.date(kit, built - 10**12)
            out = Path(folder) / 'work'
            out.mkdir()
            self.settle(root, out, built, str(kit))
            for name, data in (('runtime/fixed.cpp', b'new'), ('runtime/added.cpp', b'added'),
                               ('BozoEngine/.release', b'0.1.1'), ('BozoEngine/runtime/gs.cpp', b'new')):
                (root / name).write_bytes(data)
            with open(root / 'release_files.txt', 'a', encoding='utf-8') as f:
                f.write('runtime/added.cpp\n')
            (kit / 'deps/sdl3-src/SDL.c').write_bytes(b'new')
            self.date(root, commit)
            self.date(kit, commit)
            self.settle(root, out, now, str(kit))
            for p in (root / 'runtime/same.cpp', kit / 'deps/imgui-src/imgui.cpp'):
                self.assertEqual(p.stat().st_mtime_ns, built - 10**12)
            for name in ('runtime/fixed.cpp', 'runtime/added.cpp', 'BozoEngine/.release', 'BozoEngine/runtime/gs.cpp'):
                self.assertEqual((root / name).stat().st_mtime_ns, now)
            self.assertEqual((kit / 'deps/sdl3-src/SDL.c').stat().st_mtime_ns, now)
            record = json.loads((out / con_build.SOURCE_TIMES).read_text(encoding='utf-8'))
            self.assertIn('source/BozoEngine/runtime/gs.cpp', record)
            self.assertIn('deps/sdl3-src/SDL.c', record)
            self.settle(root, out, now + 10**9, str(kit))
            self.assertEqual(json.loads((out / con_build.SOURCE_TIMES).read_text(encoding='utf-8')), record)
            self.assertEqual((root / 'runtime/same.cpp').stat().st_mtime_ns, built - 10**12)
            self.assertEqual((root / 'runtime/fixed.cpp').stat().st_mtime_ns, now)

    def test_a_coarse_file_system_records_the_time_it_kept(self):
        commit, now = 1_799_990_000 * 10**9, 1_800_100_000 * 10**9 + 123_456_789
        utime = os.utime

        def coarse(path, ns):
            utime(path, ns=tuple(t - t % (2 * 10**9) for t in ns))
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/a.cpp': b'a'})
            self.date(root, commit)
            out = Path(folder) / 'work'
            (out / 'build').mkdir(parents=True)
            (out / 'build/build.ninja').write_bytes(b'')
            with patch.object(con_build.os, 'utime', coarse):
                self.settle(root, out, now)
                kept = (root / 'runtime/a.cpp').stat().st_mtime_ns
                with patch.object(con_build, 'sha1_file', side_effect=AssertionError('hashed again')):
                    self.settle(root, out, now + 10**9)
            self.assertEqual((root / 'runtime/a.cpp').stat().st_mtime_ns, kept)

    def test_a_corrupt_record_or_a_missing_file_is_not_an_error(self):
        commit, now = 1_799_990_000 * 10**9, 1_800_100_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/a.cpp': b'a', 'runtime/gone.cpp': b'g'})
            (root / 'runtime/gone.cpp').unlink()
            self.date(root, commit)
            out = Path(folder) / 'work'
            (out / 'build').mkdir(parents=True)
            (out / 'build/build.ninja').write_bytes(b'')
            (out / con_build.SOURCE_TIMES).write_text('{not json', encoding='utf-8')
            self.settle(root, out, now)
            self.assertEqual((root / 'runtime/a.cpp').stat().st_mtime_ns, now)
            record = json.loads((out / con_build.SOURCE_TIMES).read_text(encoding='utf-8'))
            self.assertNotIn('source/runtime/gone.cpp', record)

    def test_a_file_it_cannot_date_is_skipped(self):
        commit, now = 1_799_990_000 * 10**9, 1_800_100_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/a.cpp': b'a'})
            self.date(root, commit)
            out = Path(folder) / 'work'
            (out / 'build').mkdir(parents=True)
            (out / 'build/build.ninja').write_bytes(b'')
            with patch.object(con_build.os, 'utime', side_effect=PermissionError('not yours')):
                self.settle(root, out, now)
            self.assertEqual((root / 'runtime/a.cpp').stat().st_mtime_ns, commit)

    @unittest.skipIf(os.name == 'nt', 'symbolic links need privileges on Windows')
    def test_a_linked_file_is_not_followed(self):
        commit, now = 1_799_990_000 * 10**9, 1_800_100_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            outside = Path(folder) / 'outside.c'
            outside.write_bytes(b'x')
            os.utime(outside, ns=(commit, commit))
            root = self.release_source(folder, {'runtime/a.cpp': b'a'})
            kit = Path(folder) / 'kit'
            (kit / 'deps').mkdir(parents=True)
            (kit / 'deps/link.c').symlink_to(outside)
            out = Path(folder) / 'work'
            (out / 'build').mkdir(parents=True)
            (out / 'build/build.ninja').write_bytes(b'')
            self.settle(root, out, now, str(kit))
            self.assertEqual(outside.stat().st_mtime_ns, commit)

    def test_first_build_keeps_past_times_and_dates_future_ones_now(self):
        now = 1_800_000_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/a.cpp': b'a', 'CMakeLists.txt': b'project'})
            self.date(root, now - 10**12)
            os.utime(root / 'CMakeLists.txt', ns=(now + 3 * 3600 * 10**9,) * 2)
            out = Path(folder) / 'work'
            out.mkdir()
            self.settle(root, out, now)
            self.assertEqual((root / 'runtime/a.cpp').stat().st_mtime_ns, now - 10**12)
            self.assertEqual((root / 'CMakeLists.txt').stat().st_mtime_ns, now)

    def test_update_without_a_record_over_a_build_dates_everything_now(self):
        commit, now = 1_799_990_000 * 10**9, 1_800_100_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = self.release_source(folder, {'runtime/a.cpp': b'a'})
            self.date(root, commit)
            out = Path(folder) / 'work'
            (out / 'build').mkdir(parents=True)
            (out / 'build/build.ninja').write_bytes(b'')
            self.settle(root, out, now)
            self.assertEqual((root / 'runtime/a.cpp').stat().st_mtime_ns, now)

    def test_a_checkout_keeps_its_times(self):
        now = 1_800_000_000 * 10**9
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'source'
            root.mkdir()
            (root / 'CMakeLists.txt').write_bytes(b'project')
            os.utime(root / 'CMakeLists.txt', ns=(now - 10**12,) * 2)
            self.settle(root, Path(folder), now)
            self.assertEqual((root / 'CMakeLists.txt').stat().st_mtime_ns, now - 10**12)
            self.assertFalse((Path(folder) / con_build.SOURCE_TIMES).exists())

    def disc_folder(self, folder, name, data=b'elf'):
        (Path(folder) / name).write_bytes(data)
        build = con_build.Build.__new__(con_build.Build)
        build.args, build.state, build.disc_dir = SimpleNamespace(disc=folder), {}, str(Path(folder) / 'work')
        return build

    @staticmethod
    def releases_with(what, digest):
        return tuple(r._replace(sha1=digest) if what in (r.boot, r.what) else r for r in con_build.RELEASES)

    def test_verify_takes_the_usa_disc(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLUS_205.65')
            digest = con_build.hashlib.sha1(b'elf').hexdigest()
            releases = self.releases_with('SLUS_205.65', digest)
            with patch.object(con_build, 'RELEASES', releases), redirect_stdout(io.StringIO()):
                self.assertEqual(build.step_verify(), 'SLUS_205.65')
                self.assertEqual(build.state['elf_sha1'], digest)
                self.assertEqual(build.boot(), 'SLUS_205.65')
                self.assertEqual(build.elf(), str(Path(folder) / 'work' / 'SLUS_205.65'))
                self.assertEqual(build.release().what, 'USA disc (SLUS-20565)')

    def test_a_work_folder_verified_before_releases_had_a_sha1_builds_the_usa_disc(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLUS_205.65')
            build.state = {'boot': 'SLUS_205.65'}
            self.assertEqual(build.release().what, 'USA disc (SLUS-20565)')

    def test_check_answers_the_usa_disc_by_name(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'SLUS_205.65').write_bytes(b'elf')
            releases = self.releases_with('SLUS_205.65', con_build.hashlib.sha1(b'elf').hexdigest())
            with patch.object(con_build, 'RELEASES', releases), redirect_stdout(io.StringIO()) as printed:
                self.assertEqual(con_build.check_disc(folder), 0)
            self.assertIn('OK USA disc (SLUS-20565)', printed.getvalue())

    def test_extract_replaces_a_damaged_elf_of_the_same_size(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLUS_205.65', b'elf')
            work = Path(build.disc_dir)
            work.mkdir()
            (work / 'SLUS_205.65').write_bytes(b'bad')
            build.state = {'boot': 'SLUS_205.65', 'elf_sha1': con_build.hashlib.sha1(b'elf').hexdigest()}
            releases = self.releases_with('SLUS_205.65', con_build.hashlib.sha1(b'elf').hexdigest())
            with patch.object(con_build, 'RELEASES', releases), redirect_stdout(io.StringIO()):
                build.extract_files(folder)
            self.assertEqual((work / 'SLUS_205.65').read_bytes(), b'elf')

    def test_extract_copies_the_sound_modules_beside_the_elf(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLUS_205.65', b'elf')
            modules = Path(folder) / 'BG' / '0MOD'
            modules.mkdir(parents=True)
            for name in ('LIBSD.IRX', 'SDRDRV.IRX', 'HELLO.IRX', 'OTHER.IRX'):
                (modules / name).write_bytes(name.encode())
            build.state = {'boot': 'SLUS_205.65', 'elf_sha1': con_build.hashlib.sha1(b'elf').hexdigest()}
            releases = self.releases_with('SLUS_205.65', con_build.hashlib.sha1(b'elf').hexdigest())
            with patch.object(con_build, 'RELEASES', releases), redirect_stdout(io.StringIO()):
                build.extract_files(folder)
            work = Path(build.disc_dir)
            self.assertEqual(sorted(p.name for p in (work / 'BG' / '0MOD').iterdir()),
                             ['HELLO.IRX', 'LIBSD.IRX', 'SDRDRV.IRX'])
            self.assertEqual((work / 'SLUS_205.65').read_bytes(), b'elf')

    def test_verify_names_the_disc_a_damaged_copy_should_be(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLUS_205.65')
            with self.assertRaises(con_build.BuildError) as raised:
                build.step_verify()
            self.assertIn('SHA-1', str(raised.exception))
            self.assertIn('expected 89fc400cf533d3eacca4264c8c315ad30d9fd735', str(raised.exception))
            self.assertIn('USA disc (SLUS-20565)', str(raised.exception))

    def test_verify_refuses_another_release(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'SLES_123.45')
            with self.assertRaises(con_build.BuildError) as raised:
                build.step_verify()
            self.assertIn('boots SLES_123.45', str(raised.exception))
            self.assertIn('SLUS-20565', str(raised.exception))

    def test_the_windows_kits_prerecorded_cmake_checks_are_used_only_for_that_kit(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            kit = root / 'kit'
            for sub in ('toolchain/bin', 'deps', 'ffmpeg', 'cmake'):
                (kit / sub).mkdir(parents=True) if sub != 'cmake' else (root / sub).mkdir()
            manifest = {
                'kit_version': 3,
                'toolchain': {
                    'llvm_mingw': {'sha256': 'a' * 64}, 'cmake': {'sha256': 'b' * 64},
                    'ninja': {'sha256': 'c' * 64},
                },
                'deps': {'sdl3': {'sha256': 'd' * 64}, 'imgui': {'sha256': 'e' * 64}},
            }
            (kit / 'kit_manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
            stamp = con_build.kit_fingerprint(str(kit))
            self.assertRegex(stamp, r'^[0-9a-f]{40}$')
            preload = root / 'cmake' / 'win64-kit-checks.cmake'
            preload.write_text('# con-preload: %s\n' % stamp, encoding='utf-8')
            build = con_build.Build.__new__(con_build.Build)
            build.kit = str(kit)
            build.ffmpeg_root = str(kit / 'ffmpeg')
            build.args = SimpleNamespace(fetch_cache=str(kit / 'deps'))
            build.find_toolchain = lambda: str(kit / 'toolchain' / 'bin')
            with patch.object(con_build.os, 'name', 'nt'), patch.object(con_build, 'ROOT', str(root)):
                self.assertEqual(build.preload_args(), ['-C', str(preload)])
                build.find_toolchain = lambda: str(root / 'other-toolchain')
                self.assertEqual(build.preload_args(), [])
                build.find_toolchain = lambda: str(kit / 'toolchain' / 'bin')
                build.args.fetch_cache = str(root / 'other-cache')
                self.assertEqual(build.preload_args(), [])
            self.assertEqual(build.preload_args(), [])  # not Windows

    def test_a_work_folder_without_a_verify_record_builds_the_extracted_disc(self):
        with tempfile.TemporaryDirectory() as folder:
            build = self.disc_folder(folder, 'ignored')
            Path(build.disc_dir).mkdir()
            (Path(build.disc_dir) / 'SLUS_205.65').write_bytes(b'')
            self.assertEqual(build.boot(), 'SLUS_205.65')

    @unittest.skipUnless((ENGINE / 'tools/native_pack/ps2_disc.py').is_file(), 'no BozoEngine checkout')
    def test_check_refuses_a_file_that_is_not_a_disc(self):
        with tempfile.TemporaryDirectory() as folder:
            image = Path(folder) / 'zeros.iso'
            image.write_bytes(bytes(1 << 20))
            out = subprocess.run([sys.executable, '-I', str(ROOT / 'scripts/con_build.py'), '--engine', str(ENGINE),
                                  '--check', '--disc', str(image)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 universal_newlines=True)
            self.assertEqual(out.returncode, 1)
            self.assertIn('ERROR verify', out.stdout)
            self.assertIn('is not an ISO9660 disc image', out.stdout)


class ReleaseTests(unittest.TestCase):
    def test_source_export_drains_archive_padding_before_waiting(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            archive = base / 'source.tar'
            content = b'native source archive\n'
            with tarfile.open(archive, 'w') as tar:
                entry = tarfile.TarInfo('source.txt')
                entry.size = len(content)
                tar.addfile(entry, io.BytesIO(content))
            producer = base / 'producer.py'
            producer.write_text('import sys\nfrom pathlib import Path\n'
                                'sys.stdout.buffer.write(Path(sys.argv[1]).read_bytes())\n'
                                'sys.stdout.buffer.write(bytes(1048576))\n', encoding='utf-8')
            command = [sys.executable, str(producer), str(archive)]
            code = ('import sys; sys.path.insert(0, %r); import make_release; '
                    'make_release.extract_tar_stream(%r, %r, %r)' %
                    (str(ROOT / 'scripts'), command, str(base / 'out'), folder))
            subprocess.run([sys.executable, '-c', code], check=True, timeout=15)
            self.assertEqual((base / 'out/source.txt').read_bytes(), content)

    def test_release_zip_has_one_folder_and_the_files_a_release_needs(self):
        with tempfile.TemporaryDirectory() as folder:
            good = Path(folder) / 'good.zip'
            release_zip(good)
            self.assertEqual(make_release.verify_zip(good), [])
            other = Path(folder) / 'other.zip'
            release_zip(other, [('ChampionsOfNorrath_Recomp-0.1.0-bozo/README.txt', b'x')])
            self.assertTrue(any('top folders' in p for p in make_release.verify_zip(other)))

    def test_release_rejects_game_files(self):
        with tempfile.TemporaryDirectory() as folder:
            cases = [('ChampionsOfNorrath_Recomp/source/hidden.dat', b'\x7fELF' + b'\0' * 100, 'an ELF file'),
                     ('ChampionsOfNorrath_Recomp/game/SLUS_205.65', b'x', 'named like a file of the game'),
                     ('ChampionsOfNorrath_Recomp/source/SLES_123.45', b'x', 'named like a file of the game'),
                     ('ChampionsOfNorrath_Recomp/source/BG/KELETHIN.GOB', b'x', 'named like a file of the game'),
                     ('ChampionsOfNorrath_Recomp/source/PS2Recomp/runtime.cpp', b'x', 'PS2Recomp')]
            for name, data, problem in cases:
                path = Path(folder) / 'bad.zip'
                release_zip(path, [(name, data)])
                self.assertTrue(any(problem in p for p in make_release.verify_zip(path)), name)

    def test_update_refuses_a_zip_of_another_layout(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'other.zip'
            with zipfile.ZipFile(path, 'w') as archive:
                archive.writestr('TMB_Recomp_Bozo/CoN Launcher.exe', b'x')
            archive = apply_update.Archive(str(path))
            with self.assertRaises(apply_update.UpdateError):
                apply_update.checked_names(archive, '0.1.0')
            archive.close()

    def linux_release(self, folder, extra=()):
        stage = Path(folder) / 'stage'
        for name in make_release.LINUX_REQUIRED:
            file = stage / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b'\x7fELF program' if name in make_release.LINUX_PROGRAMS else b'version = 0.1.1\n')
        for name in make_release.LINUX_PROGRAMS:
            (stage / name).chmod(0o755)
        for name, data in extra:
            (stage / name).parent.mkdir(parents=True, exist_ok=True)
            (stage / name).write_bytes(data)
        path = Path(folder) / 'ChampionsOfNorrath_Recomp-0.1.1-linux.tar.gz'
        make_release.tar_dir(str(stage), str(path), 'ChampionsOfNorrath_Recomp', 1700000000)
        return path

    def test_linux_release_has_one_folder_the_launcher_and_no_other_elf(self):
        with tempfile.TemporaryDirectory() as folder:
            good = self.linux_release(folder)
            self.assertEqual(make_release.verify_tar(str(good)), [])
            with tarfile.open(good) as tf:
                if sys.platform != 'win32':
                    self.assertEqual(tf.getmember('ChampionsOfNorrath_Recomp/con-launcher').mode, 0o755)
                self.assertEqual(tf.getmember('ChampionsOfNorrath_Recomp/README.txt').mode, 0o644)
            bad = self.linux_release(folder, [('source/tool', b'\x7fELF other'), ('game/SLUS_205.65', b'x')])
            problems = make_release.verify_tar(str(bad))
            self.assertTrue(any('source/tool: an ELF file' in p for p in problems), problems)
            self.assertTrue(any('SLUS_205.65' in p for p in problems), problems)

    def test_linux_release_is_reproducible(self):
        with tempfile.TemporaryDirectory() as a, tempfile.TemporaryDirectory() as b:
            self.assertEqual(self.linux_release(a).read_bytes(), self.linux_release(b).read_bytes())

    def test_update_installs_a_linux_release_with_its_launcher_executable(self):
        with tempfile.TemporaryDirectory() as folder:
            path = self.linux_release(folder)
            make_release.write_sha256(str(path))
            install = Path(folder) / 'install'
            (install / 'game').mkdir(parents=True)
            (install / 'game/keep.txt').write_bytes(b'player')
            out = subprocess.run([sys.executable, '-I', str(ROOT / 'scripts/apply_update.py'), '--zip', str(path),
                                  '--sha256', str(path) + '.sha256', '--version', '0.1.1', '--install', str(install),
                                  '--keep-zip'], stdout=subprocess.PIPE, universal_newlines=True)
            self.assertEqual(out.returncode, 0, out.stdout)
            self.assertIn('done 0.1.1', out.stdout)
            for name in make_release.LINUX_PROGRAMS:
                self.assertTrue(os.access(install / name, os.X_OK) or sys.platform == 'win32')
            self.assertEqual((install / 'game/keep.txt').read_bytes(), b'player')

    @unittest.skipIf(os.name == 'nt', 'the stand-in launcher is a shell script')
    def test_update_leaves_unchanged_files_alone_and_opens_the_launcher_again(self):
        with tempfile.TemporaryDirectory() as folder:
            path = self.linux_release(folder, [('kit/same.txt', b'same'), ('kit/other.txt', b'new!')])
            make_release.write_sha256(str(path))
            install = Path(folder) / 'install'
            (install / 'kit').mkdir(parents=True)
            (install / 'kit/same.txt').write_bytes(b'same')
            (install / 'kit/other.txt').write_bytes(b'old!')
            before = (install / 'kit/same.txt').stat()
            again = Path(folder) / 'launcher'
            again.write_text('#!/bin/sh\nprintf %s "$2" > "$1"\n', encoding='utf-8')
            again.chmod(0o755)
            out = subprocess.run([sys.executable, '-I', str(ROOT / 'scripts/apply_update.py'), '--zip', str(path),
                                  '--sha256', str(path) + '.sha256', '--version', '0.1.1', '--install', str(install),
                                  '--restart', str(again), str(Path(folder) / 'opened'), '--an-option'], timeout=20,
                                 stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, universal_newlines=True)
            self.assertEqual(out.returncode, 0, out.stdout)
            after = (install / 'kit/same.txt').stat()
            self.assertEqual((before.st_ino, before.st_mtime_ns), (after.st_ino, after.st_mtime_ns))
            self.assertEqual((install / 'kit/other.txt').read_bytes(), b'new!')
            for _ in range(100):
                if (Path(folder) / 'opened').exists() and (Path(folder) / 'opened').read_text():
                    break
                time.sleep(0.05)
            self.assertEqual((Path(folder) / 'opened').read_text(), '--an-option')

    def test_no_private_server_in_player_files(self):
        # The packages are public: the owner's own server and relay stay out of everything they are made from.
        files = [ROOT / 'README.md', ROOT / 'CHANGELOG.md']
        for folder in ('runtime', 'bozo', 'launcher', 'cmake', 'recomp', 'tools'):
            files += [f for f in (ROOT / folder).rglob('*') if f.is_file() and f.suffix not in ('.pyc', '.ico')]
        named = [str(f) for f in files if re.search(rb'\w\.(duckdns|ddns|no-ip|dynu)\.\w', f.read_bytes())]
        self.assertEqual(named, [])

    def test_update_never_renames_the_launcher(self):
        with tempfile.TemporaryDirectory() as folder:
            new, exe = Path(folder) / 'new', Path(folder) / 'CoN Launcher.exe'
            new.write_bytes(b'new')
            exe.write_bytes(b'old')
            with patch.object(apply_update.os, 'replace', side_effect=PermissionError('busy')):
                with self.assertRaises(apply_update.UpdateError):
                    apply_update.replace(str(new), str(exe), [], wait=0, aside_ok=False)
            self.assertEqual((exe.read_bytes(), len(os.listdir(folder))), (b'old', 2))

    def test_update_waits_for_the_launcher_to_close(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'CoN Launcher.exe'
            exe.write_bytes(b'x')
            busy = [PermissionError('running')] * 3

            def opened(*args):
                if busy:
                    raise busy.pop()
                return open(*args)
            with patch.object(apply_update, 'open', opened, create=True), patch.object(apply_update.time, 'sleep'):
                apply_update.wait_until_closed(str(exe))
                self.assertEqual(busy, [])
                busy.append(PermissionError('running'))
                with self.assertRaises(apply_update.UpdateError):
                    apply_update.wait_until_closed(str(exe), wait=-1)

    def update_with_a_launcher_in_use(self, folder, src_errors):
        """apply_update.replace with a running launcher (the first move is refused) and src_errors after it."""
        src, dst = Path(folder) / 'new.exe', Path(folder) / 'CoN Launcher.exe'
        src.write_bytes(b'new')
        dst.write_bytes(b'old')
        errors, real, old_files = [PermissionError('in use')] + src_errors, os.replace, []

        def move(a, b):
            if errors:
                raise errors.pop(0)
            real(a, b)
        with patch.object(apply_update.os, 'replace', move), patch.object(apply_update.time, 'sleep'):
            try:
                apply_update.replace(str(src), str(dst), old_files)
            finally:
                self.found = dst.read_bytes()  # missing: the launcher was lost
        return old_files

    def test_update_waits_for_a_scan_of_the_new_launcher(self):
        with tempfile.TemporaryDirectory() as folder:
            old_files = self.update_with_a_launcher_in_use(folder, [PermissionError('scanned')] * 3)
            self.assertEqual((self.found, len(old_files)), (b'new', 1))

    def test_update_puts_the_old_launcher_back_when_the_new_one_is_blocked(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(apply_update.UpdateError):
                self.update_with_a_launcher_in_use(folder, [FileNotFoundError('quarantined')])
            self.assertEqual(self.found, b'old')

    def test_update_puts_the_old_launcher_back_when_the_new_one_is_removed_later(self):
        with tempfile.TemporaryDirectory() as folder:
            old_files = self.update_with_a_launcher_in_use(folder, [])
            dst = Path(folder) / 'CoN Launcher.exe'
            dst.unlink()
            with self.assertRaises(apply_update.UpdateError):
                apply_update.restore_missing(old_files)
            self.assertEqual(dst.read_bytes(), b'old')

    def test_update_refuses_a_link_in_a_linux_release(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'linked.tar.gz'
            with tarfile.open(path, 'w:gz') as tf:
                link = tarfile.TarInfo('ChampionsOfNorrath_Recomp/source/escape')
                link.type, link.linkname = tarfile.SYMTYPE, '/etc'
                tf.addfile(link)
            with self.assertRaises(apply_update.UpdateError):
                apply_update.Archive(str(path))


class LinuxBuildTests(unittest.TestCase):
    @unittest.skipIf(os.name == 'nt', 'Linux compiler selection')
    def test_linux_prefers_clang_and_falls_back_to_gcc(self):
        with tempfile.TemporaryDirectory() as folder:
            toolchain = Path(folder)
            for name in ('cmake', 'ninja', 'clang', 'clang++', 'gcc', 'g++'):
                (toolchain / name).write_bytes(b'')
            old = con_build.CC, con_build.CXX
            try:
                for expected, drop in ((('clang', 'clang++'), ()), (('gcc', 'g++'), ('clang', 'clang++'))):
                    for name in drop:
                        (toolchain / name).unlink()
                    build = con_build.Build.__new__(con_build.Build)
                    build.toolchain_bin = None
                    build.args = SimpleNamespace(toolchain=str(toolchain))
                    build.env = dict(os.environ)
                    self.assertEqual(build.find_toolchain(), folder)
                    self.assertEqual((con_build.CC, con_build.CXX), expected)
            finally:
                con_build.CC, con_build.CXX = old

    def test_missing_tools_are_named_with_the_distribution_command(self):
        with patch.object(con_build.shutil, 'which', lambda name, **_k: None if name == 'ninja' else '/usr/bin/' + name), \
                patch.object(con_build.subprocess, 'run', lambda cmd, **_k: SimpleNamespace(
                    returncode=1 if cmd[-1] in ('libswscale', 'x11', 'wayland-client') else 0)):
            missing = con_build.linux_missing()
        self.assertEqual(missing, ['ninja', 'FFmpeg (libswscale)', 'X11 or Wayland (x11 or wayland-client)'])
        with patch.object(con_build, 'linux_family', lambda: 'fedora'):
            self.assertIn('sudo dnf install', con_build.linux_missing_message(missing))
        with patch.object(con_build, 'linux_family', lambda: None):
            self.assertIn('sudo apt install', con_build.linux_missing_message(missing))

    def test_a_linux_kit_gives_the_libraries_sources_and_keeps_the_system_toolchain(self):
        with tempfile.TemporaryDirectory() as folder:
            kit = Path(folder) / 'kit'
            (kit / 'deps').mkdir(parents=True)
            (kit / 'kit_manifest.json').write_text('{"platform": "linux"}')
            args = SimpleNamespace(out=str(Path(folder) / 'out'), game=None, toolchain=None, fetch_cache=None,
                                   debug_info=None, kit=str(kit), no_kit=False)
            build = con_build.Build(args)
            self.assertEqual(build.kit, str(kit))
            self.assertIsNone(args.toolchain)
            self.assertIsNone(build.ffmpeg_root)
            self.assertEqual(args.fetch_cache, str(kit / 'deps'))


class RecompLauncherTests(unittest.TestCase):
    """recomplauncher.json (RecompLauncher's manifest, recomplauncher.com/sdk) and what it runs. Adapted from
    DC_Recomp's (TheBozos/DC_Recomp#67)."""

    def manifest(self):
        return json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))

    def test_progress_lines_follow_the_steps(self):
        self.assertEqual(con_build.progress_line(('PROGRESS', 'verify', '1/7', 'Checking the disc')),
                         'progress 0.000 Checking the disc')
        before = sum(con_build.STEP_WEIGHTS[s] for s in con_build.STEPS[:con_build.STEPS.index('compile')])
        half = (before + con_build.STEP_WEIGHTS['compile'] / 2) / sum(con_build.STEP_WEIGHTS.values())
        self.assertEqual(con_build.progress_line(('PERCENT', 'compile', 50)),
                         'progress %.3f Compiling (this takes a while) (50%%)' % half)
        for other in (('SKIP', 'verify', '1/7'), ('DONE', 'stage', '7/7', 1.0), ('INFO', 'total', '1 s'),
                      ('ERROR', 'compile', 'x')):
            self.assertIsNone(con_build.progress_line(other))
        self.assertEqual(set(con_build.STEP_WEIGHTS), set(con_build.STEPS))
        shares = []
        for step in con_build.STEPS:
            for parts in (('PROGRESS', step, '', ''), ('PERCENT', step, 37), ('PERCENT', step, 100)):
                shares.append(float(con_build.progress_line(parts).split()[1]))
        self.assertEqual(shares, sorted(shares))
        self.assertTrue(0 <= shares[0] and shares[-1] < 1)

    def test_the_weights_are_the_launchers(self):
        text = (ROOT / 'launcher' / 'src' / 'build_model.cpp').read_text(encoding='utf-8')
        launcher = {k: int(v) for k, v in re.findall(r'\{"([a-z]+)", (\d+)\}', text)}
        self.assertEqual(con_build.STEP_WEIGHTS, launcher)

    def test_a_missing_disc_says_why_and_an_earlier_build_keeps_one(self):
        with tempfile.TemporaryDirectory() as folder:
            def run(*extra):
                return subprocess.run([sys.executable, '-I', '-X', 'utf8', str(ROOT / 'scripts' / 'con_build.py'),
                                       '--out', str(Path(folder) / 'build'), '--game', str(Path(folder) / 'game')]
                                      + list(extra), capture_output=True, text=True, encoding='utf-8')
            r = run('--progress-lines')
            self.assertEqual(r.returncode, 1)
            self.assertIn('ERROR verify no disc image given', r.stdout.strip().splitlines()[-1])

    @unittest.skipUnless((ENGINE / 'tools/native_pack/ps2_disc.py').is_file(), 'no BozoEngine checkout')
    def test_the_disc_kept_by_an_earlier_build_is_the_default(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'game').mkdir()
            (Path(folder) / 'game' / 'disc.iso').write_bytes(b'\0' * 65536)
            r = subprocess.run([sys.executable, '-I', '-X', 'utf8', str(ROOT / 'scripts' / 'con_build.py'), '--engine',
                                str(ENGINE), '--out', str(Path(folder) / 'build'), '--game', str(Path(folder) / 'game'),
                                '--check'], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(r.returncode, 1)
            self.assertIn('ERROR verify', r.stdout)
            self.assertNotIn('no disc image given', r.stdout)

    def test_manifest_runs_what_the_release_ships(self):
        m = self.manifest()
        self.assertEqual(m['format'], 1)
        disc = m['inputs'][0]
        self.assertEqual(disc['id'], 'game')
        serials = {re.search(r'[A-Z]{4}-\d{5}', r.what).group() for r in con_build.RELEASES}
        self.assertEqual(set(disc['check']['ids']), serials)
        prepare, start = m['prepare'], m['start']
        self.assertEqual(prepare['program'], ['kit/python/python.exe', 'kit/python3'])
        self.assertIn('kit/python/python.exe', REQUIRED)
        self.assertIn('kit/python3', make_release.LINUX_REQUIRED)
        self.assertIn('{install}/source/scripts/con_build.py', prepare['args'])
        self.assertIn('source/scripts/con_build.py', REQUIRED)
        # The disc as one argument: RecompLauncher leaves it out when the player's copy is gone (keeps_copy).
        self.assertTrue(prepare['keeps_copy'])
        self.assertEqual([a for a in prepare['args'] if '{input:game}' in a], ['--disc={input:game}'])
        help_text = subprocess.run([sys.executable, '-I', str(ROOT / 'scripts' / 'con_build.py'), '--help'],
                                   capture_output=True, text=True, check=True).stdout
        for flag in (a.split('=', 1)[0] for a in prepare['args'] if a.startswith('--')):
            self.assertIn(flag, help_text)
        self.assertIn('--progress-lines', prepare['args'])
        self.assertEqual(prepare['done'], ['{install}/game/built_from.ini'])
        # The folder the build stages into, the game's names (norrath.exe on Windows) and the ELF in it.
        self.assertEqual(prepare['args'][prepare['args'].index('--game') + 1], '{install}/game')
        self.assertEqual(start['program'], ['game/norrath.exe', 'game/con'])
        self.assertIn(con_build.GAME_EXE + con_build.EXE, ('norrath.exe', 'con'))
        self.assertEqual(start['args'], ['--elf', '{install}/game/' + con_build.RELEASES[0].boot, '--iso',
                                         '{install}/game/disc.iso'])
        # Everything the game writes (cards, settings, logs, save states) in RecompLauncher's {data}.
        self.assertEqual(start['env'], {'PS2X_USER_DIR': '{data}'})
        self.assertEqual(m['saves'], ['{data}/mc0', '{data}/mc1'])

    def test_settings_are_keys_the_game_reads(self):
        m = self.manifest()
        files = {c.get('id', 'video'): c['file'][0]['path'] for c in m['config']}
        self.assertEqual(files, {'video': '{data}/video.ini'})
        video_source = ENGINE / 'runtime' / 'app' / 'video_settings.cpp'
        video_keys = (set(re.findall(r'name == "([a-z_]+)"', video_source.read_text(encoding='utf-8')))
                      if video_source.is_file() else None)
        written = {'video': video_keys}
        ids = [s['id'] for s in m['settings']]
        self.assertEqual(len(ids), len(set(ids)))
        for setting in m['settings']:
            keys = set(setting['defaults'])
            for choice in setting['choices']:
                self.assertEqual(set(choice['set']), keys, setting['id'])
            for key in keys:
                section, name = key.split('/')
                self.assertEqual(section, setting.get('in', 'video'), setting['id'])
                if written[section] is not None:
                    self.assertIn(name, written[section])
            values = [c['set'][k] for c in setting['choices'] for k in keys]
            self.assertEqual(len(values), len(set(values)), setting['id'])
            self.assertIn(setting['defaults'], [c['set'] for c in setting['choices']], setting['id'])

    def test_exit_codes_explain_what_the_game_returns(self):
        # con returns 0 on a quit, 1 on a FAULT end, 2 when its files are missing, 3 when the window or OpenGL fails.
        codes = self.manifest()['exit_codes']
        self.assertEqual(set(codes), {'0', '1', '2', '3'})
        self.assertEqual(codes['0'], 'ok')
        for code, message in codes.items():
            self.assertTrue(code.isdigit())
            self.assertTrue(message.strip())

    def test_release_zip_carries_the_manifest_at_its_top(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'no_manifest.zip'
            with zipfile.ZipFile(path, 'w') as archive:
                for name in REQUIRED:
                    if name != 'recomplauncher.json':
                        archive.writestr('ChampionsOfNorrath_Recomp/' + name, b'fixture')
            self.assertIn('ChampionsOfNorrath_Recomp/recomplauncher.json is missing', make_release.verify_zip(str(path)))


if __name__ == '__main__':
    unittest.main()


class KitToolchainTests(unittest.TestCase):
    def test_prune_keeps_the_x86_64_compiler_and_drops_the_rest(self):
        keep = ('bin/clang-23.exe', 'bin/x86_64-w64-mingw32-clang++.exe', 'bin/ld.lld.exe', 'bin/libc++.dll',
                'bin/libLLVM-23.dll', 'bin/x86_64-w64-windows-gnu.cfg', 'include/stdio.h',
                'lib/clang/23/include/stddef.h', 'lib/clang/23/lib/windows/libclang_rt.builtins-x86_64.a',
                'x86_64-w64-mingw32/lib/libucrt.a', 'x86_64-w64-mingw32/include/windows.h', 'LICENSE.TXT')
        drop = ('bin/aarch64-w64-mingw32-clang.exe', 'bin/lldb.exe', 'bin/clangd.exe', 'include/foo.idl',
                'lib/clang/23/lib/windows/libclang_rt.builtins-aarch64.a', 'aarch64-w64-mingw32/lib/libucrt.a',
                'x86_64-w64-mingw32/bin/libwinpthread-1.dll', 'x86_64-w64-mingw32/lib/libmsvcr100.a',
                'share/doc/x.txt', 'README.md')
        for rel in keep:
            self.assertFalse(make_build_kit.prune(rel), rel)
        for rel in drop:
            self.assertTrue(make_build_kit.prune(rel), rel)

    def test_kit_pins_are_pinned_with_a_hash(self):
        for pin in (make_build_kit.LLVM_MINGW, make_build_kit.LLVM_MINGW_LINUX, make_build_kit.CMAKE,
                    make_build_kit.NINJA):
            self.assertRegex(pin['sha256'], r'^[0-9a-f]{64}$')
            self.assertTrue(pin['url'].startswith('https://github.com/'))


class ReleaseTrimTests(unittest.TestCase):
    """What a release leaves out: the player's build only (scripts/release_trim.py)."""

    def test_the_keep_rules_keep_what_a_release_must_have(self):
        for rel in ('kit_manifest.json', 'python/python.exe', 'python/python314.dll',
                    'python/python314.zip', 'deps/sdl3-src/CMakeLists.txt', 'deps/sdl3-src/LICENSE.txt',
                    'deps/imgui-src/imgui.cpp', 'deps/imgui-src/backends/imgui_impl_sdl3.cpp',
                    'toolchain/bin/clang-23.exe', 'toolchain/bin/cmake.exe', 'toolchain/bin/ninja.exe',
                    'toolchain/bin/x86_64-w64-mingw32-clang++.exe',
                    'toolchain/share/cmake-4.5/Modules/FindPython3.cmake',
                    'toolchain/share/cmake-4.5/Modules/FindPython/Support.cmake',
                    'toolchain/lib/clang/23/lib/windows/libclang_rt.builtins-x86_64.a',
                    'toolchain/lib/clang/23/include/stddef.h',
                    'toolchain/x86_64-w64-mingw32/lib/libkernel32.a',
                    'toolchain/x86_64-w64-mingw32/lib/crt2.o',
                    'ffmpeg/lib/libavcodec.a', 'ffmpeg/include/libavutil/avutil.h'):
            self.assertTrue(release_trim.kit_kept(rel), rel)
        for rel in ('toolchain/bin/clang.exe', 'toolchain/bin/llvm-lib.exe',
                    'toolchain/include/c++/v1/__cxx03/vector', 'toolchain/include/ddk/ntddk.h',
                    'toolchain/include/GL/gl.h', 'toolchain/share/cmake-4.5/Modules/Platform/Android.cmake',
                    'toolchain/share/cmake-4.5/Templates/MSBuild/FlagTables/foo.json',
                    'toolchain/x86_64-w64-mingw32/lib/libobscure.a',
                    'toolchain/x86_64-w64-mingw32/share/mingw32/COPYING',
                    'deps/sdl3-src/src/video/x11/SDL_x11window.c', 'deps/sdl3-src/AGENTS.md',
                    'deps/imgui-src/backends/imgui_impl_glfw.cpp', 'python/_socket.pyd',
                    'ffmpeg/include/libavformat/avformat.h'):
            self.assertFalse(release_trim.kit_kept(rel), rel)
        for rel in ('CMakeLists.txt', 'LICENSE', 'README.md', 'release.ini', 'release_files.txt',
                    'cmake/bozo.cmake', 'runtime/con_window.cpp', 'bozo/con_headless.cpp', 'recomp/con_stubs.txt',
                    'docs/branding/norrath.ico', 'docs/branding/norrath_icon_128.rgba',
                    'tools/con_overrides_list.py', 'tools/con_irx_images.py', 'scripts/con_build.py',
                    'scripts/apply_update.py', 'tests/con_seats_tests.cpp', 'tests/con_saves_tests.cpp', 'tests/con_save_image_tests.cpp',
                    'BozoEngine/CMakeLists.txt',
                    'BozoEngine/LICENSE', 'BozoEngine/.release', 'BozoEngine/runtime/app/app.cpp',
                    'BozoEngine/runtime/app/reshade/LICENSE.md', 'BozoEngine/recompiler/src/main.cpp',
                    'BozoEngine/tools/externals/main.cpp', 'BozoEngine/tools/native_pack/ps2_disc.py',
                    'BozoEngine/tools/native_irx/relocate.py', 'BozoEngine/tools/native_irx/recompile.py'):
            self.assertTrue(release_trim.source_kept(rel), rel)
        for rel in ('docs/RELEASE_CHECKLIST.md', 'tests/test_release_tools.py', 'scripts/make_release.py',
                    'scripts/__pycache__/con_build.cpython-314.pyc', 'tools/drive/con_bot.py',
                    'launcher/CMakeLists.txt', 'launcher/src/main.cpp', '.github/workflows/ci.yml',
                    'CHANGELOG.md', 'recomplauncher.json', 'BozoEngine/tests/runtime/x.cpp',
                    'BozoEngine/docs/PLAN.md', 'BozoEngine/runtime/ps1/disc.cpp',
                    'BozoEngine/tools/run/main.cpp', 'BozoEngine/tools/native_pack/ps2.py',
                    'BozoEngine/tools/native_pack/__init__.py', 'scripts/common.sh'):
            self.assertFalse(release_trim.source_kept(rel), rel)

    def test_every_test_source_the_build_names_is_kept(self):
        named = re.findall(r'tests/\w+\.cpp', (ROOT / 'cmake/bozo.cmake').read_text())
        self.assertTrue(named)
        self.assertEqual([rel for rel in named if not release_trim.source_kept(rel)], [])

    def test_the_windows_kit_is_trimmed_and_the_manifest_counts_follow(self):
        with tempfile.TemporaryDirectory() as folder:
            kit = Path(folder) / 'kit'
            keep = ('toolchain/bin/cmake.exe', 'toolchain/bin/ninja.exe', 'toolchain/LICENSE.TXT',
                    'toolchain/include/stdio.h', 'toolchain/include/c++/v1/vector',
                    'toolchain/x86_64-w64-mingw32/lib/libkernel32.a',
                    'toolchain/x86_64-w64-mingw32/lib/crt2.o', 'toolchain/lib/clang/23/include/stddef.h',
                    'toolchain/lib/clang/23/lib/windows/libclang_rt.builtins-x86_64.a',
                    'toolchain/share/cmake-4.5/Modules/CMakeCInformation.cmake',
                    'ffmpeg/lib/libavcodec.a', 'ffmpeg/include/libavutil/avutil.h',
                    'python/python.exe', 'python/_hashlib.pyd', 'python/libcrypto-3.dll',
                    'deps/sdl3-src/CMakeLists.txt', 'deps/sdl3-src/LICENSE.txt',
                    'deps/sdl3-src/src/video/windows/SDL_windowswindow.c',
                    'deps/imgui-src/imgui.cpp', 'deps/imgui-src/LICENSE.txt',
                    'sources/ffmpeg-9.0.2.tar.xz', 'licenses/ffmpeg/LICENSE.md')
            drop = ('toolchain/bin/clang.exe', 'toolchain/include/c++/v1/__cxx03/vector',
                    'toolchain/include/ddk/ntddk.h', 'toolchain/x86_64-w64-mingw32/lib/libobscure.a',
                    'toolchain/share/cmake-4.5/Modules/Platform/Android.cmake',
                    'toolchain/share/cmake-4.5/Templates/MSBuild/x.json',
                    'ffmpeg/include/libavformat/avformat.h', 'python/_socket.pyd',
                    'deps/sdl3-src/src/video/x11/x.c', 'deps/sdl3-src/AGENTS.md',
                    'deps/imgui-src/backends/imgui_impl_glfw.cpp')
            for rel in keep + drop:
                p = kit / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b'x' * len(rel))
            manifest = {'toolchain': {}, 'ffmpeg': {}, 'deps': {'sdl3': {}, 'imgui': {}}, 'bytes': {},
                        'total_bytes': 0}
            # the sdl3-src tree here has no imgui-src/LICENSE.txt parent; give imgui its directory
            (kit / 'deps/imgui-src').mkdir(parents=True, exist_ok=True)
            removed, removed_bytes = release_trim.prune_windows_kit(str(kit), manifest)
            self.assertEqual(removed, len(drop))
            for rel in keep:
                self.assertTrue((kit / rel).is_file(), rel)
            for rel in drop:
                self.assertFalse((kit / rel).exists(), rel)
            self.assertFalse((kit / 'toolchain/include/ddk').exists())
            self.assertFalse((kit / 'toolchain/share/cmake-4.5/Templates').exists())
            self.assertEqual(manifest['toolchain']['files'], 10)
            self.assertEqual(manifest['ffmpeg']['files'], 2)
            self.assertEqual(manifest['deps']['sdl3']['files'], 3)
            self.assertEqual(manifest['deps']['imgui']['files'], 2)
            self.assertEqual(manifest['bytes']['toolchain'] + manifest['bytes']['ffmpeg']
                             + manifest['bytes']['deps'] + manifest['bytes']['python']
                             + manifest['bytes']['sources'], manifest['total_bytes'] - manifest['bytes']['licenses'])
            self.assertIn('trimmed', manifest)

    def test_the_staged_source_is_trimmed_and_release_files_txt_rewritten(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / 'source'
            keep = ('CMakeLists.txt', 'LICENSE', 'README.md', 'release.ini', 'release_files.txt', 'cmake/bozo.cmake',
                    'runtime/con_window.cpp', 'bozo/con_headless.cpp', 'recomp/con_stubs.txt',
                    'docs/branding/norrath.ico', 'docs/branding/norrath_icon_128.rgba',
                    'tools/con_overrides_list.py', 'tools/con_irx_images.py', 'scripts/con_build.py',
                    'scripts/apply_update.py', 'tests/con_seats_tests.cpp', 'tests/con_saves_tests.cpp', 'tests/con_save_image_tests.cpp',
                    'BozoEngine/CMakeLists.txt',
                    'BozoEngine/LICENSE', 'BozoEngine/.release', 'BozoEngine/runtime/app/app.cpp',
                    'BozoEngine/recompiler/src/main.cpp', 'BozoEngine/tools/externals/main.cpp',
                    'BozoEngine/tools/native_pack/ps2_disc.py', 'BozoEngine/tools/native_irx/relocate.py',
                    'BozoEngine/tools/native_irx/recompile.py')
            drop = ('docs/RELEASE_CHECKLIST.md', 'tests/test_release_tools.py', 'scripts/make_release.py',
                    'scripts/__pycache__/con_build.cpython-314.pyc', 'tools/drive/con_bot.py',
                    'launcher/CMakeLists.txt', 'launcher/src/main.cpp', '.github/workflows/ci.yml',
                    'CHANGELOG.md', 'recomplauncher.json', 'BozoEngine/tests/runtime/x.cpp',
                    'BozoEngine/docs/PLAN.md', 'BozoEngine/runtime/ps1/disc.cpp', 'BozoEngine/tools/run/main.cpp',
                    'BozoEngine/tools/native_pack/ps2.py', 'BozoEngine/tools/native_pack/__init__.py')
            for rel in keep + drop:
                p = source / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b'x' * len(rel))
            (source / 'release_files.txt').write_text('old/removed.cpp\n', encoding='utf-8')
            removed, removed_bytes = release_trim.prune_source(str(source))
            self.assertEqual(removed, len(drop))
            for rel in keep:
                self.assertTrue((source / rel).is_file(), rel)
            for rel in drop:
                self.assertFalse((source / rel).exists(), rel)
            for folder_ in ('launcher', 'scripts/__pycache__', '.github', 'BozoEngine/tests',
                            'BozoEngine/runtime/ps1', 'BozoEngine/tools/run'):
                self.assertFalse((source / folder_).exists(), folder_)
            self.assertTrue((source / 'docs/branding/norrath.ico').is_file())
            listed = (source / 'release_files.txt').read_text(encoding='utf-8').splitlines()
            present = sorted(p.relative_to(source).as_posix() for p in source.rglob('*') if p.is_file())
            self.assertEqual(listed, present)
            self.assertIn('release.ini', listed)
            self.assertIn('scripts/con_build.py', listed)
            self.assertNotIn('launcher/CMakeLists.txt', listed)
