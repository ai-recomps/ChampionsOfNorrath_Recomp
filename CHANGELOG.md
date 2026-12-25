# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions follow
[Semantic Versioning](https://semver.org/). A release's section is the release notes' "What's new" and the launcher's.

## [Unreleased]

What the port does so far, from your own USA disc (SLUS-20565):

### Added
- The game's EE code recompiled to C++ on BozoEngine, every Sony library answered natively, and the disc's sound
  modules (SDRDRV, LIBSD, HELLO) translated at build time and run natively: no emulated GS, VU or IOP hardware, nothing
  read from GS, GIF or VIF packets.
- The game in a window held to the PC's clock at 60 frames a second, through the start-up screens, character creation,
  cutscenes and into Kelethin; the game's random numbers seeded from the real-time clock.
- Textures decoded at run time from the disc image's `.TEX` files (all 650,820 decode): no texture pack to build.
- 3D drawn natively from the game's own data: level geometry lit by the level's lights, scenery models, characters with
  their equipment, character lighting and shadows, environment-mapped surfaces, water tiles, floor decals, glow halos,
  sky domes and the background layer.
- Effects drawn natively: particle sprites, line particles, face sprites, weapon trails, spark lines and web strands,
  heat haze, screen fades and flashes, the level's clear colour.
- 2D drawn natively: the game's sprites and font, menus, dialogs, the HUD, untextured boxes and the automap (full
  screen and corner) with its fog of war, markers and icons.
- Movies decoded by BozoEngine and shown as the window's backdrop (not exercised yet).
- Save states for tests: `--save-state`, `--load-state` and `--dump-ram` on the runners.
- Cheats: the `CON_*` launch switches (invulnerable, the developers' pause
  menu, infinite mana, gold, experience, level warp).
- CoN Launcher (`con-launcher` on Linux): checks your disc image, builds the game from it on your PC
  (`scripts/con_build.py`, keeping the image as `game/disc.iso`), starts it, checks for updates and installs them; the
  build kit, release and update tools.
- `con-headless --drive`: a run stepped from a script (pad states, frames, memory, save states, calls of the game's
  own functions), its Python client and a reader of the game's state (objects, players, story flags, dialogs).
- Scripted gameplay checks for the Act I route to Gnomehub, two to four local players, all 63 warp destinations
  and selected quests in Acts II to V.
- CI: CoN's tests, the launcher and the release tools' tests on Linux and Windows, and every source of the game
  itself compiled on both (`con_compile_check`, against a stand-in for the code generated from the disc).

### Fixed
- Fire glows draw behind the flames so the translucent glow no longer dims the bright centre.
- Timed controller presses release the same pad that received the input.
- Water levels no longer abort (the water simulation is stepped natively).
- Random maps load (the game's `sqrt` uses its software doubles).
- Sound effects: the reverb's echo and delay settings are kept for the echo and delay modes only, as the console's
  library does.

### Known issues
- Not played by hand yet; the sound has been measured but not listened to.
- The Windows build of the game runs under Wine (cross-built with llvm-mingw); it has not been tried on Windows
  itself.

## [0.1.0-rc37] - 2026-12-25

Test release. Online, everyone needs this version.

### Changed
- Built on BozoEngine 0.7.102 (was 0.7.63). The game plays and looks as before; in a test its sound had fewer gaps.

## [0.1.0-rc36] - 2026-12-25

Test release. Online, everyone needs this version.

### Added
- Online: play with a character from your saves. Pick it under Character on the Online page. A host with a saved character goes
  on in that save, with the others brought in; everyone keeps their own level, items and gold.
- A guest who saves online gets the host's world and quests with their own character: use an empty slot to keep your own game.

## [0.1.0-rc35] - 2026-12-25

Test release. Online, everyone needs this version.

### Fixed
- Online: the games no longer drift apart after a rare item drops or a character's abilities are recounted.
- Online: players with another version or another `mods.ini` are told so on the waiting screen, and the game does not start.
  Versions up to rc34 cannot play online with this one.
- Online: a guest who leaves or loses the connection no longer ends the host's game.
- Online: shooting with the over-the-shoulder camera no longer sets the games apart. There is no crosshair there online.

## [0.1.0-rc34] - 2026-12-25

Test release. Online, use the same version as the people you play with.

### Fixed
- The credits roll after the good ending. The game on the disc starts them there and drops them at once, so it went
  straight to the title screen.

## [0.1.0-rc33] - 2026-12-25

Test release. Online, use the same version as the people you play with.

### Changed
- The beams of light over loot are smaller and softer.

### Fixed
- The game could crash when it paused or left a level while it was drawing a Legendary item's name. The same mistake is
  taken out of the inventory, cheats, online, HUD, widescreen and automap code.

## [0.1.0-rc32] - 2026-12-24

Test release. Online, use the same version as the people you play with.

### Changed
- The game needs less of your processor: about a quarter to two fifths less work a frame in the places measured (the ocean floor,
  the orc caves, busy Faydark, four players). It looks and plays the same.

## [0.1.0-rc31] - 2026-12-24

Test release. Online, everyone needs this version: it does not play together with older ones.

### Added
- Parry: start blocking within a quarter of a second before a blow lands and the attacker is stunned for a second, with a
  sound and "Parry!" over it. Blades, claws and fists only: arrows and spells are blocked as before. Let go of Block
  for a moment between tries.

### Changed
- Over-the-shoulder camera: the crosshair is the middle of the view, and arrows and spells that fly go to it, up and down too.
  Bows no longer scatter with this camera. The classic camera shoots as before.
- Over-the-shoulder camera: no crosshair without a bow with arrows or a spell to aim on one of the two spell buttons.
- Players walk down stairs with their feet on the steps instead of hovering over them, and the over-the-shoulder camera
  goes up and down stairs more evenly.
- The graphics card now lights and draws the levels: in busy outdoor areas the game needs less than half the processor time.

### Fixed
- The bright dotted line between wall and roof on Kelethin's huts.
- The highlight behind menu rows and "Pick up" and "Talk to" no longer has a thin stripe through its rounded ends, and window
  frames no longer have small breaks beside their corners.

## [0.1.0-rc30] - 2026-12-24

Test release. Online, everyone needs this version: it does not play together with older ones.

### Added
- Options > Display > Aspect Ratio: 16:9, 16:10, 21:9 or 32:9.
- The box over loot names its rarity and compares the item with the one you wear: green is better, red is worse.
- Online, every player makes a character of their own before the game starts, instead of a ready-made one.

### Changed
- Multiplayer on the title screen offers Local Co-op and Online Multiplayer. Singleplayer goes straight to the
  difficulty and no longer asks for the number of players.
- Loot beams, boxes and the "Pick up" line show the real rarity: before, nearly every item counted as Rare.
- The loot box hides while a menu is open.

### Fixed
- A gate portal no longer wipes the picture behind it.
- Over-the-shoulder camera: distant things in Kelethin no longer turn blue.
- Items you hover over in the inventory turn upright, about their own middle.
- Options no longer flashes when it opens, "Save Game" no longer lies behind the list's border, and the sound menu's text
  fits its row.

## [0.1.0-rc29] - 2026-12-24

Test release.

### Added
- Standing near loot on the ground shows a small box with its name, weight, damage or armor, attributes and what it asks
  of you, in red when your character lacks it. It has the frame of the game's own windows and the icons of its menus.
- The weight you carry and can carry, with the inventory's scales, in line under the health and mana bars: yellow from
  three quarters, red when it is too much. It makes way while the game shows how many potions or arrows are left.
- Over-the-shoulder camera: the crosshair is always there, not only for bows and aimed spells.

### Fixed
- Over-the-shoulder camera: talking to someone shows the talk from the game's own angle instead of from behind your back.
- Over-the-shoulder camera: the camera no longer jumps at walls and corners, and speech marks, names and numbers over
  characters no longer shake up and down while you walk.

## [0.1.0-rc28] - 2026-12-24

Test release.

### Added
- Legendary weapons and armor, a new kind of loot: four strong attributes, an orange name and a tall orange beam. About
  one in a hundred weapons and armor pieces found; how often and how strong is yours to set.
- Loot on the ground stands in a beam of light: white for common, blue for magic, yellow for rare, purple for the game's
  own named items, orange for Legendary.
  Options > Gameplay > Loot Beams turns them off.
- Your own items, abilities and classes, made in a new program next to the launcher, CoN Editor: items join what
  monsters and chests drop, abilities are changed copies of the game's, and classes stand on the class list with their own
  ability tree. They are kept in a text file, `mods.ini`; the guide is `docs/MODS.md`.
- The character sheet names the race and class you picked, also for pairs the original game does not have.

## [0.1.0-rc27] - 2026-12-24

Test release.

### Fixed
- Saving: the old save is kept until the new one is completely written. Before, a crash or a full disk while saving could
  destroy it. When the disk refuses a save, the game says so, and saving again works once there is room.
- The launcher keeps Play when preparing an update was stopped or failed: it starts the game as it was.
- The launcher puts back a missing game file (deleted, or taken by a virus scanner), and no longer needs your disc image
  once the game has its own copy.
- A disc image that is cut off, or that holds only the first layer of the disc, is refused with the reason. Before, it was
  accepted and the game stopped later.
- The instructions no longer mention an F2 window, a Cheats tab and save-state keys that do not exist: the settings are in
  the game's own Options menu.

## [0.1.0-rc26] - 2026-12-24

Test release.

### Changed
- On Windows an update leaves the launcher program alone unless the launcher itself changed: the program is now the same
  file in every release and reads its version from the folder. It is never renamed while it runs.
- The launcher starts its build programs the ordinary way, not paused first, and says that it needs no administrator rights.
- The texts say that this is a separate version of The Bozos' port, with a banner of its own. Their credits stay.

## [0.1.0-rc25] - 2026-12-24

### Changed
- Windows: updating no longer happens in the background. The launcher closes, a window shows each step, and the launcher
  opens again. Only files that changed are replaced (a handful instead of all 3,700). This is also less likely to be
  mistaken for malware by an antivirus. It counts for updates from this version on: the installed launcher does the update.
- The launcher looks for updates on a public GitHub page and no longer carries an access key. rc24 and older look at the
  old address, so they do not see releases that are only on GitHub: install this version by hand once.
- Online play has no built-in relay any more: type the relay's address on the Multiplayer page once. An address already
  saved stays.

## [0.1.0-rc24] - 2026-12-23

Test release.

### Fixed
- A controller that calls itself a guitar (some adapters and copies do) did nothing at all since rc22. And one stray press
  from another device could leave your controller without a player. Now, when you play alone, the controller you press a
  button on is player 1.
- The log says which version is running, which controllers were found and pressed, and when the window has no focus.
- Healing, Minor Healing, Holy Shield and Hammer of Wrath: your character and those nearby no longer vanish inside the
  column of light, with either camera.
- Over-the-shoulder camera: Charge, Bash and Shield Bash go towards the crosshair.

## [0.1.0-rc23] - 2026-12-23

Test release.

### Fixed
- Over-the-shoulder camera: an enemy or villager standing between the camera and your character fades out instead of
  covering the view.
- Over-the-shoulder camera: damage numbers, prompts and markers of things behind the camera no longer show up in the
  middle of the picture.
- Over-the-shoulder camera: the loading screen after dying could stay up five seconds longer than with the classic
  camera. It now goes as soon as the level is ready.

## [0.1.0-rc22] - 2026-12-23

Test release.

### Added
- Display page: Texture Detail (Original, 2x, 4x: larger copies of the world's and characters' textures, with a fine
  grain where the texture is rough), Surface Relief (stones and bark lit as if they had depth) and Sharpness.

### Changed
- Anti-Aliasing 4x, Texture Smoothing 16x and Texture Detail 2x are on by default. A player whose video settings were
  saved by an older version keeps those and can turn these on on the Display page.

### Fixed
- A controller did nothing when Windows listed another one before it: the prompts showed its buttons, but it was player 2.
  The first controller to press a button is now player 1, and guitars and drum kits play nobody unless Assign Controllers
  gives them a player.
- Cut-out plants no longer have black outlines.

## [0.1.0-rc21] - 2026-12-23

Test release.

### Added
- An over-the-shoulder camera: Options > Gameplay > Camera, or `CON_CAMERA=shoulder`. The right stick looks around and up
  and down, the left stick walks and attacks in every direction as seen from the camera, and walls push the camera in.
  A creature or a palm leaf the camera is in is not drawn. Single player; co-op and cutscenes keep the game's own camera.
- With that camera, a crosshair for bows and aimed spells. Shots and spells go where the camera looks.

### Changed
- Water and lava take much less time to draw where a lot of it is in view.

### Fixed
- Scenery past the game's far distance drew in front of everything near instead of behind it (`con-fixes-6`).

## [0.1.0-rc20] - 2026-12-23

Test release.

### Changed
- Preparing the game is much faster: on the development PC 25 s instead of 57 s on Linux (97 s when the launcher was
  started from Steam), and about 34 s for the Windows build under Wine. The download now has the libraries that are the
  same for everybody ready-made (SDL3; on Windows also the engine and the recompiler), and the rest compiles faster. A
  PC the ready-made libraries do not fit compiles them itself, as before.

### Fixed
- Character selection and other close-ups are no longer nearly black with Depth Shading on (rc19's new lighting).
- Started from Steam, the build no longer loads Steam's overlay into every compiler process.

## [0.1.0-rc19] - 2026-12-23

Test release.

### Added
- Picture options on the Display page (Options in the main and pause menus): Color Saturation, Contrast, Gamma, Glow
  and Depth Shading. They change the 3D picture at once, leave the HUD and menus alone, and are saved.
- Better lighting, on by default: Depth Shading darkens corners, cracks and the ground where things stand; Glow
  spreads light from flames, spells and bright surfaces. To get the original picture back, set both to Off and the
  three percentages to 100%.

## [0.1.0-rc18] - 2026-12-23

Test release.

### Changed
- The game always starts at the title screen. Online play starts only when you pick Multiplayer and then Start Game or
  Join Game, in the same run: no more quitting and relaunching. A `net.ini` saved by rc12 to rc17 no longer skips the
  title screen; its room code and relay are kept. The Off mode is gone, there is nothing left to switch off.
- If the relay cannot be reached or the room is not open, the Online page stays up and says why. Back stops connecting.
- After Exit Multiplayer the title screen is back, for single-player or another online game.
- The Online page looks the relay's address up in the background, about once a minute, instead of on every redraw.

## [0.1.0-rc17] - 2026-12-23

Test release.

### Fixed
- The intro logos advance on their own again. rc16's pad-skip change also removed their automatic advance, so
  without a button press the game could stay on the SOE logo indefinitely. The SOE and Snowblind logos now advance
  in their original time again, and any button still skips either logo at any time. A press that skips the logos is
  spent on the skip; press again at the save prompt (X/Space, or A on an Xbox pad). Verified with scripted input in
  the headless and offscreen builds and with a virtual Xbox pad under Wine, directly and through CoN Launcher.

## [0.1.0-rc16] - 2026-12-22

Test release.

### Fixed
- Any button now skips the SOE and Snowblind intro logos at any time. The game checked the pad for a skip only during
  the first 301 frames (about five seconds); a press during the rest of the logos did nothing until the save prompt
  about ten seconds in. A press that skips the logos is spent on the skip; press again at the save prompt.

### Known issue
- This change also removed the intro logos' automatic advance: without a button press the game could stay on the SOE
  logo. Superseded by rc17.

## [0.1.0-rc15] - 2026-12-22

Test release.

### Changed
- Building the game from the disc is several times faster: the Windows kit uses pinned CMake check results (configure
  about 5 s instead of 4+ minutes under Wine); generated code is built with the compiler's fast setting (`-O0
  -fomit-frame-pointer` under Clang, `-Og` under GCC) and one precompiled header; and Linux prefers Clang when
  installed. A clean Linux player build went from 163 s to 48 s (GCC-only fallback: 102 s), and the Windows kit under
  Wine from about 370 s to 69 s. Headless Kelethin runs at about 130 fps and an offscreen 1280x720 window keeps its
  60 fps pacing.

## [0.1.0-rc14] - 2026-12-22

Test release.

### Fixed
- The launcher's update check orders test releases by their number: with "Get test releases" ticked, rc13 is newer
  than rc12 and rc9 (plain text order put rc9 last and offered it as the update). Tested by
  `launcher/tests/update_order_tests.cpp`.

## [0.1.0-rc13] - 2026-12-22

Test release.

### Changed
- Smaller packages: only the files a player's build reads are shipped. The Windows zip falls from 8,919 files to
  3,677 (about 125 MB to 99 MB) and the Linux tar from 2,575 to 2,272 entries (about 14.6 MB to 10.3 MB): `source\`
  keeps no tests, docs, tools or launcher source (all are in the repository at this release's commit), and the
  Windows `kit\` keeps only the toolchain, CMake modules, headers, import libraries, FFmpeg headers and Python
  modules a verified player build reads. Unzip into a fresh folder for the smaller folder on disk: unzipping over an
  older release leaves its old kit files behind (they are harmless). `-sources.zip` is unchanged (the toolchain's
  and FFmpeg's corresponding sources).
- The launcher now refuses to prepare or play when `source\release.ini` is another version than the launcher itself
  (a launcher copied over an older release folder, or an update that stopped partway) and says so; it can no longer
  silently build the old code.
- Windows: includes rc12's black-screen fix (BozoEngine 0.7.64's 64-bit Clang stop handling, `con-fixes-3`), still
  not yet confirmed on a real Windows PC; online play is on by default (Host) in the window (single-player:
  Options > Online > Mode Off, or `net.ini`, then relaunch). rc11's local co-op for two to four players and the
  fixes for five race/class pairs that froze on entering the first level are included.

## [0.1.0-rc12] - 2026-12-21

Test release.

### Changed
- Online play is on by default in the window (Host); Options > Online can still set Off. The room code made for you is
  kept in `net.ini`, so the Online page shows the room in use.

### Fixed
- Windows: a black screen on some PCs, where the window never drew its first frame (BozoEngine 0.7.64's fix for 64-bit
  Clang builds, `con-fixes-3`). Not confirmed on a real Windows PC.
- Building while the game still runs says that the game is in use instead of showing a Python error.

## [0.1.0-rc11] - 2026-12-21

Test release.

### Added
- Local co-op: two to four players make their characters at the same time, each on their own panel (race and look, class,
  abilities, name). Only player 1 answers the exit question. Alone, the game's own screens are used.

### Fixed
- Five race and class pairs crashed or froze on entering the first level, alone too: Wood Elf Wizard, High Elf Ranger,
  High Elf Wizard, Erudite Ranger and Dark Elf Wizard.
- Windows: an update could leave the folder without its launcher when something held the new file. It now waits and puts
  the old one back. The installed version does the updating, so with rc10 or older unzip rc11 by hand.

## [0.1.0-rc10] - 2026-12-21

Test release.

### Added
- The inventory item you hover over turns as a 3D model: the one held or worn, or else the one that lies on the ground.
  An item with neither keeps its picture and glow.

### Fixed
- The Windows build, which stopped on a missing header.
