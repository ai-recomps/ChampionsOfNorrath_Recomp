# Release checklist

Use a scratch user folder for every automated run. Keep game data and generated code out of Git and release zips.
A successful build is not a publication: this checklist records what was actually verified, and the owner publishes the
draft by hand.

Only test releases are out: v0.1.0-rc4 to v0.1.0-rc32, made by hand as `HANDOFF.md` describes. No full version has been
released. The ticks below are for v0.1.0-rc32; "Last checks" in `HANDOFF.md` says how each was checked. Clear them for the
next version. Wine is not Windows: what only ran there stays open.

## Source and CI

- [x] BozoEngine is a release of the engine, pinned by version and SHA-256 in `cmake/bozo_engine.json`.
- [ ] CI passes on Windows and Linux: CoN's tests, the launcher and the release tools' tests.
- [x] CHANGELOG.md has a section for the version (`make_release.py --check-changelog --version x.y.z`).
- [ ] The tagged release build (`v*` tag, `.github/workflows/release.yml`) passes and leaves a draft.

## Game

- [ ] The Windows build of the game (`norrath.exe`) built and run from the USA disc. (Under Wine only.)
- [ ] Played by hand from the title screen into a level, with sound listened to.
- [ ] The act openings and the ending shown with their sound, the credits after the good end.
- [ ] The game's Options pages (controls, display) and fullscreen switching on the final package.
- [ ] Existing memory cards read and written.

## Packages

- [x] `ChampionsOfNorrath_Recomp-<version>.zip` contains one `ChampionsOfNorrath_Recomp/` folder.
- [x] The player zip passes `make_release.py --verify-zip` and its SHA-256 check. It contains no game file.
- [x] The corresponding-source zip and the licences accompany the release.
- [ ] Extract the player zip, then build from the USA disc with only its bundled kit, offline. (rc32 under Wine; offline last
  checked with rc19.)
- [x] The package is the trimmed one (`scripts/release_trim.py`): `source/` keeps no tests, docs, tools, launcher or
  PS1 sources, and the Windows `kit/` only what the traced build reads. If a build needs another header, import
  library, CMake module or Python module, add it to the keep lists and rerun this check (the full kit is unchanged).
- [ ] Test a path with spaces/non-ASCII, cancellation/resume, Play and restart, and a disc image on another drive (the
  game folder then keeps a copy of it).
- [x] `ChampionsOfNorrath_Recomp-<version>-linux.tar.gz` contains one `ChampionsOfNorrath_Recomp/` folder with
  `con-launcher` and `con-editor` (0755), passes `make_release.py --verify-zip` and its SHA-256 check, and contains no game file.
- [ ] Linux: extract the archive, then build from the USA disc with the system's toolchain and the archive's kit; the
  launcher's selftest drives the build, Play and close.

## Clean-PC and player acceptance

- [ ] On a fresh standard-user Windows installation: SmartScreen/Mark of the Web, Defender, no MSYS2/Python/git
  installed.
- [ ] A gamepad and 150%/200% display scaling checked on real hardware.
- [ ] Remaining limitations are recorded in the release notes before publication.

The development PC can verify the build-kit flow in a VM and under Proton, but cannot prove the fresh-OS, SmartScreen or
real high-DPI checks by itself.
