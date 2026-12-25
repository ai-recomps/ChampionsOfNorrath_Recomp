// Race and class apart. The game picks one of ten characters (five heroes, male and female) and playerInit
// (0x1a1630) keeps that pick at player + 0x54, which the body uses (model, animations), and derives a class
// from it at + 0x50, which the skill tree, feat costs and inventory use.
// - Characters (RaceBarbarianMale...): 0-1 Barbarian, 2-3 Wood Elf, 4-5 High Elf, 6-7 Erudite, 8-9 Dark Elf.
// - Classes (skilltree*.tex order): 0 Warrior, 1 Cleric, 2 Shadow Knight, 3 Ranger, 4 Wizard.
// The selection box (playerSelectionTask, mode 1) shows "Race:" with the race name; Accept goes on to Change Appearance
// (mode 2) as before. Where Change Appearance's Accept fades out to Allocate Abilities (mode 3), the box comes back as
// "Class:" over a two-column list of the five classes (the d-pad or stick moves through it; the Sex rows make room)
// and a short description of the one picked (ours, shorter than the game's); Accept there goes on to Allocate
// Abilities, Back returns to Change Appearance.
// Two or more local players make their characters at the same time, on panels of our own: partyTask.
// The classes of mods.ini (con_mods.h) follow the five in both lists.
// The selection screen runs playerInit before the box, so the chosen class goes straight into the player record on
// Accept. CON_CLASS=<0..4, 5 on for mods.ini's> forces one class for every playerInit (testing), CON_RACE_CLASS_LOG=1 logs each one.
#include "con_functions.h"
#include "con_guest.h"
#include "con_mods.h"
#include "con_name.h"
#include "con_overlay.h"
#include "con_race_class.h"

#include "bozo/context.h"
#include "bozo/port.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace con::race_class
{
    namespace
    {
        constexpr uint32_t kPlayerInit = 0x001a1630u, kSelectionTask = 0x0027a658u, kRecompute = 0x001a5480u;
        constexpr uint32_t kPlayersAt = 0x408600u, kPlayerSize = 0x5db0u, kClass = 0x50u, kCharacter = 0x54u;
        constexpr int32_t kClasses = 5;
        // playerSelectionTask's globals (gp 0x4879f0): selectMode, curPlayer, the next mode and the
        // fade step that moves it (negative after Accept; the mode changes once the alpha reaches 0).
        constexpr uint32_t kSelectMode = 0x486cf8u, kNextMode = 0x486cfcu, kCurPlayer = 0x486cf0u, kFade = 0x486d44u;
        // Change Appearance's fade-out steps (gp-relative constants): after Accept and after Back.
        constexpr uint32_t kFadeAccept = 0x4822e0u, kFadeBack = 0x4822e4u;
        constexpr uint32_t kSelection = 0x438910u, kSelectionSize = 41u, kSelectionCharacter = 32u;
        constexpr uint32_t kHeroes = 0x437038u, kHeroSize = 636u, kHeroName = 4u, kHeroClassName = 8u;
        constexpr uint32_t kPads = 0x34beb8u, kPadSize = 88u, kPadRepeat = 8u, kPadPressed = 12u;
        constexpr uint32_t kAcceptButton = 0x48404cu, kBackButton = 0x484048u;
        constexpr uint32_t kLeft = 0x408000u, kRight = 0x802000u; // d-pad and stick, as the race list reads them
        constexpr uint32_t kUp = 0x101000u, kDown = 0x204000u;
        // Hero order (Barbarian, Wood Elf, High Elf, Erudite, Dark Elf) to class number.
        constexpr int32_t kHeroClass[kClasses] = {0, 3, 1, 4, 2};
        // The name pad (select mode 4): name length, grid cursor (-1 is Done), as doNamePad keeps them; it stops at 30.
        constexpr uint32_t kNameMode = 4u, kNameLength = 0x486d10u, kNameGrid = 0x486d0cu;
        constexpr int32_t kNameMax = 30;

        std::mutex g_keysMutex;
        std::string g_keys; // typed, for the next frame of the name pad
        std::atomic<int64_t> g_namingAt{0}; // steady_clock ms the name pad last ran

        int64_t now()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        int32_t g_forced = -1;
        bool g_log = false;

        bool g_inTask = false, g_classStep = false, g_confirmed = false, g_toClass = false, g_toAbilities = false;
        uint32_t g_lastMode = 0, g_lastHeld = 0;
        int32_t g_hero = 0;                       // the class shown: a hero index 0..4, from 5 on those of mods.ini
        int32_t g_chosen[4] = {-1, -1, -1, -1};   // per player, set on Accept in the class step: a class number, from 5 on those of mods.ini
        uint32_t g_character[4] = {~0u, ~0u, ~0u, ~0u}; // +0x54 still to put back after a re-init that left mid-call
        int32_t g_become[4] = {-1, -1, -1, -1};   // likewise, the class of mods.ini still to make of it
        std::vector<std::pair<uint32_t, uint16_t>> g_restore; // characters cut for one frame

        uint8_t *at(uint8_t *rdram, uint32_t address) { return rdram + (address & 0x1ffffffu); }
        template <typename T> T load(uint8_t *rdram, uint32_t address)
        {
            T v;
            std::memcpy(&v, at(rdram, address), sizeof(v));
            return v;
        }
        template <typename T> void store(uint8_t *rdram, uint32_t address, T v) { std::memcpy(at(rdram, address), &v, sizeof(v)); }
        uint32_t word(uint8_t *rdram, uint32_t address) { return load<uint32_t>(rdram, address); }
        uint16_t unit(uint8_t *rdram, uint32_t address) { return load<uint16_t>(rdram, address); }

        // The keys typed since last frame go into the current player's name; Enter presses Done.
        void typeName(uint8_t *rdram, uint32_t slot)
        {
            std::string keys;
            {
                std::lock_guard<std::mutex> lock(g_keysMutex);
                keys.swap(g_keys);
            }
            const uint32_t name = kSelection + slot * kSelectionSize;
            for (const char c : keys)
            {
                int32_t length = load<int32_t>(rdram, kNameLength);
                if (length < 0 || length > kNameMax)
                    return;
                if (c == 8 && length > 0)
                {
                    store<uint8_t>(rdram, name + --length, 0);
                    store(rdram, kNameLength, length);
                }
                else if (c == 13)
                {
                    const uint32_t pad = kPads + slot * kPadSize;
                    store(rdram, kNameGrid, -1);
                    store(rdram, pad + kPadPressed, word(rdram, pad + kPadPressed) | word(rdram, kAcceptButton));
                    return; // the rest waits: Done may leave the screen
                }
                else if (c != 8 && length < kNameMax)
                {
                    store<uint8_t>(rdram, name + length, uint8_t(c));
                    store<uint8_t>(rdram, name + length + 1, 0);
                    store(rdram, kNameLength, length + 1);
                }
            }
        }
        std::string text(uint8_t *rdram, uint32_t address)
        {
            const char *s = reinterpret_cast<const char *>(at(rdram, address));
            return std::string(s, strnlen(s, 64));
        }
        uint32_t units(uint8_t *rdram, uint32_t address)
        {
            uint32_t n = 0;
            while (address && n < 128 && unit(rdram, address + n * 2))
                ++n;
            return n;
        }

        uint32_t character(uint8_t *rdram)
        {
            const uint32_t slot = word(rdram, kCurPlayer);
            return static_cast<uint32_t>(static_cast<int8_t>(*at(rdram, kSelection + slot * kSelectionSize + kSelectionCharacter)));
        }

        // Texts by key, read once.
        std::unordered_map<std::string, uint32_t> g_texts;

        // textGetString's table read natively (0x1671F8: the key without '"', a one-at-a-time hash, linear probing over
        // 0x2000 entries), so the box's nested lookups run no guest code inside the override. 0 when the key is not there.
        // An answer given here must set pc to ra: the host otherwise makes the call again (after the exit dialog's Yes,
        // forever).
        constexpr uint32_t kTextTable = 0x006d8fa0u, kTextSlots = 0x2000u;

        uint32_t lookup(uint8_t *rdram, const std::string &raw)
        {
            if (const auto hit = g_texts.find(raw); hit != g_texts.end())
                return hit->second;
            std::string key;
            for (const char c : raw)
                if (c != '"')
                    key += c;
            int32_t h = 0;
            for (const char c : key)
            {
                h += static_cast<int8_t>(c);
                h += static_cast<int32_t>(static_cast<uint32_t>(h) << 10);
                h ^= h >> 6;
            }
            h += static_cast<int32_t>(static_cast<uint32_t>(h) << 3);
            h ^= h >> 11;
            for (uint32_t slot = static_cast<uint32_t>(h) & (kTextSlots - 1);; slot = (slot + 1) & (kTextSlots - 1))
            {
                const uint32_t entry = word(rdram, kTextTable + slot * 4);
                if (!entry)
                    return 0;
                if (text(rdram, entry) == key)
                    return g_texts[raw] = (entry + static_cast<uint32_t>(key.size()) + 2) & ~1u;
            }
        }

        uint32_t lookup(uint8_t *rdram, R5900Context *, Runtime *, uint32_t keyAt) { return lookup(rdram, text(rdram, keyAt)); }
        uint32_t lookup(uint8_t *rdram, R5900Context *, Runtime *, const std::string &key) { return lookup(rdram, key); }

        // The box's own texts: the race step's, and the class step's in place of the game's longer ones. The box draws
        // them during the task, so each is written for that frame into a long dialogue line nobody sees here, a part
        // of it per text, and put back once the task is done.
        constexpr const char16_t *kRaceTexts[kClasses][3] = {
            {u"Big, tough folk of frozen Halas.", u"+2 STR, +3 STA", u"Little use for magic."},
            {u"Quick tree-dwellers of Kelethin.", u"+4 DEX", u"Slight build."},
            {u"Wise, pious elves of Felwithe.", u"+2 INT, +2 STA", u"Slower than wood elves."},
            {u"Scholars of Erudin.", u"+4 INT", u"Frail body."},
            {u"Cunning elves of Neriak.", u"+2 INT, +2 DEX", u"Trusted by few."},
        };
        // By hero: Warrior, Ranger, Cleric, Wizard, Shadow Knight (shortened from the game's own).
        constexpr const char16_t *kClassTexts[kClasses][3] = {
            {u"Tank: takes and deals damage.", u"Any weapon. Kills restore mana.", u"Little magic. No mana regen at rest."},
            {u"Master of the bow.", u"Bow and melee combined.", u"Bow is weaker up close."},
            {u"Fighter with divine magic.", u"Smites undead, buffs the team.", u"Blunt weapons only."},
            {u"Pure spellcaster.", u"Long-range and area spells.", u"Weak in melee. No shields."},
            {u"Fighter with disease and pet spells.", u"Summons undead. Ranged spells.", u"Costly spells. Weak vs disease-immune foes."},
        };
        constexpr const char16_t *kRaceNames[kClasses] = {u"Barbarian", u"Wood Elf", u"High Elf", u"Erudite", u"Dark Elf"};
        constexpr const char16_t *kClassNames[kClasses] = {u"Warrior", u"Ranger", u"Cleric", u"Wizard", u"Shadow Knight"};

        // A pick from the class list: the five heroes' classes, then those of mods.ini.
        int32_t picks() { return kClasses + int32_t(con::mods::file().classes.size()); }
        int32_t listColumns() { return picks() > kClasses ? 1 : 2; }
        const con::mods::Class *custom(int32_t pick) { return pick < kClasses ? nullptr : &con::mods::file().classes[size_t(pick - kClasses)]; }
        int32_t classOf(int32_t pick) { return pick < kClasses ? kHeroClass[pick] : pick; }
        int32_t heroOf(int32_t pick)
        {
            const con::mods::Class *own = custom(pick);
            return own ? int32_t(std::find(std::begin(kHeroClass), std::end(kHeroClass), own->base) - std::begin(kHeroClass)) : pick;
        }
        std::u16string wide(std::string_view s) { return {s.begin(), s.end()}; }
        std::u16string nameOf(int32_t pick) { return custom(pick) ? wide(custom(pick)->name) : kClassNames[pick]; }
        std::u16string textOf(int32_t pick, uint32_t part)
        {
            const con::mods::Class *own = custom(pick);
            const std::string none, &text = !own ? none : part == 0 ? own->description : part == 1 ? own->strengths : own->weaknesses;
            return text.empty() ? kClassTexts[heroOf(pick)][part] : wide(text);
        }
        constexpr const char *kDonor = "yoursel87ad"; // 452 characters of a ferry captain's dialogue
        constexpr uint32_t kDonorPart = 150u;
        uint32_t g_donorUnits = 0; // measured before the first write (a written part ends the text early)

        uint32_t ownText(uint8_t *rdram, R5900Context *ctx, Runtime *rt, const char16_t *text, uint32_t part, uint32_t skip = 0)
        {
            const uint32_t donor = lookup(rdram, ctx, rt, std::string(kDonor));
            const uint32_t length = std::char_traits<char16_t>::length(text);
            if (donor && !g_donorUnits)
                while (g_donorUnits < 3 * kDonorPart && unit(rdram, donor + g_donorUnits * 2))
                    ++g_donorUnits;
            if (!donor || part * kDonorPart + skip + length + 1 > g_donorUnits || skip + length >= kDonorPart)
                return 0;
            const uint32_t to = donor + (part * kDonorPart + skip) * 2;
            for (uint32_t i = 0; i <= length; ++i)
            {
                g_restore.emplace_back(to + i * 2, unit(rdram, to + i * 2));
                store<uint16_t>(rdram, to + i * 2, i < length ? uint16_t(text[i]) : 0);
            }
            return to;
        }

        // The character sheet (runStats) picks "Barbarian Warrior" by race or class alone, from the game's five pairs: the
        // player's own race and class instead. 0 for any other call.
        uint32_t sheetName(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t from = getRegU32(ctx, 31), player = getRegU32(ctx, 22); // s6: its player record
            if (from != 0x1bd740u && from != 0x1bd760u)
                return 0;
            const uint32_t race = word(rdram, player + kCharacter) / 2, slot = (player - kPlayersAt) / kPlayerSize;
            const auto hero = std::find(std::begin(kHeroClass), std::end(kHeroClass), int32_t(word(rdram, player + kClass)));
            if (slot >= 4 || race >= uint32_t(kClasses) || hero == std::end(kHeroClass))
                return 0;
            const con::mods::Class *own = con::mods::playerClass(rdram, slot);
            std::u16string name = own ? wide(own->name) : kClassNames[hero - std::begin(kHeroClass)];
            const std::u16string full = std::u16string(kRaceNames[race]) + u" " + name;
            if (!own || full.size() <= 22) // the line's room; past it a class of ours stands alone
                name = full;
            return ownText(rdram, ctx, rt, name.c_str(), 0, slot * 32);
        }

        void selectionText(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t keyAt = getRegU32(ctx, 4);
            const uint32_t own = g_inTask && word(rdram, kSelectMode) == 1 ? character(rdram) : 10u;
            if (own >= 10)
                return textGetString__FPc_0x1671f8(rdram, ctx, rt);
            const std::string key = text(rdram, keyAt);
            const uint32_t ownHero = kHeroes + own * kHeroSize;
            const uint32_t shown = kHeroes + static_cast<uint32_t>(heroOf(g_hero) * 2) * kHeroSize + (own & 1u) * kHeroSize;
            const std::string prefix = text(rdram, word(rdram, ownHero)) + "_";

            uint32_t found;
            if (key == "selectClass") // "Race/Class:" becomes "Race:" or "Class:"
            {
                if (!g_classStep)
                    found = lookup(rdram, ctx, rt, std::string("selectRace"));
                else if ((found = lookup(rdram, ctx, rt, keyAt)))
                {
                    for (uint32_t i = 0, n = units(rdram, found); i < n; ++i)
                        if (unit(rdram, found + i * 2) == '/')
                        {
                            found += (i + 1) * 2;
                            break;
                        }
                }
            }
            else if (key == text(rdram, word(rdram, ownHero + kHeroName))) // "Barbarian Warrior"
            {
                if (g_classStep)
                {
                    // The class list in two columns, read across (hero order), where the value and the Sex rows were;
                    // drawn here because the value's fontStart is current. The game's own value line prints nothing.
                    constexpr int32_t kX = 50, kTop = 57, kColumn = 130, kLine = 17, kRows = 5;
                    uint32_t names[kClasses + con::mods::kMaxClasses];
                    const int32_t count = picks();
                    for (int32_t hero = 0; hero < count; ++hero)
                        if (!(names[hero] = hero < kClasses ? lookup(rdram, ctx, rt, word(rdram, kHeroes + hero * 2 * kHeroSize + kHeroClassName))
                                                            : ownText(rdram, ctx, rt, nameOf(hero).c_str(), uint32_t(hero) % 3, 60 + uint32_t(hero - kClasses) / 3 * 25)))
                            return textGetString__FPc_0x1671f8(rdram, ctx, rt);
                    const uint32_t colour = word(rdram, getRegU32(ctx, 28) - 0x1068u), alpha = colour & 0xff000000u;
                    // The game's own in two columns; a longer list in one that scrolls, as our names can be too wide for two.
                    const int32_t columns = listColumns(), from = columns == 1 ? std::clamp(g_hero - kRows / 2, 0, count - kRows) : 0;
                    const int32_t shown = std::min(count, columns * kRows);
                    for (int32_t i = 0; i < shown; ++i)
                        con::overlay::print(rdram, ctx, kX + (i % columns) * kColumn, kTop + (i / columns) * kLine, names[from + i],
                                            from + i == g_hero ? alpha | 0x808080u : alpha | 0x343837u);
                    // The value printed instead: a blank line per row of the list, so the rows below move down to make room.
                    if (!(found = ownText(rdram, ctx, rt, std::u16string(size_t((shown - 1) / columns), u'\n').c_str(), 0, 120)))
                        return;
                }
                else
                {
                    // The race alone: cut " <class>" off the end for this frame.
                    found = lookup(rdram, ctx, rt, keyAt);
                    const uint32_t className = found ? lookup(rdram, ctx, rt, word(rdram, ownHero + kHeroClassName)) : 0;
                    if (!className)
                        return textGetString__FPc_0x1671f8(rdram, ctx, rt);
                    const uint32_t length = units(rdram, found), classLength = units(rdram, className);
                    const uint32_t space = found + (length - classLength - 1) * 2;
                    if (classLength && classLength + 1 < length && unit(rdram, space) == ' ' &&
                        std::memcmp(at(rdram, space + 2), at(rdram, className), classLength * 2) == 0)
                    {
                        g_restore.emplace_back(space, ' ');
                        store<uint16_t>(rdram, space, 0);
                    }
                }
            }
            else if (g_classStep && (key == "selectSex" || key.starts_with("Sex"))) // the class list's room
            {
                if (!(found = lookup(rdram, ctx, rt, keyAt)))
                    return textGetString__FPc_0x1671f8(rdram, ctx, rt);
                found += units(rdram, found) * 2;
            }
            else if (key.compare(0, prefix.size(), prefix) == 0 &&
                     (key.ends_with("_description") || key.ends_with("_strengths") || key.ends_with("_weaknesses")))
            {
                const uint32_t part = key.ends_with("_description") ? 0u : key.ends_with("_strengths") ? 1u : 2u;
                const std::u16string own16 = g_classStep ? textOf(g_hero, part) : kRaceTexts[own / 2][part];
                if (!(found = ownText(rdram, ctx, rt, own16.c_str(), part)))
                    return textGetString__FPc_0x1671f8(rdram, ctx, rt);
            }
            else if (g_classStep && key.compare(0, prefix.size(), prefix) == 0) // other "bm_..." keys: the shown hero's
                found = lookup(rdram, ctx, rt, text(rdram, word(rdram, shown)) + "_" + key.substr(prefix.size()));
            else
                return textGetString__FPc_0x1671f8(rdram, ctx, rt);
            if (found)
            {
                setReturnU32(ctx, found);
                ctx->pc = getRegU32(ctx, 31); // answered natively: the call returns (else the host makes it again)
            }
            else
                textGetString__FPc_0x1671f8(rdram, ctx, rt);
        }

        // Puts back what a playerInit that left mid-call still owes a player.
        void finishInit(uint8_t *rdram)
        {
            for (uint32_t slot = 0; slot < 4; ++slot)
            {
                if (g_character[slot] != ~0u)
                    store(rdram, kPlayersAt + slot * kPlayerSize + kCharacter, std::exchange(g_character[slot], ~0u));
                if (g_become[slot] >= 0)
                    con::mods::become(rdram, slot, size_t(std::exchange(g_become[slot], -1)));
            }
        }

        // playerInit with class `chosen` (-1: the character's own). playerInit uses the character only to derive the
        // class and to store it at +0x54, so it runs with a same-sex character of the chosen class and the real one is
        // put back after: stats, feats and default equipment then all follow the chosen class.
        void initAs(uint8_t *rdram, R5900Context *ctx, Runtime *rt, int32_t chosen)
        {
            const uint32_t slot = getRegU32(ctx, 4), character = getRegU32(ctx, 5);
            const bool proxy = chosen >= 0 && slot < 4 && character < 10;
            const int32_t own = proxy && chosen >= kClasses ? chosen - kClasses : -1;
            if (own >= 0)
                chosen = custom(chosen)->base;
            if (proxy)
                for (uint32_t hero = 0; hero < kClasses; ++hero)
                    if (kHeroClass[hero] == chosen)
                        setRegU32(ctx, 5, hero * 2 + (character & 1u));
            playerInit__FiiPcScScScScT2_0x1a1630(rdram, ctx, rt);
            if (!proxy)
                return;
            g_character[slot] = character;
            g_become[slot] = own;
            if (!ctx->leaving) // else the dispatcher finishes the call: the rest next frame
                finishInit(rdram);
        }

        // The player re-made as playerSelectionEnforce makes it (its arguments, from the player's entry), with class
        // `chosen`. False when the guest code left mid-call: the caller must return at once.
        bool reinit(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t slot, int32_t chosen)
        {
            const uint32_t entry = kSelection + slot * kSelectionSize;
            const auto byte = [&](uint32_t address) { return static_cast<int64_t>(static_cast<int8_t>(*at(rdram, address))); };
            const uint32_t hero = kHeroes + static_cast<uint32_t>(byte(entry + kSelectionCharacter)) * kHeroSize + 16u;
            const int64_t look = byte(hero + 9) == byte(hero + 2) ? -1 : byte(entry + 33); // movz a3,-1 at 0x279f04
            const R5900Context saved = *ctx;
            const int64_t arguments[8] = {slot, byte(hero), entry, look, byte(entry + 34), byte(entry + 36),
                                          byte(entry + 35), entry + 37};
            for (int i = 0; i < 8; ++i)
                setRegU64(ctx, 4 + i, static_cast<uint64_t>(arguments[i]));
            initAs(rdram, ctx, rt, chosen);
            if (ctx->leaving)
                return false;
            *ctx = saved;
            return true;
        }

        // The task's texts put back (last first: a unit saved twice ends as the game's).
        void finishTask(uint8_t *rdram)
        {
            g_inTask = false;
            for (auto it = g_restore.rbegin(); it != g_restore.rend(); ++it)
                store(rdram, it->first, it->second);
            g_restore.clear();
        }

        // --- Local co-op: everyone makes a character at the same time ---
        // The game takes the players one after another (mode 6 between them). With two or more, its task is held in a
        // mode of no screen (9), where it still runs the room, the characters and the camera, and each player gets a
        // panel of ours driven by their own pad: look, class, abilities, name, ready. The room shows the character of
        // whoever changed theirs last. Once all are ready their entries go the game's way out (mode 5).
        constexpr uint32_t kHeldMode = 9u, kExitMode = 1u, kLeaveMode = 5u;
        constexpr uint32_t kMakeCount = 0x486002u, kMakeFirst = 0x486003u, kMakeNew = 0x486004u; // bytes
        constexpr uint32_t kExitQuestion = 0x486008u, kEnforce = 0x485ec0u; // playerSelectionEnforce does its work once when set
        constexpr uint32_t kFadingIn = 0x486d88u, kStartExitFade = 0x486d2eu, kRequestToExit = 0x486d1cu;
        constexpr uint32_t kLockAlpha = 0x486d08u, kFlareAlpha = 0x486d3cu, kBodyAlpha = 0x486d4cu;
        constexpr uint32_t kMoveTime = 0x486d34u, kMoveStep = 0x486d38u, kMoveScale = 0x486d40u;
        constexpr uint32_t kHairStyles = 0x8d5b38u, kHairColours = 0x8d5b48u, kBeards = 0x8d5b58u, kSkins = 0x8d5b68u; // by character
        constexpr uint32_t kStartStats = 0x422aa8u;                        // by the race's class, four words
        constexpr uint32_t kAcceptGlyph = 0x483f70u, kBackGlyph = 0x483f74u; // the buttons' characters in the font
        constexpr int32_t kStatPoints = 20, kStatMax = 100, kPartyNameMax = 14; // what a panel's width holds
        // The name keys, ten to a row; below them a row of space, erase and done, each as wide as three.
        constexpr char kGrid[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 \b\r";
        constexpr int32_t kGridKeys = sizeof(kGrid) - 1, kGridRow = 10, kGridWords = kGridKeys - 3;

        enum class Step { Look, Class, Stats, Name, Ready };
        struct Maker
        {
            Step step = Step::Look;
            int32_t row = 0, hero = 0, sex = 0, pick = 0, key = 0;
            int32_t skin = 0, hair = 0, colour = 0, beard = -1;
            int32_t stats[4] = {};
            std::string name;
            uint32_t held = ~0u; // buttons down when the panel appeared do not count
            int32_t heldFor = 0; // frames without a change: a direction held repeats

            uint32_t who() const { return uint32_t(hero * 2 + sex); }
        };
        // shortcut: not in save states (one loaded mid-creation starts everyone again), keep it in the state if that matters.
        Maker g_makers[4];
        bool g_making = false, g_leaving = false;
        uint32_t g_shown = 0, g_roomAt = 0, g_finish = 0; // the player shown, the character the camera is at, players done

        int32_t startStat(uint8_t *rdram, const Maker &m, int32_t i)
        {
            const uint32_t own = *at(rdram, kHeroes + m.who() * kHeroSize + 0x11u);
            return load<int32_t>(rdram, kStartStats + own * 16u + uint32_t(i) * 4u);
        }

        int32_t pointsLeft(uint8_t *rdram, const Maker &m)
        {
            int32_t left = kStatPoints;
            for (int32_t i = 0; i < 4; ++i)
                left -= m.stats[i] - startStat(rdram, m, i);
            return left;
        }

        // A look setting and its range for the character: skin, hair style, hair colour, beard.
        struct Setting
        {
            const char16_t *name;
            int32_t *value, low, count;
        };
        std::array<Setting, 4> settings(uint8_t *rdram, Maker &m)
        {
            const uint32_t hero = kHeroes + m.who() * kHeroSize;
            return {{{u"Skin", &m.skin, 0, *at(rdram, hero + 0x18u)},
                     {u"Hair", &m.hair, *at(rdram, hero + 0x12u) ? -1 : 0, *at(rdram, hero + 0x19u)},
                     {u"Hair Color", &m.colour, 0, *at(rdram, hero + 0x1au)},
                     {u"Beard", &m.beard, -1, *at(rdram, hero + 0x1bu)}}};
        }

        void newCharacter(uint8_t *rdram, Maker &m)
        {
            m.skin = m.colour = 0;
            m.hair = settings(rdram, m)[1].low;
            m.beard = -1;
            m.pick = m.hero;
            for (int32_t i = 0; i < 4; ++i)
                m.stats[i] = startStat(rdram, m, i);
        }

        int32_t cycle(int32_t value, int32_t by, int32_t low, int32_t count) { return low + (value - low + by + count) % count; }

        int32_t keyRow(int32_t key) { return key < kGridWords ? key / kGridRow : 4; }
        int32_t keyColumn(int32_t key) { return key < kGridWords ? key % kGridRow : (key - kGridWords) * 3; }
        int32_t moveKey(int32_t key, int32_t across, int32_t down)
        {
            key = cycle(key, across, 0, kGridKeys);
            if (!down)
                return key;
            const int32_t row = cycle(keyRow(key), down, 0, 5), column = keyColumn(key);
            return row == 4 ? kGridWords + std::min(column / 3, 2) : std::min(row * kGridRow + column, kGridWords - 1);
        }

        void letter(Maker &m, char c)
        {
            if (c == '\b')
            {
                if (!m.name.empty())
                    m.name.pop_back();
            }
            else if (c == '\r')
            {
                if (m.name.find_first_not_of(' ') != std::string::npos)
                    m.step = Step::Ready;
            }
            else if (int32_t(m.name.size()) < kPartyNameMax)
                m.name += c;
        }
        // The grid writes a name's usual case: a capital first, then small letters.
        char cased(const Maker &m, char c)
        {
            return c >= 'A' && c <= 'Z' && !m.name.empty() && m.name.back() != ' ' ? char(c + 32) : c;
        }

        // One frame of a player's pad. False: Back on the first step.
        bool makerInput(uint8_t *rdram, uint32_t slot, uint32_t held)
        {
            Maker &m = g_makers[slot];
            m.heldFor = held == m.held ? m.heldFor + 1 : 0;
            const bool repeat = m.heldFor >= 20 && m.heldFor % 5 == 0;
            const uint32_t pushed = held & ~(repeat ? m.held & ~(kLeft | kRight | kUp | kDown) : m.held);
            const uint32_t accept = word(rdram, kAcceptButton), back = word(rdram, kBackButton);
            m.held = held;
            const int32_t across = pushed & kLeft ? -1 : pushed & kRight ? 1 : 0, down = pushed & kUp ? -1 : pushed & kDown ? 1 : 0;
            const Step before = m.step;
            switch (m.step)
            {
            case Step::Look:
            {
                m.row = cycle(m.row, down, 0, 6);
                if (across)
                {
                    g_shown = slot;
                    if (m.row < 2)
                    {
                        m.row ? void(m.sex ^= 1) : void(m.hero = cycle(m.hero, across, 0, kClasses));
                        newCharacter(rdram, m);
                    }
                    else if (const Setting s = settings(rdram, m)[m.row - 2]; s.count > 1)
                        *s.value = cycle(*s.value, across, s.low, s.count);
                }
                if (pushed & accept)
                    m.step = Step::Class;
                else if (pushed & back)
                    return false;
                break;
            }
            case Step::Class:
                m.pick = cycle(m.pick, down, 0, picks());
                if (pushed & accept)
                    m.step = Step::Stats;
                else if (pushed & back)
                    m.step = Step::Look;
                break;
            case Step::Stats:
                m.row = cycle(m.row, down, 0, 4);
                if (across > 0 && pointsLeft(rdram, m) > 0 && m.stats[m.row] < kStatMax)
                    ++m.stats[m.row];
                else if (across < 0 && m.stats[m.row] > startStat(rdram, m, m.row))
                    --m.stats[m.row];
                if ((pushed & accept) && !pointsLeft(rdram, m))
                    m.step = Step::Name;
                else if (pushed & back)
                    m.step = Step::Class;
                break;
            case Step::Name:
                m.key = moveKey(m.key, across, down);
                if (pushed & accept)
                    letter(m, cased(m, kGrid[m.key]));
                else if ((pushed & back) && !m.name.empty())
                    letter(m, '\b');
                else if (pushed & back)
                    m.step = Step::Stats;
                break;
            case Step::Ready:
                if (pushed & back)
                    m.step = Step::Name;
                break;
            }
            if (m.step != before && m.step != Step::Ready)
                m.row = 0;
            return true;
        }

        // The player's selection entry, as the game's screens fill it.
        void writeEntry(uint8_t *rdram, uint32_t slot)
        {
            const Maker &m = g_makers[slot];
            const uint32_t entry = kSelection + slot * kSelectionSize;
            for (uint32_t i = 0; i < 32; ++i)
                store<uint8_t>(rdram, entry + i, i < m.name.size() ? uint8_t(m.name[i]) : 0);
            const int32_t bytes[] = {int32_t(m.who()), m.hair, m.colour, m.skin, m.beard, m.stats[0], m.stats[1], m.stats[2], m.stats[3]};
            for (uint32_t i = 0; i < std::size(bytes); ++i)
                store<int8_t>(rdram, entry + kSelectionCharacter + i, int8_t(bytes[i]));
        }

        // A guest function that never leaves, run on a context of its own below the task's stack.
        void aside(uint8_t *rdram, R5900Context *ctx, Runtime *rt, void (*call)(uint8_t *, R5900Context *, Runtime *), int32_t a, int32_t b)
        {
            R5900Context own = *ctx;
            setRegU32(&own, 29, getRegU32(ctx, 29) - 256u);
            setRegU32(&own, 4, uint32_t(a));
            setRegU32(&own, 5, uint32_t(b));
            call(rdram, &own, rt);
        }

        // The room: the camera to the shown player's character once its last move is over, and that character in their look.
        void showCharacter(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            Maker &m = g_makers[g_shown];
            const uint32_t who = m.who();
            store(rdram, kCurPlayer, g_shown);
            if (who != g_roomAt && load<float>(rdram, kMoveTime) == 0.0f)
            {
                aside(rdram, ctx, rt, &initPosition__Fii_0x27df00, int32_t(g_roomAt), int32_t(who));
                store(rdram, kMoveStep, 0.054f);
                store(rdram, kMoveScale, 1.0f);
                g_roomAt = who;
            }
            store<int8_t>(rdram, kHairStyles + who, int8_t(m.hair));
            store<int8_t>(rdram, kHairColours + who, int8_t(m.colour));
            store<int8_t>(rdram, kBeards + who, int8_t(m.beard));
            if (load<int8_t>(rdram, kSkins + who) != m.skin)
            {
                if (m.skin)
                    store<int8_t>(rdram, kSkins + who, int8_t(m.skin - 1)); // changeSkin steps from the last one
                aside(rdram, ctx, rt, &changeSkin__Fii_0x27eaf0, int32_t(who), m.skin ? 1 : 0);
            }
        }

        void drawPanel(uint8_t *rdram, const R5900Context *ctx, uint32_t slot, float x)
        {
            using con::overlay::box;
            constexpr float kWide = 152.0f, kIn = 7.0f;
            constexpr int32_t kTop = 212, kBottom = 428, kLine = 17;
            constexpr uint32_t kBright = 0x80808080u, kDim = 0x80484c4bu, kGold = 0x80206890u;
            Maker &m = g_makers[slot];
            const auto label = [&](float at, int32_t y, std::u16string_view s, uint32_t colour) {
                return con::overlay::label(rdram, ctx, 3, at, y - 8, s, colour); // the font hangs 8 below its line
            };
            const auto right = [&](int32_t y, std::u16string_view s, uint32_t colour) {
                label(x + kWide - kIn - label(0, 0, s, 0), y, s, colour);
            };
            const auto wrapped = [&](int32_t y, std::u16string_view s, uint32_t colour) {
                while (!s.empty())
                {
                    size_t end = s.size();
                    while (end && end != std::u16string_view::npos && label(0, 0, s.substr(0, end), 0) > kWide - 2 * kIn)
                        end = s.rfind(u' ', end - 1);
                    if (end == std::u16string_view::npos || !end)
                        end = s.size();
                    label(x + kIn, y, s.substr(0, end), colour);
                    s.remove_prefix(std::min(end + 1, s.size()));
                    y += kLine - 2;
                }
            };
            const auto bar = [&](int32_t y) { box(2, x + 3, float(y - 1), x + kWide - 3, float(y + kLine - 2), 0x70143850u); };
            const uint32_t edge = slot == g_shown ? kGold : 0x80302c28u; // gold: whose character the room shows
            box(1, x, float(kTop), x + kWide, float(kBottom), 0x60080604u);
            box(2, x, float(kTop), x + kWide, float(kTop + 2), edge);
            box(2, x, float(kBottom - 2), x + kWide, float(kBottom), edge);
            box(2, x, float(kTop), x + 2, float(kBottom), edge);
            box(2, x + kWide - 2, float(kTop), x + kWide, float(kBottom), edge);

            label(x + kIn, kTop + 7, u"Player " + wide(std::to_string(slot + 1)), slot == g_shown ? kGold : kBright);
            int32_t y = kTop + 30;
            const auto line = [&](int32_t row, std::u16string_view name, std::u16string_view value, bool usable = true) {
                if (row == m.row)
                    bar(y);
                label(x + kIn, y, name, row == m.row ? kBright : kDim);
                right(y, value, usable ? kBright : kDim);
                y += kLine;
            };
            switch (m.step)
            {
            case Step::Look:
            {
                line(0, u"Race", kRaceNames[m.hero]);
                line(1, u"Sex", m.sex ? u"Female" : u"Male");
                int32_t row = 2;
                for (const Setting &s : settings(rdram, m))
                    line(row++, s.name, s.count > 1 ? wide(std::to_string(*s.value - s.low + 1) + "/" + std::to_string(s.count)) : u"-", s.count > 1);
                wrapped(y + 4, kRaceTexts[m.hero][1], kGold);
                break;
            }
            case Step::Class:
            {
                constexpr int32_t kRows = 6; // the panel's room; a longer list scrolls
                const int32_t from = std::clamp(m.pick - kRows / 2, 0, std::max(picks() - kRows, 0));
                for (int32_t i = from; i < std::min(from + kRows, picks()); ++i, y += kLine)
                {
                    if (i == m.pick)
                        bar(y);
                    label(x + kIn, y, nameOf(i), i == m.pick ? kBright : kDim);
                }
                wrapped(y + 4, textOf(m.pick, 0), kGold);
                break;
            }
            case Step::Stats:
            {
                constexpr const char16_t *kStats[] = {u"Strength", u"Intelligence", u"Dexterity", u"Stamina"};
                for (int32_t i = 0; i < 4; ++i)
                    line(i, kStats[i], wide(std::to_string(m.stats[i])));
                y += 8;
                label(x + kIn, y, u"Points left", kGold);
                right(y, wide(std::to_string(pointsLeft(rdram, m))), kGold);
                break;
            }
            case Step::Name:
            {
                label(x + kIn, y, wide(m.name + "_"), kBright);
                y += kLine + 6;
                for (int32_t i = 0; i < kGridKeys; ++i)
                {
                    constexpr float kWordsAt[] = {0.0f, 57.0f, 95.0f}; // Space, Del, Done
                    const float at = x + kIn + (i < kGridWords ? float(keyColumn(i)) * 13.8f : kWordsAt[i - kGridWords]);
                    const int32_t top = y + keyRow(i) * kLine;
                    const char c = kGrid[i];
                    const std::u16string s = c == ' ' ? u"Space" : c == '\b' ? u"Del" : c == '\r' ? u"Done" : wide(std::string(1, cased(m, c)));
                    if (i == m.key)
                        box(2, at - 2, float(top - 1), at + label(0, 0, s, 0) + 2, float(top + kLine - 2), 0x80184868u);
                    label(at, top, s, i == m.key ? kBright : kDim);
                }
                break;
            }
            case Step::Ready:
                label(x + kIn, y, wide(m.name), kBright);
                label(x + kIn, y + kLine, kRaceNames[m.hero], kDim);
                label(x + kIn, y + 2 * kLine, nameOf(m.pick), kDim);
                label(x + kIn, y + 4 * kLine, u"Waiting...", kGold);
                break;
            }
            const std::u16string accept(1, char16_t(word(rdram, kAcceptGlyph))), back(1, char16_t(word(rdram, kBackGlyph)));
            const int32_t foot = kBottom - 21;
            if (m.step != Step::Ready && (m.step != Step::Stats || !pointsLeft(rdram, m))) // the points must be spent
                label(x + kIn, foot, accept + (m.step == Step::Name ? u"Pick" : u"Next"), kDim);
            right(foot, back + (m.step == Step::Name && !m.name.empty() ? u"Erase" : m.step == Step::Look ? u"Exit" : u"Back"), kDim);
        }

        // The task of a party of two or more. False: not ours, the game's own screens run.
        bool partyTask(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t mode = word(rdram, kSelectMode), first = *at(rdram, kMakeFirst), count = *at(rdram, kMakeCount);
            if (mode == 0 || mode == kLeaveMode || count < 2 || first + count > 4)
            {
                g_making = g_leaving = false;
                return false;
            }
            if (g_leaving) // the exit question is the game's, asked in its first mode
            {
                if (mode == kExitMode && word(rdram, kRequestToExit))
                {
                    playerSelectionTask__Fv_0x27a658(rdram, ctx, rt);
                    return true;
                }
                g_leaving = false; // answered No
                for (Maker &m : g_makers)
                    m.held = ~0u;
            }
            if (!g_making)
            {
                g_making = true;
                g_shown = first;
                g_finish = first;
                g_roomAt = character(rdram);
                for (uint32_t slot = first; slot < first + count; ++slot)
                {
                    g_makers[slot] = {};
                    g_makers[slot].hero = int32_t(slot % kClasses); // everyone starts as someone else
                    newCharacter(rdram, g_makers[slot]);
                }
                g_makers[first].hero = int32_t(g_roomAt / 2 % kClasses);
                newCharacter(rdram, g_makers[first]);
            }
            std::string keys;
            {
                std::lock_guard<std::mutex> lock(g_keysMutex);
                keys.swap(g_keys);
            }
            const bool ready = !*at(rdram, kFadingIn);
            bool all = ready;
            for (uint32_t slot = 0; slot < 4; ++slot)
            {
                const uint32_t pad = kPads + slot * kPadSize;
                const uint32_t held = word(rdram, pad + kPadRepeat) | word(rdram, pad + kPadPressed);
                store(rdram, pad + kPadRepeat, 0u); // the game's screens get none of it
                store(rdram, pad + kPadPressed, 0u);
                if (!ready || slot < first || slot >= first + count)
                    continue;
                if (!makerInput(rdram, slot, held))
                {
                    g_leaving = true;
                    store(rdram, kCurPlayer, first);
                    store(rdram, kRequestToExit, 1u);
                    store(rdram, kSelectMode, kExitMode);
                    return playerSelectionTask__Fv_0x27a658(rdram, ctx, rt), true;
                }
                if (slot == 0 && g_makers[0].step == Step::Name) // the PC keyboard is the first player's
                {
                    g_namingAt = now();
                    for (const char c : keys)
                        if (g_makers[0].step == Step::Name)
                            letter(g_makers[0], c == 8 ? '\b' : c == 13 ? '\r' : c);
                }
                all &= g_makers[slot].step == Step::Ready;
            }
            store(rdram, kSelectMode, kHeldMode);
            store(rdram, kLockAlpha, 1u);
            for (const uint32_t alpha : {kFade, kFlareAlpha, kBodyAlpha})
                store(rdram, alpha, 0.0f);
            for (uint32_t slot = first; slot < first + count; ++slot)
                writeEntry(rdram, slot);
            showCharacter(rdram, ctx, rt);
            if (all)
            {
                while (g_finish < first + count)
                {
                    const uint32_t slot = g_finish++;
                    g_chosen[slot] = classOf(g_makers[slot].pick);
                    if (!reinit(rdram, ctx, rt, slot, g_chosen[slot]))
                        return true; // left mid-call: the rest next frame
                }
                aside(rdram, ctx, rt, &hudResetFadeScreen__Fi_0x1c7da0, 0, 0);
                store(rdram, kSelectMode, kLeaveMode);
                store<uint8_t>(rdram, kStartExitFade, 1);
            }
            if (ready)
                for (uint32_t i = 0; i < count; ++i)
                    drawPanel(rdram, ctx, first + i, 7.0f + float(i) * 474.0f / float(count - 1));
            playerSelectionTask__Fv_0x27a658(rdram, ctx, rt);
            return true;
        }

        void selectionTask(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            finishTask(rdram);
            finishInit(rdram);
            if (partyTask(rdram, ctx, rt))
                return;
            // The box's fade-out always ends in Change Appearance (li a1,2 at 0x27b030): after the class step's Accept,
            // Allocate Abilities instead.
            if (g_toAbilities && g_lastMode == 1 && word(rdram, kSelectMode) == 2)
                store(rdram, kSelectMode, 3u);
            if (word(rdram, kSelectMode) != 1)
                g_toAbilities = false;
            const uint32_t mode = word(rdram, kSelectMode);
            // Change Appearance accepted (it saved the look and fades out to Allocate Abilities): back to the box first,
            // as the class step.
            if (mode == 2 && word(rdram, kNextMode) == 3 && load<float>(rdram, kFade) < 0.0f)
            {
                store(rdram, kNextMode, 1u);
                g_toClass = true;
            }
            if (mode == 1 && g_lastMode != 1)
            {
                g_classStep = g_toClass;
                g_toClass = g_confirmed = false;
                g_texts.clear();
                g_donorUnits = 0;
                const uint32_t player = word(rdram, kCurPlayer);
                if (g_classStep)
                {
                    g_hero = static_cast<int32_t>(character(rdram) / 2);
                    if (player < 4 && g_chosen[player] >= 0) // picked before: start on that class
                        for (int32_t hero = 0; hero < picks(); ++hero)
                            if (classOf(hero) == g_chosen[player])
                                g_hero = hero;
                }
                else if (player < 4)
                    g_chosen[player] = -1; // this player picks again
            }
            g_lastMode = mode;
            const uint32_t slot = word(rdram, kCurPlayer);
            const uint32_t own = character(rdram);
            if (mode == 1 && slot < 4 && own < 10 && g_classStep)
            {
                // The class step is ours: the game's race list gets no input (its Back would open the exit dialog).
                const uint32_t pad = kPads + slot * kPadSize;
                const uint32_t repeat = word(rdram, pad + kPadRepeat), pressed = word(rdram, pad + kPadPressed);
                const uint32_t accept = word(rdram, kAcceptButton), back = word(rdram, kBackButton);
                if (!g_confirmed && load<float>(rdram, kFade) == 0.0f)
                {
                    const uint32_t pushed = repeat & ~g_lastHeld; // +8 is held, not repeat: step once per push
                    const int32_t count = picks(), across = listColumns();
                    if (pushed & kLeft)
                        g_hero = (g_hero + count - 1) % count;
                    else if (pushed & kRight)
                        g_hero = (g_hero + 1) % count;
                    else if (pushed & kUp)
                        g_hero = g_hero >= across ? g_hero - across : count - 1 - (count - 1 - g_hero) % across; // a column, wrapping
                    else if (pushed & kDown)
                        g_hero = g_hero + across < count ? g_hero + across : g_hero % across;
                    if (pressed & (accept | back))
                    {
                        // Accept: on to Allocate Abilities as the class; Back: Change Appearance again. Fade out as
                        // Change Appearance does.
                        g_confirmed = true;
                        store(rdram, kNextMode, pressed & accept ? 3u : 2u);
                        store<float>(rdram, kFade, load<float>(rdram, pressed & accept ? kFadeAccept : kFadeBack));
                        if (pressed & accept)
                        {
                            g_toAbilities = true;
                            g_chosen[slot] = classOf(g_hero);
                            if (!reinit(rdram, ctx, rt, slot, g_chosen[slot]))
                                return; // left mid-call: this frame's task is skipped
                        }
                    }
                }
                g_lastHeld = repeat;
                store(rdram, pad + kPadRepeat, repeat & ~(kLeft | kRight | kUp | kDown));
                store(rdram, pad + kPadPressed, pressed & ~(back | accept));
            }
            if (mode == kNameMode && slot < 4)
            {
                g_namingAt = now();
                typeName(rdram, slot);
            }
            g_inTask = true;
            playerSelectionTask__Fv_0x27a658(rdram, ctx, rt);
            // Left mid-call (an event due, common in real time): the dispatcher draws the rest of the box after we return,
            // so the texts stay ours until the frame ends (frame()); put back now, that rest flashed the game's texts.
            if (!ctx->leaving)
                finishTask(rdram);
        }

        // Racial bonuses: base Strength, Intelligence, Dexterity, Stamina (+0x78...) per race, as the texts above say.
        // playerRecomputeAbilityModifiers rebuilds everything from the base (effective stats, health, mana, armor,
        // regeneration), so the bonus is added around it and taken off again: the saved base stays the game's.
        constexpr uint32_t kBase = 0x78u, kObject = 0x5570u;
        constexpr int32_t kRaceBonus[kClasses][4] = {{2, 0, 0, 3}, {0, 0, 4, 0}, {0, 2, 0, 2}, {0, 4, 0, 0}, {0, 2, 2, 0}};

        void applyBonus(uint8_t *rdram, int32_t sign)
        {
            for (uint32_t slot = 0; slot < 4; ++slot)
            {
                const uint32_t record = kPlayersAt + slot * kPlayerSize, race = word(rdram, record + kCharacter) / 2;
                if (!word(rdram, record + kObject) || race >= kClasses)
                    continue;
                for (uint32_t i = 0; i < 4; ++i)
                    if (const int32_t bonus = kRaceBonus[race][i])
                    {
                        const uint32_t address = record + kBase + i * 4;
                        store<int32_t>(rdram, address, load<int32_t>(rdram, address) + sign * bonus);
                    }
            }
        }

        void recompute(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            applyBonus(rdram, 1);
            runThrough(&playerRecomputeAbilityModifiers__Fv_0x1a5480, rdram, ctx, rt);
            applyBonus(rdram, -1);
        }

        // Only Erudites have robe models, and they have no others: anyone else in a robe is drawn with the Erudite ones
        // and an Erudite in armor with the Barbarian ones (getPicName, 0x1075f0). playerAllocateArmorCache (0x1955e8)
        // sizes a player's armor memory by the character's own models only, so a borrowed larger one ran over whatever
        // came next: a crash on entering the first level. Its ten memAlloc calls ask here for enough for both.
        constexpr uint32_t kMemAlloc = 0x00144368u, kArmorCaller = 0x00195924u;
        constexpr uint32_t kArmorModels = 0x486a70u, kArmorModelCount = 0x4845a8u; // rows of records, name, record count

        uint32_t borrowedArmorSize(uint8_t *rdram, uint32_t part, uint32_t character)
        {
            constexpr std::string_view kParts[] = {"body", "boots", "glove", "helmet", "leggings"};
            if (part >= std::size(kParts))
                return 0;
            const bool erudite = character / 2 == 3, female = character & 1;
            const std::string prefix = erudite ? female ? "bf_" : "bm_" : female ? "ef_" : "em_";
            const uint32_t models = word(rdram, kArmorModels), count = word(rdram, kArmorModelCount);
            uint32_t size = 0;
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t row = models + i * 12u, records = word(rdram, row);
                const std::string name = text(rdram, word(rdram, row + 4u));
                if (name.compare(0, prefix.size(), prefix) != 0 || name.find(kParts[part]) == std::string::npos)
                    continue;
                for (uint32_t k = 0; k < word(rdram, row + 8u); k += 2)
                    size = std::max(size, uint32_t(unit(rdram, records + k * 8u + 2u) + unit(rdram, records + k * 8u + 10u)) << 11);
            }
            return size;
        }

        void memAlloc(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (getRegU32(ctx, 31) == kArmorCaller)
            {
                // s0 points at this part's size in the caller's table at sp, which it stores after the call.
                const uint32_t sp = getRegU32(ctx, 29), entry = getRegU32(ctx, 16);
                const uint32_t size = std::max(getRegU32(ctx, 4),
                                               borrowedArmorSize(rdram, (entry - sp) / 4u, word(rdram, sp + 0xd0u)));
                store(rdram, entry, size);
                setRegU32(ctx, 4, size);
            }
            memAlloc__FiPc_0x144368(rdram, ctx, rt);
        }

        // A race's file only has the stances of its own classes: no spear stance for an elf, no bow for a High Elf. The
        // character's table (13 names a style) already holds the one-hand stance in their place, but with a weapon drawn
        // the player constructor (0x194930) and resetPlayerAnimations (0x1a1c98) look the idle up by name and store what
        // they get, found or not: with none, the animation loop at 0x160ee0 never ends and the first level freezes. Ask
        // for the one-hand idle where the table does.
        constexpr uint32_t kFindResource = 0x00165dc0u, kDrawnIdleNew = 0x00195010u, kDrawnIdleReset = 0x001a1dc8u;
        constexpr uint32_t kOneHandIdle = 0x00464b98u; // "ohw_idled.anm"

        void findResource(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t caller = getRegU32(ctx, 31);
            if (con::overlay::recording()) // nothing is drawn: a menu's pictures are not loaded for it
            {
                setReturnU32(ctx, 0);
                ctx->pc = caller;
                return;
            }
            if (caller == kDrawnIdleNew || caller == kDrawnIdleReset)
            {
                // v0 is the character's table; s2 or s1, times 8, the row of the player's style in it.
                const uint32_t row = getRegU32(ctx, 2) + getRegU32(ctx, caller == kDrawnIdleNew ? 18 : 17) * 8u;
                if (text(rdram, word(rdram, row + 0x40u)).starts_with("ohw_"))
                    setRegU32(ctx, 5, kOneHandIdle);
            }
            lumpFindResource__FPcT0_0x165dc0(rdram, ctx, rt);
        }

        void playerInit(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t slot = getRegU32(ctx, 4);
            const uint32_t caller = getRegU32(ctx, 31);
            const uint32_t record = kPlayersAt + slot * kPlayerSize;
            // playerSelectionEnforce re-makes every player from the selection: keep the class chosen there.
            const bool enforce = caller == 0x00279f08u && slot < 4 && g_chosen[slot] >= 0;
            initAs(rdram, ctx, rt, g_forced >= 0 ? g_forced : enforce ? g_chosen[slot] : -1);
            if (g_log && slot < 4 && !ctx->leaving)
                std::fprintf(stderr, "[con:race_class] player %u (from 0x%x): character %u, class %u\n", slot, caller,
                             word(rdram, record + kCharacter), word(rdram, record + kClass));
        }
    }

    // The selection box's texts; con::menu's textGetString override calls this in place of the game's.
    void textGetString(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        uint32_t own = con::mods::text(rdram, getRegU32(ctx, 4));
        if (!own)
            own = sheetName(rdram, ctx, rt);
        if (own)
        {
            setReturnU32(ctx, own);
            ctx->pc = getRegU32(ctx, 31);
            return;
        }
        selectionText(rdram, ctx, rt);
    }

    void beginAlone(uint8_t *rdram) // as the front end's new game does (0x1c9300)
    {
        store<uint8_t>(rdram, kMakeCount, 1);
        store<uint8_t>(rdram, kMakeFirst, 0);
        store<uint8_t>(rdram, kMakeNew, 1);
        store<uint32_t>(rdram, kExitQuestion, lookup(rdram, "selectExit"));
    }

    Choice choice(uint8_t *rdram)
    {
        Choice c{};
        std::memcpy(c.data(), at(rdram, kSelection), kSelectionSize);
        c[kSelectionSize] = uint8_t(int8_t(g_chosen[0]));
        return c;
    }

    void choose(uint8_t *rdram, uint32_t slot, const Choice &from)
    {
        Choice c = from;
        c[31] = 0;
        for (uint32_t i = 0; i < 31 && c[i]; ++i)
            if (c[i] < 32 || c[i] > 126)
                c[i] = '?';
        c[32] = std::min<uint8_t>(c[32], kClasses * 2 - 1);
        Maker m; // only for the ranges of that character's look
        m.hero = c[32] / 2, m.sex = c[32] % 2;
        const auto look = settings(rdram, m); // skin, hair, colour, beard
        constexpr uint32_t kAt[] = {35, 33, 34, 36};
        for (uint32_t i = 0; i < 4; ++i)
        {
            const int32_t low = look[i].low;
            c[kAt[i]] = uint8_t(int8_t(std::clamp<int32_t>(int8_t(c[kAt[i]]), low, low + std::max(look[i].count, 1) - 1)));
            c[37 + i] = std::min<uint8_t>(c[37 + i], kStatMax);
        }
        std::memcpy(at(rdram, kSelection + slot * kSelectionSize), c.data(), kSelectionSize);
        const int32_t chosen = int8_t(c[kSelectionSize]);
        g_chosen[slot] = chosen >= 0 && chosen < picks() ? chosen : -1;
    }

    Choice choiceOf(const uint8_t *record)
    {
        Choice c{};
        std::memcpy(c.data(), record, 31);
        uint32_t character, own;
        std::memcpy(&character, record + kCharacter, 4);
        std::memcpy(&own, record + kClass, 4);
        c[32] = uint8_t(character);
        const auto &classes = con::mods::file().classes;
        const con::mods::Class *made = con::mods::recordClass(record);
        c[kSelectionSize] = uint8_t(made ? kClasses + (made - classes.data()) : own);
        return c;
    }

    void make(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t slot)
    {
        reinit(rdram, ctx, rt, slot, g_chosen[slot]);
        finishInit(rdram);
    }

    void enforce(uint8_t *rdram, bool on) { store<uint32_t>(rdram, kEnforce, on ? 1u : 0u); }

    std::string describe(const Choice &c)
    {
        const int32_t race = std::min<int32_t>(c[32] / 2, kClasses - 1), chosen = int8_t(c[kSelectionSize]);
        std::string out(reinterpret_cast<const char *>(c.data()), strnlen(reinterpret_cast<const char *>(c.data()), 31));
        std::u16string kind = std::u16string(kRaceNames[race]) + u" ";
        for (int32_t pick = 0; pick < picks(); ++pick)
            if (classOf(pick) == (chosen < 0 ? kHeroClass[race] : chosen))
                kind += nameOf(pick);
        out += ", ";
        for (const char16_t c16 : kind)
            out += char(c16);
        return out;
    }

    // Once a frame: the selection texts put back after a task that left mid-call.
    void frame(uint8_t *rdram, R5900Context *, Runtime *)
    {
        finishTask(rdram);
    }

    void install(bozo::port::Registry &runtime)
    {
        if (const char *value = std::getenv("CON_CLASS"); value && *value)
        {
            const long chosen = std::strtol(value, nullptr, 10);
            g_forced = chosen >= 0 && chosen < picks() ? static_cast<int32_t>(chosen) : -1;
        }
        const char *log = std::getenv("CON_RACE_CLASS_LOG");
        g_log = log && *log && *log != '0';
        runtime.registerFunction(kPlayerInit, &playerInit);
        runtime.registerFunction(kSelectionTask, &selectionTask);
        runtime.registerFunction(kRecompute, &recompute);
        runtime.registerFunction(kMemAlloc, &memAlloc);
        runtime.registerFunction(kFindResource, &findResource);
    }
}

namespace con::name
{
    bool naming() { return race_class::now() - race_class::g_namingAt < 250; }

    void typed(char key)
    {
        if (!naming())
            return;
        std::lock_guard<std::mutex> lock(race_class::g_keysMutex);
        if (race_class::g_keys.size() < 64)
            race_class::g_keys += key;
    }
}
