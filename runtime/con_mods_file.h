// mods.ini: the player's own loot items, abilities and classes, read into plain structs. No game code here
// (tests/con_mods_tests.cpp); con_mods.cpp puts them in the game. docs/MODS.md is the player's guide.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <istream>
#include <string>
#include <string_view>
#include <vector>

namespace con::mods
{
    enum class Rarity { Common, Magic, Rare, Unique, Legendary };
    constexpr std::array<std::string_view, 5> kRarities = {"common", "magic", "rare", "unique", "legendary"};

    constexpr size_t kMaxItems = 200, kMaxAbilities = 7, kMaxClasses = 5; // abilities: the free places in the game's skill table
    constexpr size_t kMaxAttributes = 4, kMaxItemName = 40, kMaxName = 24, kMaxClassName = 13, kMaxText = 100, kMaxLine = 45;

    // The game's skills by number. `copy`: a player can cast it and nothing in the game looks it up by that number, so a
    // changed copy works. `tree`: some class learns it.
    struct Skill
    {
        std::string_view name;
        bool copy, tree;
    };
    constexpr std::array<Skill, 62> kSkills = {{
        {"", false, false}, {"Wizard Beam", true, true}, {"Dodge", false, true}, {"Resist Poison", false, false},
        {"Disease Bolt", true, true}, {"Disease Shield", true, true}, {"Disease Trail", true, true},
        {"Fire Storm", false, true}, {"Fire Flares", true, true}, {"Riposte", false, true}, {"Blessed", true, true},
        {"Summon Skeleton", true, true}, {"Lightning Weapons", true, true}, {"Fire Weapons", true, true},
        {"Cold Weapons", true, true}, {"Undead Shield", true, true}, {"Holy Strike", true, true},
        {"Hammer of Wrath", true, true}, {"Cone of Fire", true, true}, {"Regeneration", false, true},
        {"Blinding Light", true, true}, {"Repulse Undead", true, true}, {"Dismiss Undead", true, true},
        {"Shock of Frost", true, true}, {"", false, false}, {"", false, false}, {"", false, false}, {"", false, false},
        {"", false, false}, {"", false, false}, {"", false, false}, {"Cleric Root", true, true},
        {"Entangle", true, true}, {"Ranger Critical Hit", false, true}, {"Shield Bash", true, true},
        {"Charge", true, true}, {"Darkness", true, true}, {"Shock", true, true}, {"Ground Pound", false, true},
        {"Convert Enemy", true, true}, {"Convert Undead", true, true}, {"Cyclone", true, true},
        {"Harm Touch", false, true}, {"Fire Arrow", false, true}, {"Cold Arrow", false, true},
        {"Poison Arrow", false, true}, {"Multi Fire", false, true}, {"Explode Arrow", false, true},
        {"Archery", false, true}, {"Bash", true, true}, {"Minor Healing", true, true}, {"Ancestral Call", true, true},
        {"Root", true, true}, {"Critical Hit", false, true}, {"Holy Shield", true, true}, {"Healing", true, true},
        {"Cone of Frost", true, true}, {"Shock of Fire", true, true}, {"Frost Storm", true, true},
        {"Life Tap", false, true}, {"Blunt", false, false}, {"Slashing", false, false}, // every class keeps its weapon skills
    }};

    constexpr std::array<std::string_view, 5> kClasses = {"Warrior", "Cleric", "Shadow Knight", "Ranger", "Wizard"};
    constexpr std::array<std::string_view, 4> kStatNames = {"strength", "intelligence", "dexterity", "stamina"};

    struct Item
    {
        std::string name, base;
        std::vector<std::string> attributes;
        int32_t low = 1, high = 99, line = 0;
        double chance = 1.0; // percent of the random finds
        Rarity rarity = Rarity::Legendary;
    };
    struct Ability
    {
        std::string name, description;
        int32_t base = 0, damage = 100, cost = 100, cooldown = 100, line = 0; // base: a skill number; the rest percent
    };
    struct Class
    {
        std::string name, description, strengths, weaknesses;
        int32_t base = -1, line = 0;        // the game's class number
        std::array<int32_t, 4> stats{};     // Strength, Intelligence, Dexterity, Stamina
        std::vector<int32_t> abilities;     // skill numbers, -1: the base class's own, <= -2: ability number -2 - i of this file
    };
    struct File
    {
        std::vector<Item> items;
        std::vector<Ability> abilities;
        std::vector<Class> classes;
        double legendaryChance = 1.0; // percent of the weapons and armor found
        int32_t legendaryPower = 100; // percent of their attributes' usual strength
        std::vector<std::string> errors;
    };

    inline std::string trim(std::string_view s)
    {
        while (!s.empty() && std::isspace(uint8_t(s.front())))
            s.remove_prefix(1);
        while (!s.empty() && std::isspace(uint8_t(s.back())))
            s.remove_suffix(1);
        return std::string(s);
    }

    inline std::string lower(std::string_view s)
    {
        std::string out(s);
        for (char &c : out)
            c = char(std::tolower(uint8_t(c)));
        return out;
    }

    // "Shock of Frost" and "shock_of_frost" are shockoffrost.
    inline std::string plain(std::string_view s)
    {
        std::string out;
        for (const char c : s)
            if (std::isalnum(uint8_t(c)))
                out += char(std::tolower(uint8_t(c)));
        return out;
    }

    inline int32_t skillNumber(std::string_view name)
    {
        const std::string wanted = plain(name);
        for (size_t i = 1; i < kSkills.size(); ++i)
            if (!wanted.empty() && plain(kSkills[i].name) == wanted)
                return int32_t(i);
        return 0;
    }

    inline int32_t classNumber(std::string_view name)
    {
        const std::string wanted = plain(name);
        const auto at = std::find_if(kClasses.begin(), kClasses.end(), [&](std::string_view c) { return plain(c) == wanted; });
        return at == kClasses.end() ? -1 : int32_t(at - kClasses.begin());
    }

    // A whole number from low to high.
    inline bool number(std::string_view s, int32_t low, int32_t high, int32_t &out)
    {
        const std::string text = trim(s);
        const size_t start = !text.empty() && (text[0] == '-' || text[0] == '+');
        if (text.size() == start || text.size() > start + 6 || text.find_first_not_of("0123456789", start) != std::string::npos)
            return false;
        const int32_t value = std::stoi(text);
        if (value < low || value > high)
            return false;
        out = value;
        return true;
    }

    // The attributes the game's item reader knows: d is a number; how the launcher's editor calls it.
    struct Form
    {
        std::string_view word, title;
    };
    constexpr std::array<Form, 41> kForms = {{
        {"firedamaged-d", "Fire damage"},
        {"colddamaged-d", "Cold damage"},
        {"shockdamaged-d", "Shock damage"},
        {"poisondamaged-d", "Poison damage"},
        {"damageincreased", "Damage increase %"},
        {"criticald", "Critical hit"},
        {"attackspeedd", "Attack speed (1 to 4)"},
        {"strengthbonusd", "Strength bonus"},
        {"intelligencebonusd", "Intelligence bonus"},
        {"dexteritybonusd", "Dexterity bonus"},
        {"staminabonusd", "Stamina bonus"},
        {"healthbonusd", "Health bonus"},
        {"manabonusd", "Mana bonus"},
        {"armorbonusd", "Armor bonus"},
        {"healthregenerationd", "Health regeneration"},
        {"manaregenerationd", "Mana regeneration"},
        {"resistfired", "Resist fire"},
        {"resistcoldd", "Resist cold"},
        {"resistpoisond", "Resist poison"},
        {"resistmagicd", "Resist magic"},
        {"resistdiseased", "Resist disease"},
        {"stunresistanced", "Stun resistance"},
        {"fireburstd,d-d", "Fire burst: chance, damage"},
        {"frostburstd,d-d", "Frost burst: chance, damage"},
        {"lightningburstd,d-d", "Lightning burst: chance, damage"},
        {"poisonburstd,d", "Poison burst: chance, damage"},
        {"undeadbonusd", "Bonus against undead"},
        {"undeaddestroyd", "Destroy undead"},
        {"requiredleveld", "Needs level"},
        {"requiredstrengthd", "Needs strength"},
        {"requiredintelligenced", "Needs intelligence"},
        {"requireddexterityd", "Needs dexterity"},
        {"requiredstaminad", "Needs stamina"},
        {"requiredbluntd", "Needs blunt"},
        {"requiredslashingd", "Needs slashing"},
        {"requiredclassd", "Needs class (number)"},
        {"costmodifierd", "Price change"},
        {"weightmodifierd", "Weight change"},
        {"meshd", "Model variant"},
        {"bugexploderd", "Bug exploder"},
        {"bugzapperd-d", "Bug zapper"},
    }};

    // Whether the game's item reader knows `s`: one of its attribute words, then its numbers (d is a number).
    inline bool attribute(std::string_view s)
    {
        std::string form;
        size_t digits = 0;
        for (const char c : s) {
            const bool digit = c >= '0' && c <= '9';
            digits = digit ? digits + 1 : 0;
            if (digits > 5)
                return false;
            if (digits < 2 || form == "attackspeedd")
                form += digit ? 'd' : c;
        }
        if (form == "attackspeedd" && (s.back() < '1' || s.back() > '4')) // steps, not percent: the game names no more
            return false;
        return s.find_first_of("0123456789") != std::string_view::npos &&
               std::any_of(kForms.begin(), kForms.end(), [&](const Form &f) { return f.word == form; });
    }

    // Goes with a class into its characters' saves, so it depends on the name alone.
    inline int16_t classMark(std::string_view name)
    {
        uint32_t h = 2166136261u;
        for (const char c : plain(name))
            h = (h ^ uint8_t(c)) * 16777619u;
        return int16_t((h ^ h >> 15) % 32000u + 1u);
    }

    inline std::vector<std::string> split(std::string_view s, std::string_view separators)
    {
        std::vector<std::string> out;
        while (!s.empty()) {
            const size_t end = std::min(s.find_first_of(separators), s.size());
            if (std::string part = trim(s.substr(0, end)); !part.empty())
                out.push_back(std::move(part));
            s.remove_prefix(std::min(end + 1, s.size()));
        }
        return out;
    }

    // Everything usable in the file; what is not is left out and named in errors.
    inline File parse(std::istream &in)
    {
        File file;
        struct Named // resolved at the end: a class may name an ability further down
        {
            size_t owner;
            std::vector<std::string> names;
            int32_t line;
        };
        std::vector<Named> lists;
        enum { None, Skip, OfItem, OfAbility, OfClass, OfLegendary } section = None;
        int32_t at = 0;
        const auto wrong = [&](int32_t line, const std::string &what) {
            file.errors.push_back("line " + std::to_string(line) + ": " + what);
        };
        for (std::string raw; std::getline(in, raw);) {
            ++at;
            if (at == 1 && raw.starts_with("\xef\xbb\xbf")) // Notepad's mark
                raw.erase(0, 3);
            const std::string line = trim(std::string_view(raw).substr(0, raw.find_first_of("#;")));
            if (line.empty())
                continue;
            if (std::any_of(line.begin(), line.end(), [](char c) { return uint8_t(c) < 32 || uint8_t(c) > 126; })) {
                wrong(at, "only plain letters, digits and signs work here");
                if (line.front() == '[')
                    section = Skip;
                continue;
            }
            if (line.front() == '[') {
                section = Skip;
                const std::string head = trim(std::string_view(line).substr(1, line.find(']') - 1));
                const size_t space = head.find(' ');
                const std::string kind = lower(head.substr(0, space));
                const std::string name = space == std::string::npos ? "" : trim(std::string_view(head).substr(space));
                const auto taken = [&](const auto &list) {
                    return std::any_of(list.begin(), list.end(), [&](const auto &e) { return plain(e.name) == plain(name); });
                };
                if (line.back() == ']' && kind == "legendary" && name.empty())
                    section = OfLegendary;
                else if (line.back() != ']' || plain(name).empty())
                    wrong(at, "a section looks like [item Name], [ability Name] or [class Name]");
                else if (const size_t most = kind == "item" ? kMaxItemName : kind == "class" ? kMaxClassName : kMaxName; name.size() > most)
                    wrong(at, "the name is too long (at most " + std::to_string(most) + " characters)");
                else if (kind == "item" ? taken(file.items) : kind == "ability" ? taken(file.abilities) : taken(file.classes))
                    wrong(at, "there already is " + kind + " " + name);
                else if (kind == "item") {
                    if (file.items.size() >= kMaxItems)
                        wrong(at, "at most " + std::to_string(kMaxItems) + " items");
                    else {
                        Item &made = file.items.emplace_back();
                        made.name = name;
                        made.line = at;
                        section = OfItem;
                    }
                } else if (kind == "ability") {
                    if (file.abilities.size() >= kMaxAbilities)
                        wrong(at, "at most " + std::to_string(kMaxAbilities) + " abilities");
                    else if (skillNumber(name))
                        wrong(at, "the game already has an ability called " + name);
                    else {
                        Ability &made = file.abilities.emplace_back();
                        made.name = name;
                        made.line = at;
                        section = OfAbility;
                    }
                } else if (kind == "class") {
                    if (file.classes.size() >= kMaxClasses)
                        wrong(at, "at most " + std::to_string(kMaxClasses) + " classes");
                    else if (classNumber(name) >= 0)
                        wrong(at, "the game already has a class called " + name);
                    else {
                        Class &made = file.classes.emplace_back();
                        made.name = name;
                        made.line = at;
                        section = OfClass;
                    }
                } else
                    wrong(at, "a section looks like [item Name], [ability Name] or [class Name]");
                continue;
            }
            const size_t equals = line.find('=');
            if (equals == std::string::npos) {
                wrong(at, "expected name = value");
                continue;
            }
            const std::string key = lower(trim(std::string_view(line).substr(0, equals)));
            const std::string value = trim(std::string_view(line).substr(equals + 1));
            if (section == None)
                wrong(at, "this line comes before the first [section]");
            const auto percent = [&](int32_t &to, int32_t low) {
                std::string text = value;
                if (!text.empty() && text.back() == '%')
                    text.pop_back();
                if (!number(text, low, 1000, to))
                    wrong(at, key + " is a percentage from " + std::to_string(low) + " to 1000");
            };
            const auto text = [&](std::string &to, size_t most) {
                to = value.substr(0, most);
                if (value.size() > most)
                    wrong(at, key + " is cut off at " + std::to_string(most) + " characters");
            };
            const auto chance = [&](double &to) {
                std::string part = value;
                if (!part.empty() && part.back() == '%')
                    part = trim(std::string_view(part).substr(0, part.size() - 1));
                const size_t dot = part.find('.');
                int32_t whole = 0, tenths = 0;
                if (number(part.substr(0, dot), 0, 100, whole) && part.front() != '-' &&
                    (dot == std::string::npos || (part.size() == dot + 2 && number(part.substr(dot + 1), 0, 9, tenths))))
                    to = std::min(whole + tenths / 10.0, 100.0);
                else
                    wrong(at, "chance is a percentage from 0 to 100, such as 2 or 0.5");
            };
            if (section == OfLegendary) {
                if (key == "chance")
                    chance(file.legendaryChance);
                else if (key == "power")
                    percent(file.legendaryPower, 10);
                else
                    wrong(at, "[legendary] has chance and power, not " + key);
            } else if (section == OfItem) {
                Item &item = file.items.back();
                if (key == "base")
                    item.base = plain(value);
                else if (key == "attributes") {
                    item.attributes.clear();
                    for (std::string part : split(value, " +")) {
                        if (part.back() == ',')
                            part.pop_back();
                        part = lower(part);
                        if (part.empty())
                            continue;
                        if (!attribute(part))
                            wrong(at, "the game has no attribute " + part);
                        else if (item.attributes.size() >= kMaxAttributes)
                            wrong(at, "an item holds " + std::to_string(kMaxAttributes) + " attributes, left out " + part);
                        else
                            item.attributes.push_back(part);
                    }
                } else if (key == "level") {
                    const size_t dash = value.find('-');
                    int32_t low = 0, high = 0;
                    if (number(value.substr(0, dash), 1, 99, low) &&
                        (dash == std::string::npos ? (high = 99) > 0 : number(value.substr(dash + 1), low, 99, high)))
                        item.low = low, item.high = high;
                    else
                        wrong(at, "level is a range such as 5-20");
                } else if (key == "chance") {
                    chance(item.chance);
                } else if (key == "rarity") {
                    const auto found = std::find(kRarities.begin(), kRarities.end(), lower(value));
                    if (found == kRarities.end())
                        wrong(at, "rarity is common, magic, rare, unique or legendary");
                    else
                        item.rarity = Rarity(found - kRarities.begin());
                } else
                    wrong(at, "an item has base, attributes, level, chance and rarity, not " + key);
            } else if (section == OfAbility) {
                Ability &ability = file.abilities.back();
                if (key == "base") {
                    ability.base = skillNumber(value);
                    if (!ability.base || !kSkills[size_t(ability.base)].copy) {
                        ability.base = 0;
                        wrong(at, value + " cannot be the base of an ability (docs/MODS.md lists those that can)");
                    }
                } else if (key == "description")
                    text(ability.description, kMaxText);
                else if (key == "damage" || key == "power")
                    percent(ability.damage, 1);
                else if (key == "cost")
                    percent(ability.cost, 0);
                else if (key == "cooldown")
                    percent(ability.cooldown, 10);
                else
                    wrong(at, "an ability has base, description, power, cost and cooldown, not " + key);
            } else if (section == OfClass) {
                Class &c = file.classes.back();
                if (const auto stat = std::find(kStatNames.begin(), kStatNames.end(), key); stat != kStatNames.end()) {
                    if (!number(value, -10, 20, c.stats[size_t(stat - kStatNames.begin())]))
                        wrong(at, key + " is a bonus from -10 to 20");
                } else if (key == "base") {
                    c.base = classNumber(value);
                    if (c.base < 0)
                        wrong(at, "a class's base is Warrior, Cleric, Shadow Knight, Ranger or Wizard");
                } else if (key == "description")
                    text(c.description, kMaxLine);
                else if (key == "strengths")
                    text(c.strengths, kMaxLine);
                else if (key == "weaknesses")
                    text(c.weaknesses, kMaxLine);
                else if (key == "abilities") {
                    std::erase_if(lists, [&](const Named &n) { return n.owner == file.classes.size() - 1; });
                    lists.push_back({file.classes.size() - 1, split(value, ","), at});
                } else
                    wrong(at, "a class has base, description, strengths, weaknesses, strength, intelligence, dexterity, stamina "
                              "and abilities, not " + key);
            }
        }
        std::erase_if(file.items, [&](const Item &item) {
            if (!item.base.empty() && !item.attributes.empty())
                return false;
            wrong(item.line, item.name + " needs a base and at least one attribute");
            return true;
        });
        // An ability without a base keeps its number, so those after it do not change places in saved games.
        for (const Ability &ability : file.abilities)
            if (!ability.base)
                wrong(ability.line, ability.name + " needs a base");
        for (const Named &list : lists)
            for (const std::string &name : list.names) {
                int32_t number = name == "-" ? -1 : skillNumber(name);
                if (number > 0 && !kSkills[size_t(number)].tree)
                    number = 0;
                for (size_t i = 0; i < file.abilities.size() && !number; ++i)
                    if (file.abilities[i].base && plain(file.abilities[i].name) == plain(name))
                        number = -2 - int32_t(i);
                if (!number)
                    wrong(list.line, "there is no ability " + name);
                file.classes[list.owner].abilities.push_back(number ? number : -1);
            }
        std::erase_if(file.classes, [&](const Class &c) {
            if (c.base >= 0)
                return false;
            wrong(c.line, c.name + " needs a base class");
            return true;
        });
        return file;
    }

    // The file as the launcher's editor saves it: parse gives the same back. Abilities keep their order.
    inline std::string write(const File &file)
    {
        const auto tenths = [](double value) {
            const int32_t n = int32_t(value * 10.0 + 0.5);
            return std::to_string(n / 10) + (n % 10 ? "." + std::to_string(n % 10) : "");
        };
        std::string out = "# Your own loot, abilities and classes, saved by CoN Editor. The guide: docs/MODS.md.\n"
                          "\n[legendary]\nchance = " + tenths(file.legendaryChance) + "\npower = " + std::to_string(file.legendaryPower) + "\n";
        const auto line = [&](std::string_view key, const std::string &value) {
            if (!value.empty())
                out += std::string(key) + " = " + value + "\n";
        };
        for (const Item &item : file.items) {
            out += "\n[item " + item.name + "]\n";
            line("base", item.base);
            std::string attributes;
            for (const std::string &attribute : item.attributes)
                attributes += (attributes.empty() ? "" : " ") + attribute;
            line("attributes", attributes);
            line("level", std::to_string(item.low) + "-" + std::to_string(item.high));
            line("chance", tenths(item.chance));
            line("rarity", std::string(kRarities[size_t(item.rarity)]));
        }
        for (const Ability &ability : file.abilities) {
            out += "\n[ability " + ability.name + "]\n";
            line("base", std::string(kSkills[size_t(ability.base)].name));
            line("description", ability.description);
            line("power", std::to_string(ability.damage));
            line("cost", std::to_string(ability.cost));
            line("cooldown", std::to_string(ability.cooldown));
        }
        for (const Class &c : file.classes) {
            out += "\n[class " + c.name + "]\n";
            line("base", c.base < 0 ? "" : std::string(kClasses[size_t(c.base)]));
            line("description", c.description);
            line("strengths", c.strengths);
            line("weaknesses", c.weaknesses);
            for (size_t i = 0; i < kStatNames.size(); ++i)
                line(kStatNames[i], std::to_string(c.stats[i]));
            std::string abilities;
            for (const int32_t ability : c.abilities)
                abilities += (abilities.empty() ? "" : ", ") + (ability == -1  ? "-"
                                                                : ability < -1 ? file.abilities[size_t(-2 - ability)].name
                                                                               : std::string(kSkills[size_t(ability)].name));
            line("abilities", abilities);
        }
        return out;
    }

    // The same for files that play the same: players online compare it. Not for comments or lines left out.
    inline uint32_t stamp(const File &file, std::string text)
    {
        text += write(file);
        uint32_t hash = 2166136261u;
        for (const char c : text)
            hash = (hash ^ uint8_t(c)) * 16777619u;
        return hash;
    }

    // Written as mods.ini when the player has none. Everything is switched off by its #.
    inline constexpr std::string_view kTemplate = R"(# Your own loot, abilities and classes for Champions of Norrath.
# Take the # off the lines of an example to use it, or write your own below. Start the game again after a change.
# A line the game cannot use is left out; why is in the game's log. Everyone in an online game needs the same file.
# CoN Editor, next to the launcher, edits this file too. Saving there leaves these notes out.
# The full guide, with every attribute and ability name: docs/MODS.md on the project's page.

# --- Legendary weapons and armor, orange: the game's own, now and then found with four strong attributes ---
# chance: how many of 100 weapons and armor pieces found are Legendary; 0 for none. power: 100 is the usual strength.
[legendary]
chance = 1
power = 100

# --- Loot: added to what monsters and chests drop ---
# base: one of the game's items; the game lists them in mods-items.txt, next to this file.
# attributes: up to four, with spaces between. attackspeed goes from 1 to 4.
# level: where it drops, from 1 (the start) to about 35. chance: how many of 100 finds become this one.
# rarity: common, magic, rare, unique or legendary, the colour of its beam.
#
#[item Frostbrand]
#base = longsword
#attributes = colddamage8-14 attackspeed2 strengthbonus3
#level = 1-35
#chance = 2
#rarity = legendary

# --- Abilities: a changed copy of one of the game's, to use in a class below ---
# power, cost and cooldown are percentages of the original's. Add new ones at the end of the file: saved
# characters remember an ability by its place.
#
#[ability Ice Lance]
#base = Shock of Frost
#description = A heavy lance of ice. Slow to cast, hits very hard.
#power = 200
#cost = 150
#cooldown = 150

# --- Classes: on the class list when you make a character ---
# base: Warrior, Cleric, Shadow Knight, Ranger or Wizard, which decides the items and the shape of the ability tree.
# abilities: put in the tree's places in order, instead of the base class's own. - keeps the original.
# strength, intelligence, dexterity, stamina: added to the starting values.
#
#[class Frost Knight]
#base = Warrior
#description = A warrior who fights with ice.
#strengths = Tough, and strikes from afar.
#weaknesses = Always short of mana.
#strength = 2
#intelligence = 3
#abilities = Ice Lance, -, -, Cone of Frost
)";
}
