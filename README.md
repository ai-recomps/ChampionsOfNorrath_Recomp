<img src="docs/branding/norrath_banner.png" alt="Champions of Norrath, native PC port" width="100%">

<div align="center">

# ChampionsOfNorrath_Recomp

**A native Linux and Windows port of *Champions of Norrath: Realms of EverQuest* (NTSC-U, `SLUS-20565`), made by statically recompiling the game's PlayStation 2 code to C++.**<br>
Not an emulator: the game's own MIPS R5900 code, rebuilt as a native program, drawing and playing sound natively.

![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-pre--release-e67e22)

</div>

> [!IMPORTANT]
> No game files are included: no ELF, IRX modules, level archives, or code generated from them.
> You need **your own copy** of the North American release, PS2 ID **`SLUS-20565`**. The port is built against that disc's executable:
>
> | File | SHA-1 |
> |---|---|
> | `SLUS_205.65` | `89fc400cf533d3eacca4264c8c315ad30d9fd735` |

## Status

**Pre-release. It draws the game natively, headless and in a window.** The latest release is
[0.1.0-rc37](https://github.com/ai-recomps/ChampionsOfNorrath_Recomp/releases/tag/v0.1.0-rc37), a pre-release with Windows, Linux and
source packages. rc37 moves to BozoEngine 0.7.102. rc36 lets you play online with characters from your saves. rc35 keeps online games in step. rc34 shows the credits after the good ending. rc33 fixes a crash with Legendary items and softens the loot beams. rc32 needs about a quarter to two fifths less processor time. rc31 adds a parry, aims at the crosshair over the shoulder, and lets the graphics card draw and light the levels. rc30 adds wider and taller pictures, characters of your own online, and loot boxes that compare with what you wear. rc29 shows the stats of loot on the ground and the weight you carry, and steadies the over-the-shoulder camera. rc28 adds Legendary loot, beams of light over loot, and your own items, abilities and classes, made in CoN Editor. rc27 keeps the old save until the new one is written, and its launcher puts back missing game files. rc26 leaves the Windows launcher alone in updates unless it changed. rc25 updates in a visible window, looks for updates on GitHub and has no built-in relay. rc24 lets whichever controller you press
be player 1 when you play alone, and fixes spell glows that hid the caster. rc23 fixes what the over-the-shoulder
camera got wrong: creatures in the way, stray labels and slow loading after dying. rc22 gives a sharper picture
and makes the first controller pressed player 1. rc21 adds an over-the-shoulder
camera with a crosshair. rc20 prepares the game in
under half the time and fixes a much too dark character selection. rc19 added picture options and
better lighting. rc18 always starts at the title
screen: online play starts from Multiplayer there, in the same run. rc17 fixed rc16's intro changes,
which had stopped the SOE and Snowblind logos from advancing without a button press. The logos advance on their own
again, and any button still skips either one at any time; a skip press is spent on the skip, so press again at the
save prompt. rc15 makes building the game from the disc several times faster: the Windows kit uses
pinned CMake check results (configure about 5 s instead of 4+ minutes under Wine), generated code builds with fast
compiler settings (Clang `-O0 -fomit-frame-pointer`, GCC `-Og`), and Linux prefers Clang; a clean Linux build went from
163 s to 48 s and the Windows kit under Wine from about 370 s to 69 s. rc14 fixed the launcher's update check ordering
test releases by their number (rc13 > rc12 > rc9); rc13 trimmed
the packages to the files a player's build reads (3,677 files instead of 8,919; the Windows zip is about 99 MB instead
of 125 MB) and made the launcher refuse a source folder of another version; rc12 included the BozoEngine 0.7.64
Windows black-screen fix and online play; rc11 added local co-op character creation for two to
four players and fixed five race and class pairs that froze on entering the first level. Launchers from rc14 on offer
rc24 when "Get test releases" is ticked; rc13 and older still use the old ordering and will not, so unzip it by hand.

With scripted controller input, cheats and checkpoint resumes, the [Act I route](#gameplay-checks) reached Gnomehub in
Act II. Separate tests loaded all 63 warp destinations with a live player and 3D draws, exercised one quest sequence in
each later act and checked independent movement with two to four virtual controllers in Kelethin. Online play
starts from Multiplayer > Online Multiplayer on the title screen; it is early and has not been checked over the internet in the latest round. A full campaign run, play by
hand and listening checks remain open.

Everything runs native, with no emulated GS, VU or IOP hardware and nothing read from GS, GIF or VIF packets.

| Layer | State |
|---|---|
| Disc extraction, both layers | ✅ |
| EE code recompiled | ✅ |
| Start-up, memory card, multitap, the front-end, into a hub level | ✅ |
| VU0 programs as native C++ | ✅ All 1,536 sampled bone matrices matched PCSX2 in both floating-point and fixed-point form. |
| The disc's sound modules as native code over native libsd | 🔧 The mixer starts around 18 seconds into the Kelethin route. A 222-second stereo capture measured -20 to -30 dBFS without clipping. The libsd mode and parameter calls (32 and 33) matched PCSX2 for modes 3, 7 and 8. BozoEngine 0.7.63 corrects which reverb modes retain delay and feedback for export 23. Listening checks remain open. |
| A window held to real time | 🔧 runs at 60 frames a second, into the hub level Kelethin |
| Frame loop on the PC clock, no vblank pacing | 🔧 frames held to the PC clock; the game's vblank waits are still there |
| Textures: native decoder reading the disc image's `.TEX` files at run time | 🔧 all 650,820 decode; drawn on the level's geometry |
| 3D: native meshes | 🔧 level geometry lit by the level's point lights (torch pools on the floors), scenery models and lit, skinned characters with their equipment and particle sprites (torch fire, embers, glows) draw with the game's camera, spark lines and web strands, heat haze, glow halos, spell glows (healing shafts, the recall column) and weapon trails included, character shadows and environment-mapped surfaces, water tiles and floor decals (blood pools, splats, scorch marks) |
| 2D, menus and HUD | 🔧 the game's sprite and font calls drawn natively, menus, dialogs, slider and highlight boxes, cinematic letterbox bars and screen fades show, and the automap (full screen and corner), with its fog of war, markers and icons |
| Movies | ✅ the disc has no video files: the act openings and both endings are scenes the engine draws, all seven played to their end. |
| Window | 🔧 runs on a desktop GPU (OpenGL) at 60 game frames a second through character creation, cutscenes and Kelethin; not played by hand yet |
| Local co-op (multitap) | 🔧 2 to 4 players create their characters side by side, and each pad moves only its own character; checked with scripted pads, not by hand |
| Online play | 🔧 early: the game's own lockstep netcode over native UDP, through `tools/relay/relay.py` (Host/Join with a room code) or a LAN. Started with Multiplayer > Online Multiplayer on the title screen; not checked over the internet in the latest round |
| Widescreen | 🔧 16:9, or 16:10, 21:9 or 32:9 (Options > Display > Aspect Ratio), the player HUD at the screen edges. There is no 4:3 mode. Verified in Kelethin in an OpenGL window and across save-state loads. |
| Over-the-shoulder camera | 🔧 Options > Gameplay > Camera (single player; the classic camera is the default). The right stick looks around, bows and aimed spells go to the crosshair, which hides when there is nothing to shoot. |
| Parry | 🔧 Not in the original: Block just before a melee blow lands stuns the attacker for a second. Checked with scripted fights, not by hand |
| Windows build | 🔧 The Windows release (the build kit, the launcher, the zip) is made on Linux with llvm-mingw (Clang, UCRT), CI included; the Python tests also run on Windows. Under Wine, `con-headless.exe` reaches Kelethin with the same memory image as the Linux build and `norrath.exe` plays from start-up into Kelethin at 60 game frames a second. The first real-Windows report (launcher/source rc9, game built from 805c974) black-screened; rc12 includes the BozoEngine 0.7.64 64-bit clang stop fix, not yet confirmed on Windows. |

✅ works · 🔧 in progress · ⏳ not reached yet

## Goal

A fully playable *Champions of Norrath* as a native executable, single player and local co-op (multitap), from the
opening movie to the end of the campaign, at the original frame rate. Accuracy first; once it is solid, widescreen and
higher internal resolution. Online play is early.

## How it works

```
disc ELF ──► bozo-recomp (the ELF's own symbol table) ──► C++ in the build tree
disc IRX ──► BozoEngine tools/native_irx ─────────────► C++ in the build tree
                                                              │
   BozoEngine: native kernel · native Sony libraries · native libsd ─┼─► con-headless
   runtime/:   CoN's overrides, native VU0 programs, sound wiring ───┘
```

- The ELF keeps its symbol table (about 21,000 symbols), so the functions are named from the start.
- `bozo-recomp` turns the game's code into C++. BozoEngine answers Sony's libraries natively by name.
- Instructions that only reach graphics hardware are listed in `runtime/con_graphics.cpp` and replaced before they
  run; retired graphics registers fault if anything else reaches them.
- SDRDRV, LIBSD and HELLO are translated from your disc at build time and run on BozoEngine's compiled-library host.
- Online play replaces the EE-side libinet wrappers with a native UDP socket (to configured LAN peers or through
  `tools/relay/relay.py`); the game's own lockstep netcode runs unchanged.

The engine is [TheBozos/BozoEngine](https://github.com/TheBozos/BozoEngine), the release `cmake/bozo_engine.json` pins:
the configure step downloads it, checks its SHA-256 and unpacks it into `BozoEngine/`. `-DBOZO_ENGINE_DIR=<checkout>`
builds on a BozoEngine checkout instead. Fixes made for this port that are not specific to the game go there.

## Requirements

- Linux (developed on Arch) and Windows. The Windows build is cross-compiled on Linux with llvm-mingw; it runs under
  Wine, and a first real-Windows report is being followed up.
- CMake 3.21+, Ninja, Clang or GCC with C++20, Python 3
- FFmpeg development libraries for BozoEngine's movie decoder (`BOZO_FFMPEG_ROOT` names a folder of them)
- Your own copy of `SLUS-20565` as a disc image

## Build and run

```bash
git clone https://github.com/ai-recomps/ChampionsOfNorrath_Recomp.git
cd ChampionsOfNorrath_Recomp
scripts/extract_iso.sh "/path/to/Champions of Norrath (USA).iso"   # disc files, both layers -> game/
cmake -S . -B build/bozo -G Ninja -DCON_ELF="$PWD/game/SLUS_205.65" -DBOZO_BUILD_TOOLS=OFF
cmake --build build/bozo --target con-headless
build/bozo/con-headless --elf game/SLUS_205.65 --iso game/disc.iso --frames 3000 --print
```

For the window, configure with `-DCON_WINDOW=ON` and build the `con` target. It takes `--iso`, or `disc.iso` beside the ELF.

The run prints what the game logs and why it stopped. Without input it stays in the start-up screens; `--pad-script`
takes a frame-keyed script (`frame:BUTTON/frames`, with upper-case button names, such as `300:START/8`).

`scripts/con_build.py` does all of it in one go from the disc image: it checks the disc, copies the IOP modules,
generates and compiles the code and stages the game (`con`, `norrath.exe` on Windows) with the ELF and `disc.iso`
in a game folder:

```bash
python3 scripts/con_build.py --disc "/path/to/Champions of Norrath (USA).iso" --out build/release --no-kit
```

The player build compiles the generated code with the compiler's fast setting (`-O0 -fomit-frame-pointer` under
Clang, `-Og` under GCC) and prefers Clang on Linux; generated C++ dominates a clean build, so this is several times
faster than the original `-O1` setting. `-DCON_GEN_OPT=-O1` (for a dev CMake build) trades build time for a little
generated-code speed. The Windows kit uses its pinned CMake check results (`cmake/win64-kit-checks.cmake`), so its
configure takes seconds instead of the usual probe compile run. A release's kit also has `deps/prebuilt/`: SDL3, and
on Windows Dear ImGui, BozoEngine and its recompiler, compiled when the release was made (`scripts/prebuild.py`,
`cmake/bozo_prebuilt.cmake`). A build they do not fit compiles them from the sources beside them.

The CoN Launcher (`launcher/`, SDL3 and Dear ImGui) drives that script from a window: it checks the disc, shows the
build's progress, starts the game and edits its settings. It ships in the release packages that
`scripts/make_build_kit.py` and `scripts/make_release.py` put together. The latest is pre-release
0.1.0-rc37, with Windows, Linux and source packages on the [releases page](https://github.com/ai-recomps/ChampionsOfNorrath_Recomp/releases). The launcher
checks that page for updates; `docs/RELEASE_CHECKLIST.md` lists what is checked before a release, and `CHANGELOG.md`
keeps the notes.

## Online play

The game starts at the title screen and stays offline until you pick **Multiplayer**, then **Online Multiplayer** there
(**Local Co-op** is for players on one PC). That opens the Online page
with the mode, room code, relay and status. **Start Game** (or **Join Game**) connects, then runs the game's own lockstep
netcode over native UDP. The modes are:

- **Host** (preselected): open a room on a relay. Type its address (`host:port`) under **Relay** once; none is built in. Give the others
  that address and the six-character room code on the page before you start.
- **Join**: enter the host's relay address and room code. The host has to press Start Game first.
- **LAN**: direct UDP to the machines set in `net.ini` (`me`, `peers`, `port`); no relay and no room code.

**Character** on the page picks who you play: **New**, or a character from one of your saves. New ones are made on the game's own
selection screens; a saved one goes straight to the waiting screen, which lists everyone's characters and the room code. Once everyone
in the room has one, the host starts the game with Cross (A). A host with a saved character goes on in that save: its level, quests and
difficulty, with the others brought in. With a new one, or one that finished the game, everyone starts in Kelethin (a finished one on the
next difficulty). Everyone keeps their own level, items and gold. Saving online also works for guests, but their save then holds the
host's world and quests with their own character first: **save to an empty slot** to keep your own game. Everyone needs the same
version of the port, and the same `mods.ini` if they use one; otherwise the waiting screen says so and the game does not start. A guest can
leave or drop out and the others play on; when the host is gone the game ends for everyone. Nobody can join a game that has started.
Online the over-the-shoulder camera has no crosshair, and shots go where the character faces. If connecting fails the page says why. Back on the first selection
screen, and Exit Multiplayer in the pause menu, go back to the title screen.

The relay is `tools/relay/relay.py`, a Python 3 standard-library room server on one UDP port:

```sh
python3 tools/relay/relay.py --port 3001
```

`net.ini` in the user folder stores the settings. For tests, `CON_NET_MODE=host|join|lan` goes online at boot without the
title screen, with `CON_NET_ROOM`, `CON_NET_RELAY`, `CON_NET_ME`, `CON_NET_PEERS`, `CON_NET_PORT` and `CON_NET_LEVEL` over
`net.ini`; `CON_NET_LOG=1` logs the traffic. `tools/drive/routes/online.py` plays two games through a relay on one machine,
`online_saved.py` two to four with saved characters.
Online play is early: relay and LAN games were tried with two instances on one machine, and it has not been checked
over the internet in the latest round.

## Save states

For tests only: in the window the game saves at its own save pillars. The runners take
`--save-state file --save-state-at n` and `--load-state file [--load-state-at n]`; a state loads only into the same build.
`con-headless --dump-ram file@frame` writes the EE RAM at a frame end: a state saved at frame 9500 of the Kelethin route
and loaded in a new process, or in the middle of a run, gives the same RAM at frame 10500 as the run that never stopped.
A state saved by an older 4:3 build loads at 16:9: the game recalculates the camera's clipping planes from the saved
field of view.

## Picture options

The Display page (Options in the main or pause menu) sets the picture: Color Saturation, Contrast, Gamma, Glow, Depth
Shading, Surface Relief and Sharpness, next to anti-aliasing, texture detail and smoothing, resolution and window mode.
100%, Off and Original give the original look.

## Your own items, abilities and classes

CoN Editor (`con-editor` on Linux), next to the launcher, adds your own items, abilities and classes, and sets how often Legendary loot drops. It
edits `mods.ini`, next to the saves: [docs/MODS.md](docs/MODS.md). Loot on the
ground stands in a beam of light in the colour of its rarity (Options > Gameplay > Loot Beams), and a box shows
its rarity, its stats and how it compares with what you wear when you are near.

## Cheats

Both runners read these switches from the environment at launch; there is no menu for them. They are never saved.

| Cheat | Variable | What it does |
|---|---|---|
| Invulnerable | `CON_INVULNERABLE=1` | The game's own god mode (`cheatInvulnerability`): no damage, falls included |
| Debug pause menu | `CON_DEBUG_MENU=1` | The developers' pause menu (Start+L2+R2): level warp, invulnerability |
| One-hit kill | `CON_ONE_HIT_KILL=1` | A monster a player hits dies of it (the monsters' common hurt, `msg_hurt__8Creature`) |
| Infinite mana | `CON_INFINITE_MANA=1` (or `13`: players 1 and 3) | Mana held at its maximum |
| Gold | `CON_GOLD=<n>` | Added to every player once a game is under way |
| Experience | `CON_EXPERIENCE=<n>` | Given to every player through the game's own level-ups |
| Level warp | `CON_WARP=<level>[@frame]` | The game's own level change, to one of the 63 levels of its warp list |

`CON_CHEATS_LOG=1` prints what they change and the first player's level, health, mana and gold when they move.

## Driving a run from a script

`con-headless --drive` steps the game on commands read from its standard input, one a line, and answers each with a
line starting with `@ ` on its standard output. It is how the test routes play the game.

| Command | Answer | What it does |
|---|---|---|
| `pad PLAYER BUTTONS LX LY RX RY` | `ok` | Holds a pad state: button bits in hexadecimal, sticks 0 to 255 (128 is the centre) |
| `run N` | `frame F` | Runs N game frames |
| `r ADDRESS LENGTH` | hexadecimal bytes | Reads the EE RAM (hexadecimal address and length) |
| `w ADDRESS BYTES` | `ok` | Writes hexadecimal bytes to the EE RAM |
| `save PATH`, `load PATH` | `state ok ...` | A save state, taken or loaded at the next frame end |
| `stat` | `frame F batches3d N batches2d M loop NAME` | The frame and what the renderer last drew |
| `dump PATH` | `ok` | Writes the whole EE RAM (32 MB) to a file |
| `call ADDRESS [ARGUMENT]...` | `result V0 F0` | Calls one of the game's functions at the next frame end: hexadecimal integers, `fNUMBER` floats, `@BYTES` structures passed by address |
| `quit` | `bye` | Ends the run |

`tools/drive/con_drive.py` is a Python client for it (`Game.run`, `pad`, `press`, `read`, `u32`, `f32`, `save`, `load`).

### Gameplay checks

The Python routes use the headless build, the US disc, and `readelf` on PATH. The bot reads the live game state,
queries the game's route and floor functions, and sends controller input. Keep checkpoints and RAM dumps local.
Use a fresh directory per build and run Python with assertions enabled.

```sh
export CON_DRIVE_EXE=build/bozo/con-headless CON_DRIVE_ELF=game/SLUS_205.65 CON_DRIVE_ISO=game/disc.iso
python3 tools/drive/routes/act1.py build/act1
python3 tools/drive/routes/act1.py build/act1 --from 20 --to 22 --survey
```

Act I starts a new character at step 0 and checks for control in Gnomehub with Act II active at step 32. It uses
Invulnerable and One-hit kill. Each completed step saves a checkpoint. The range is inclusive and `--from N`
loads the checkpoint for step N-1. Generated layouts and nearby loot can change a run. If a step fails, the route
saves `failed.state` and reports the frame and position. Use `--survey` to print the quests, exits, triggers and
characters at the end of a successful run.

```sh
python3 tools/drive/routes/coop.py build/coop --players 4
python3 tools/drive/routes/levels.py build/act1/act1_00_new_game.state build/levels --save
python3 tools/drive/routes/quests.py build/levels
```

- `coop.py` boots with two, three or four virtual pads. It creates a party and checks that moving each stick moves
  only the corresponding character in Kelethin.
- `levels.py` starts each warp destination independently from the Kelethin checkpoint. It checks the destination,
  live player and 3D draw count after loading. `--save` keeps an arrival checkpoint for each level.
- `quests.py` uses four of those checkpoints for separate checks in Acts II to V. It accepts a quest in Gnomehub,
  leaves the island caves for the beach, takes Gol's quest, then breaks the five seals and returns to the Plane of Air.
  These checks use the same cheats as Act I. They do not establish continuous progression through Acts II to V.

For a shorter run, pass `--levels gnomehub islcaves_rondo elfhub hate3` to `levels.py` or select a subset with
`--levels` on both commands.

## Disc facts

| | |
|---|---|
| Boot ELF | `SLUS_205.65`, entry `0x100008`, with its symbol table; code also in a `.srs` segment at `0x1000000` |
| Video mode | NTSC (`SYSTEM.CNF` `VER = 1.02`) |
| Disc | DVD9: the second layer is a volume of its own, 103 of the 744 files (levels in `BG/DATA`) are only there |
| IOP modules | `MODULES/*.IRX` and `BG/0MOD/*.IRX`: LIBSD, SDRDRV, SNDDRV, PADMAN, MTAPMAN, MCMAN, MCSERV, SIO2MAN, CDVDSTM, and the network and USB stacks |
| IOP image | `BG/0MOD/IOPRP280.IMG` |
| Data | `BG/DATA/*.GOB`, `.TEX`, `.VAT`, `.LMP` (levels), `DATA/`, `DATA2/` (UI, fonts, strings); `NTGUI2.ELF` is the network setup program |

## Repository layout

| Path | Contents |
|---|---|
| `recomplauncher.json` | The launcher manifest: disc check, start command, saves and settings |
| `cmake/bozo_engine.json` | The BozoEngine release the build downloads into `BozoEngine/` |
| `CMakeLists.txt`, `cmake/bozo.cmake` | Generate the game's code and link it with `runtime/` |
| `bozo/` | The runners (`con_headless.cpp`, `con_window.cpp`) and the texture check (`con_tex_check.cpp`) |
| `recomp/` | Functions left as stubs for the overrides (`con_stubs.txt`) |
| `runtime/` | The game's overrides, native graphics list, VU0 programs, sound wiring, texture decoder, native 2D and world drawing |
| `tests/` | Disc-free tests for texture decoding, water simulation, VU0 bone matrix rounding, gameplay tooling and release tools |
| `tools/` | Override list and IOP module image generators, the stand-in for the generated code in a build without the disc (`con_functions_stub.py`), the Python texture decoder (`con_tex.py`), the drive client, game-state reader, bot and gameplay routes (`drive/`) |
| `launcher/` | The CoN Launcher: disc check, build progress, Play and settings. And CoN Editor, for `mods.ini` |
| `scripts/` | Disc extraction, the remote build, `con_build.py`, the build kit, the release packages and their updates |
| `game/`, `build/` | Created by the steps above, ignored by git: disc files, generated C++, builds |

Everything derived from the game (disc files, generated code, builds, logs) stays outside this repository.
Never commit or redistribute it.

## Credits

- **The Bozos**: boubou666 and Arzaroth ([RecompWatcher](https://thebozos.github.io/RecompWatcher/) shows their projects).
  This port started from their [ChampionsOfNorrath_Recomp](https://github.com/TheBozos/ChampionsOfNorrath_Recomp). It is a
  separate version, not made, supported or endorsed by The Bozos: report its problems here, not to them.
- [BozoEngine](https://github.com/TheBozos/BozoEngine), their MIT recompiler and native runtime, this port's engine.
- [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j and contributors (GPL-3.0), on which the port's first bring-up was built.
- The [Return to Arms research](https://github.com/Open-Champions/champions-return-to-arms-re) (MIT) for the engine's file formats.
- *Champions of Norrath* © Sony Online Entertainment, developed by Snowblind Studios. This is an unofficial fan project, not affiliated with or endorsed by them.
