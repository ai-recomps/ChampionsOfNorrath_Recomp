# Your own items, abilities and classes

The easy way: **CoN Editor**, next to the launcher (`CoN Editor.exe`, or `con-editor` on Linux). It has a page each for items, abilities, classes and
Legendary finds, with lists to pick from, and it says what is wrong before you save. Start the game again afterwards.

Everything is kept in one text file, `mods.ini`, which the game reads when it starts. You can also edit it by hand; the
rest of this page is about that. The first start writes an example in which every line is switched off with a `#`. When
the editor saves over a file written by hand, it keeps the old one as `mods-old.ini`.

| System | Folder |
|---|---|
| Windows | `%APPDATA%\CoN_Recomp` |
| Linux | `~/.local/share/con_recomp` |

The launcher's Maintenance tab opens that folder. Next to `mods.ini` the game writes `mods-items.txt`, the names of its
own items and the places of each class's ability tree, read from your disc.

1. Open `mods.ini` in a text editor.
2. Take the `#` off an example, or write your own.
3. Start the game again.

A line the game cannot use is left out, and the log (in `logs`) says which one and why. **Everyone in an online game
needs the same `mods.ini`**; with different ones the game does not start.

## Legendary weapons and armor

The game's own weapons and armor are now and then found as Legendary: four strong attributes, an orange name and an
orange beam.

```ini
[legendary]
chance = 1
power = 100
```

| Key | What |
|---|---|
| `chance` | How many of 100 weapons and armor pieces found are Legendary; `0` for none |
| `power` | How strong their attributes are, in percent |

## Items

```ini
[item Frostbrand]
base = longsword
attributes = colddamage8-14 attackspeed2 strengthbonus3
level = 1-35
chance = 2
rarity = legendary
```

| Key | What |
|---|---|
| `base` | A name from `mods-items.txt`: its looks, weight, damage and who can use it |
| `attributes` | One to four, with spaces between |
| `level` | Where it drops: one number or a range, from 1 (the start) to about 35 |
| `chance` | How many of 100 random finds become this one, for example `0.5` |
| `rarity` | `common`, `magic`, `rare`, `unique` or `legendary`: a white, blue, yellow, purple or orange beam; `legendary` also makes the name orange |

The finds are those of monsters, chests and barrels: the item joins what they can drop.

Attributes, with a number for each `N`:

- Damage: `firedamageN-N`, `colddamageN-N`, `shockdamageN-N`, `poisondamageN-N`, `damageincreaseN` (percent), `criticalN`,
  `attackspeedN` (1 to 4), `undeadbonusN`, `undeaddestroyN`
- Bursts on a hit (chance, then damage): `fireburstN,N-N`, `frostburstN,N-N`, `lightningburstN,N-N`, `poisonburstN,N`
- Bonuses: `strengthbonusN`, `intelligencebonusN`, `dexteritybonusN`, `staminabonusN`, `healthbonusN`, `manabonusN`,
  `armorbonusN`, `healthregenerationN`, `manaregenerationN`
- Resistance: `resistfireN`, `resistcoldN`, `resistpoisonN`, `resistmagicN`, `resistdiseaseN`, `stunresistanceN`
- Needed to use it: `requiredlevelN`, `requiredstrengthN`, `requiredintelligenceN`, `requireddexterityN`,
  `requiredstaminaN`, `requiredbluntN`, `requiredslashingN`, `requiredclassN`
- Others the game has: `costmodifierN`, `weightmodifierN`, `meshN`, `bugexploderN`, `bugzapperN-N`

## Abilities

An ability is a changed copy of one of the game's. It is learned and cast like any other, once a class below has it.

```ini
[ability Ice Lance]
base = Shock of Frost
description = A heavy lance of ice. Slow to cast, hits very hard.
power = 200
cost = 150
cooldown = 150
```

`power`, `cost` and `cooldown` are percentages of the original's. Can be a base:

- Wizard: Wizard Beam, Fire Flares, Lightning Weapons, Fire Weapons, Cold Weapons, Cone of Fire, Cone of Frost,
  Shock of Fire, Shock of Frost, Frost Storm, Shock, Root
- Cleric: Holy Strike, Hammer of Wrath, Blessed, Undead Shield, Holy Shield, Blinding Light, Repulse Undead,
  Dismiss Undead, Convert Enemy, Healing, Cleric Root, Shield Bash
- Shadow Knight: Disease Bolt, Disease Shield, Disease Trail, Summon Skeleton, Darkness, Convert Undead
- Warrior and Ranger: Charge, Bash, Cyclone, Ancestral Call, Entangle, Minor Healing

These are the game's internal names; a few differ from what its screens show.

Add new abilities at the end of the file: a saved character remembers an ability by its place.

## Classes

A class is one of the game's five with other abilities, starting values and texts. It is on the class list when you make
a character, alone or together.

```ini
[class Frost Knight]
base = Warrior
description = A warrior who fights with ice.
strengths = Tough, and strikes from afar.
weaknesses = Always short of mana.
strength = 2
intelligence = 3
abilities = Ice Lance, -, -, Cone of Frost
```

| Key | What |
|---|---|
| `base` | Warrior, Cleric, Shadow Knight, Ranger or Wizard: the items it can use and the shape of its ability tree |
| `description`, `strengths`, `weaknesses` | The texts beside the class list |
| `strength`, `intelligence`, `dexterity`, `stamina` | Added to the starting values |
| `abilities` | What the places of the tree hold, by the level they need; `-` keeps the base class's own |

`abilities` takes your own abilities, every base above, and these: Dodge, Fire Storm, Riposte, Regeneration, Ranger
Critical Hit, Ground Pound, Harm Touch, Fire Arrow, Cold Arrow, Poison Arrow, Multi Fire, Explode Arrow, Archery, Critical
Hit, Life Tap. Blunt and Slashing stay where they are.

A saved character remembers its class by name. With the class gone from the file, or renamed, it plays on as the base
class.

## Limits

200 items, 7 abilities and 5 classes. Names: 40 letters for an item, 24 for an ability, 13 for a class; texts 100 or
fewer. Only plain letters, digits and signs. New models, pictures and spell effects are not possible: everything is built
from what is on your disc.
