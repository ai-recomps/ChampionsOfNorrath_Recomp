// mods.ini in the game: custom loot (items built by the game's own reader, rolled where it rolls its loot), abilities
// (copies of its skill objects in free places of its skill table) and classes (a base class with its own ability tree).
#include "con_mods.h"

#include "con_functions.h"

#include "bozo/context.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace con::mods
{
    namespace
    {
        // --- The game's items ---
        constexpr uint32_t kCreateRandom = 0x00104440u, kCreateNamedRandom = 0x00103f28u, kGetName = 0x00101c30u;
        constexpr uint32_t kItems = 0x0032b320u, kItemsEnd = 0x00331e20u, kNamedItems = 0x0031fbe0u, kItemSize = 0x40u, kItemType = 0x1du;
        constexpr uint32_t kDescription = 0x48u, kAffixes = 0x20u, kAttributes = 0x24u; // a description's bytes; prefix and suffix; attributes
        constexpr uint32_t kNameText = 0x00486ea0u;                // getName's answer
        constexpr uint32_t kRandom = 0x00483e5cu, kDifficulty = 0x00484cacu;
        constexpr uint32_t kInfoBox = 0x001b7398u, kInfoBoxEnd = 0x001b7940u, kFontStart = 0x00172bc8u;
        constexpr uint64_t kMagic = uint64_t(1) << 33; // a description's flag: it glows
        // A find made Legendary: the last value of its first attribute, which a bonus has no use for, is this.
        constexpr uint32_t kLegendaryAt = kAttributes + 6u;
        constexpr uint16_t kLegendary = 0x4c47;
        // --- Its skills ---
        constexpr uint32_t kSkillTable = 0x0034b440u, kSkillSize = 0x68u, kVtable = 0x60u, kVtableSize = 0x88u, kCostEntry = 0x38u;
        constexpr uint32_t kCooldown = 0x0cu, kPowerBase = 0x18u, kPowerStep = 0x24u, kSlashing = 61u;
        // The words of the skill table's neighbourhood nothing uses. The first five fit a byte.
        constexpr std::array<uint32_t, kMaxAbilities> kPlaces = {63, 127, 131, 135, 217, 762, 763};
        // The headset library's code: never run here (con_overrides.cpp), so its memory is free, and its first word says what
        // is in it. One of its functions stands for our skills' getEnergyCost.
        constexpr uint32_t kStore = 0x002e90a0u, kStride = 0x220u, kObjects = kStore + 0x10u;
        constexpr uint32_t kOwnVtable = 0x70u, kOwnKey = 0x100u, kOwnName = 0x110u, kOwnText = 0x150u;
        constexpr uint32_t kEnergyCost = 0x002ea448u;
        static_assert(kOwnName + (kMaxName + 1) * 2 <= kOwnText && kOwnText + (kMaxText + 1) * 2 <= kStride);
        static_assert(kObjects + kMaxAbilities * kStride <= 0x002eae08u);
        // --- Its players and ability trees ---
        constexpr uint32_t kRunTree = 0x001bf1a8u, kDrawBranch = 0x001c0760u, kGetRank = 0x001ac260u;
        constexpr uint32_t kPlayers = 0x00408600u, kPlayerSize = 0x5db0u, kPlayerClass = 0x50u, kStats = 0x78u;
        constexpr uint32_t kSpells = 0x55d8u, kSpellSize = 0x68u, kSpellCount = 15u;
        constexpr uint32_t kRanks = 0x5ca0u, kRankCount = 64u; // pairs of skill and rank, -1 after the last
        constexpr uint32_t kTreePlayer = 0x004281dcu, kTreePlayerSize = 0x74u;
        constexpr std::array<uint32_t, 5> kTrees = {0x00469328u, 0x004697d8u, 0x00469580u, 0x00469a30u, 0x00469058u}; // by class
        constexpr uint32_t kNodeSize = 0x28u, kNodeSkill = 8u, kNodeParent = 0x18u, kNodeX = 0x20u, kNodeY = 0x24u;
        constexpr uint32_t kTreePictures = 0x00469d08u, kInventoryLump = 0x00468c80u; // names, by class
        constexpr uint32_t kInventory = 0x00427288u, kInventoryScroll = 0x28u;
        constexpr uint32_t kLumpFind = 0x00165dc0u, kTextureDrawClipped = 0x0016e860u;
        constexpr int32_t kIconSize = 0x32, kPictureTop = 0x9e, kViewTop = 0x63, kViewBottom = 0x200;
        constexpr int16_t kMark = 32001; // no skill: the pair in a player's ranks that says which class of ours it is

        File g_file;
        std::filesystem::path g_names; // where the list of the game's items goes, once
        uint32_t g_stamp = 0;
        std::vector<std::pair<uint32_t, uint64_t>> g_treeWas; // the tree's words changed for the call now running
        std::vector<std::pair<int32_t, int32_t>> g_swapped;   // this player's: the base class's skill, the one in its place
        int32_t g_asked = -1, g_answered = -1;                // while a branch is drawn: rank of the first is the second's

        struct Built
        {
            uint32_t entry = 0; // 0: not usable
            std::array<uint8_t, kDescription> bytes{};
            bool anyMesh = true;
        };
        std::vector<Built> g_built;
        bool g_itemsReady = false;
        bool g_orange = false; // an item's box writes a Legendary's name next

        uint8_t *at(uint8_t *rdram, uint32_t address) { return rdram + (address & 0x1ffffffu); }
        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(value));
            return value;
        }
        template <typename T> void put(uint8_t *rdram, uint32_t address, T value) { std::memcpy(at(rdram, address), &value, sizeof(value)); }
        std::string_view word(const uint8_t *rdram, uint32_t address)
        {
            const char *text = reinterpret_cast<const char *>(rdram + (address & 0x1ffffffu));
            return {text, strnlen(text, 208)};
        }
        void putWide(uint8_t *rdram, uint32_t address, std::string_view text)
        {
            for (const char c : text) {
                put(rdram, address, uint16_t(uint8_t(c)));
                address += 2;
            }
            put(rdram, address, uint16_t(0));
        }
        void report(const std::string &what) { std::fprintf(stderr, "[con:mods] mods.ini: %s\n", what.c_str()); }

        void read(const std::filesystem::path &path)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return;
            std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.clear();
            in.seekg(0);
            g_file = parse(in);
            g_stamp = 2166136261u;
            for (const char c : bytes)
                g_stamp = (g_stamp ^ uint8_t(c)) * 16777619u;
            for (const std::string &error : g_file.errors)
                report(error);
            if (!g_file.items.empty() || !g_file.abilities.empty() || !g_file.classes.empty())
                std::fprintf(stderr, "[con:mods] %zu items, %zu abilities, %zu classes from mods.ini\n", g_file.items.size(),
                             g_file.abilities.size(), g_file.classes.size());
        }

        // --- Items ---
        uint32_t find(const uint8_t *rdram, uint32_t table, const std::string &base)
        {
            for (uint32_t entry = table; const uint32_t name = get<uint32_t>(rdram, entry); entry += kItemSize)
                if (const std::string_view text = word(rdram, name); text.substr(0, text.find('+')) == base)
                    return entry;
            return 0;
        }

        // A class's ability tree: level and skill of each place, by level.
        std::vector<std::pair<uint8_t, int32_t>> places(const uint8_t *rdram, size_t c)
        {
            std::vector<std::pair<uint8_t, int32_t>> nodes;
            for (uint32_t node = kTrees[c]; get<int32_t>(rdram, node + kNodeX) != -1; node += kNodeSize)
                if (const int32_t skill = int32_t(get<int64_t>(rdram, node + kNodeSkill)); get<uint8_t>(rdram, node) && skill < 60)
                    nodes.emplace_back(get<uint8_t>(rdram, node + 1), skill);
            std::stable_sort(nodes.begin(), nodes.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            return nodes;
        }

        // The names a [item] can have as its base, and the places of the ability trees, from the player's own disc.
        void writeNames(const uint8_t *rdram)
        {
            std::array<std::string, 3> lists; // by the game's item type
            for (const uint32_t table : {kItems, kNamedItems})
                for (uint32_t entry = table; const uint32_t name = get<uint32_t>(rdram, entry); entry += kItemSize) {
                    const std::string_view text = word(rdram, name);
                    if (const uint8_t type = get<uint8_t>(rdram, entry + kItemType); type < lists.size())
                        lists[type] += std::string(text.substr(0, text.find('+'))) + "\n";
                }
            std::ofstream out(g_names);
            out << "The names an [item] in mods.ini can have as its base.\n\n--- Weapons ---\n" << lists[0]
                << "\n--- Armor and shields ---\n" << lists[1] << "\n--- Potions, jewelry and the rest ---\n" << lists[2];
            for (size_t c = 0; c < kTrees.size(); ++c) {
                out << "\n--- The places of a " << kClasses[c] << "'s ability tree ---\n";
                for (const auto &[level, skill] : places(rdram, c))
                    out << kSkills[size_t(skill)].name << "\n";
            }
        }

        // The game's own reader: an item's words to its description at `out`.
        void make(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, const std::string &text, uint32_t out)
        {
            R5900Context own = *ctx; // on a context of its own it runs to its end (BozoEngine's kernel.md, 3b)
            const uint32_t frame = getRegU32(ctx, 29) - 0x800u, from = frame + 0x200u;
            std::memcpy(at(rdram, from), text.c_str(), text.size() + 1); // at most 200: four attributes and a name of the game's
            setRegU32(&own, 29, frame);
            setRegU32(&own, 31, kGetName);
            setRegU32(&own, 4, from);
            setRegU32(&own, 5, out);
            setRegU32(&own, 6, 0);
            setRegU32(&own, 7, 0);
            create__4itemPcPQ24item11descriptionii_0x105f60(rdram, &own, rt);
        }

        // Each item once through the game's own reader. A named item's name includes its attributes, so one of those as the
        // base only lends its looks and numbers.
        void buildItems(uint8_t *rdram, const R5900Context *ctx, Runtime *rt)
        {
            g_built.assign(g_file.items.size(), {});
            const uint32_t random = get<uint32_t>(rdram, kRandom);
            for (size_t i = 0; i < g_built.size(); ++i) {
                const Item &item = g_file.items[i];
                const uint32_t plainEntry = find(rdram, kItems, item.base);
                const uint32_t entry = plainEntry ? plainEntry : find(rdram, kNamedItems, item.base);
                if (!entry) {
                    report("line " + std::to_string(item.line) + ": the game has no item " + item.base + " for " + item.name);
                    continue;
                }
                std::string text = plainEntry ? item.base : "club";
                for (const std::string &attribute : item.attributes) {
                    text += "+" + attribute;
                    g_built[i].anyMesh &= !attribute.starts_with("mesh");
                }
                const uint32_t out = getRegU32(ctx, 29) - 0x700u;
                make(rdram, ctx, rt, text, out);
                if (!plainEntry) {
                    put(rdram, out, entry);
                    put(rdram, out + 4, get<uint16_t>(rdram, entry + 0xc));
                    put(rdram, out + 8, get<uint64_t>(rdram, entry + 0x28) & ~uint64_t(0xf800));
                }
                if (item.rarity == Rarity::Legendary)
                    put(rdram, out + 8, get<uint64_t>(rdram, out + 8) | kMagic);
                std::memcpy(g_built[i].bytes.data(), at(rdram, out), kDescription);
                g_built[i].entry = entry;
            }
            put(rdram, kRandom, random);
        }

        uint32_t random(uint8_t *rdram)
        {
            const uint32_t next = get<uint32_t>(rdram, kRandom) * 0x19660du + 0x3c6ef35fu;
            put(rdram, kRandom, next);
            return next >> 16;
        }

        // One of ours in place of the find the game is about to make up, by the game's shared dice: every player's game throws
        // the same.
        bool drop(uint8_t *rdram, R5900Context *ctx, uint32_t out, int32_t type)
        {
            const float level = get<float>(rdram, kDifficulty);
            const auto fits = [&](size_t i) {
                const Item &item = g_file.items[i];
                return g_built[i].entry && level >= float(item.low) && level < float(item.high) + 1.0f &&
                       (type == -1 || get<int8_t>(rdram, g_built[i].entry + kItemType) == type);
            };
            bool any = false;
            for (size_t i = 0; i < g_built.size(); ++i)
                any |= fits(i);
            if (!any)
                return false;
            double thrown = double(random(rdram)) / 655.36;
            for (size_t i = 0; i < g_built.size(); ++i) {
                if (!fits(i) || (thrown -= g_file.items[i].chance) >= 0.0)
                    continue;
                std::memcpy(at(rdram, out), g_built[i].bytes.data(), kDescription);
                const uint32_t meshes = uint32_t(get<uint64_t>(rdram, g_built[i].entry + 0x28) >> 11) & 31u;
                if (g_built[i].anyMesh && meshes)
                    put(rdram, out + 8, get<uint64_t>(rdram, out + 8) | uint64_t(random(rdram) % meshes) << 11);
                setReturnU32(ctx, 1);
                ctx->pc = getRegU32(ctx, 31);
                return true;
            }
            return false;
        }

        // Now and then the weapon or armor the game made up becomes Legendary: the same piece with four strong attributes for
        // the level played at, all by the shared dice.
        void promote(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t out)
        {
            const uint32_t entry = get<uint32_t>(rdram, out);
            if (g_file.legendaryChance <= 0.0 || entry < kItems || entry >= kItemsEnd || get<uint8_t>(rdram, entry + kItemType) > 1)
                return;
            if (double(random(rdram)) / 655.36 >= g_file.legendaryChance)
                return;
            // The game's named items go from about 5 to 45 at these levels.
            const double level = std::clamp(double(get<float>(rdram, kDifficulty)), 1.0, 50.0);
            const auto by = [&](double base, double perLevel) {
                return std::to_string(std::clamp(int32_t((base + perLevel * level) * g_file.legendaryPower / 100.0), 1, 999));
            };
            constexpr std::array<std::string_view, 4> kElements = {"fire", "cold", "shock", "poison"};
            constexpr std::array<std::string_view, 5> kResists = {"fire", "cold", "poison", "magic", "disease"};
            const uint32_t stat = random(rdram) % 4u, other = (stat + 1u + random(rdram) % 3u) % 4u;
            const auto bonus = [&](uint32_t which) { return "+" + std::string(kStatNames[which]) + "bonus" + by(5, 0.8); };
            const std::string_view name = word(rdram, get<uint32_t>(rdram, entry));
            std::string text = std::string(name.substr(0, name.find('+'))) + bonus(stat);
            if (get<uint8_t>(rdram, entry + kItemType) == 0) {
                text += "+" + std::string(kElements[random(rdram) % 4u]) + "damage" + by(4, 1.1) + "-" + by(7, 1.35);
                text += random(rdram) & 1u ? "+critical" + by(5, 0.25) : "+attackspeed" + std::to_string(std::min(1 + int32_t(level / 10.0), 4));
                text += random(rdram) & 1u ? bonus(other) : "+healthbonus" + by(10, 1.5);
            } else {
                text += bonus(other) + "+resist" + std::string(kResists[random(rdram) % 5u]) + by(6, 0.5);
                text += (random(rdram) & 1u ? "+healthbonus" : "+manabonus") + by(10, 1.5);
            }
            const uint64_t meshes = get<uint64_t>(rdram, out + 8) & 0xf800u;
            make(rdram, ctx, rt, text, out);
            put(rdram, out + 8, (get<uint64_t>(rdram, out + 8) & ~uint64_t(0xf800)) | meshes | kMagic);
            put(rdram, out + kLegendaryAt, kLegendary);
        }

        void createRandom(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t caller = getRegU32(ctx, 31);
            if ((caller >= kCreateNamedRandom && caller < kCreateRandom) || // it threw our dice already
                getRegU32(ctx, 7) != ~0u)
                return createRandom__4itemPQ24item11descriptioniiii_0x104440(rdram, ctx, rt);
            const uint32_t out = getRegU32(ctx, 4);
            if (drop(rdram, ctx, out, int32_t(getRegU32(ctx, 6))))
                return;
            createRandom__4itemPQ24item11descriptioniiii_0x104440(rdram, ctx, rt);
            if (!ctx->leaving && getRegU32(ctx, 2)) // 0: it found none
                promote(rdram, ctx, rt, out);
        }

        void createNamedRandom(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t out = getRegU32(ctx, 4);
            if (drop(rdram, ctx, out, int32_t(getRegU32(ctx, 6))))
                return;
            createNamedRandom__4itemPQ24item11descriptioniii_0x103f28(rdram, ctx, rt);
            if (!ctx->leaving && getRegU32(ctx, 2)) // 0: it found none
                promote(rdram, ctx, rt, out);
        }

        void getName(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t description = getRegU32(ctx, 4), back = getRegU32(ctx, 31), stack = getRegU32(ctx, 29);
            const Item *own = item(rdram, description);
            const bool tier = legendary(rdram, description);
            g_orange = tier && back >= kInfoBox && back < kInfoBoxEnd;
            if (!own && !tier)
                return getName__4itemPQ24item11descriptioni_0x101c30(rdram, ctx, rt);
            if (own)
                putWide(rdram, kNameText, own->name);
            else {
                // The piece's own name: the game's, for it without its attributes.
                const uint32_t bare = stack - 0x60u;
                std::memcpy(at(rdram, bare), at(rdram, description), kDescription);
                for (uint32_t slot = 0; slot < kMaxAttributes; ++slot)
                    put(rdram, bare + kAttributes + slot * 8, int16_t(-1));
                setRegU32(ctx, 4, bare);
                setRegU32(ctx, 29, bare);
                getName__4itemPQ24item11descriptioni_0x101c30(rdram, ctx, rt);
                if (ctx->leaving)
                    return;
                setRegU32(ctx, 29, stack);
                constexpr std::string_view kTitle = "Legendary ";
                size_t length = 0;
                while (length < 60 && get<uint16_t>(rdram, kNameText + uint32_t(length) * 2))
                    ++length;
                std::memmove(at(rdram, kNameText + uint32_t(kTitle.size()) * 2), at(rdram, kNameText), length * 2);
                put(rdram, kNameText + uint32_t(kTitle.size() + length) * 2, uint16_t(0));
                for (size_t i = 0; i < kTitle.size(); ++i)
                    put(rdram, kNameText + uint32_t(i) * 2, uint16_t(kTitle[i]));
            }
            setReturnU32(ctx, kNameText);
            ctx->pc = back;
        }

        // The box of an item asks for its name, then starts writing in its grey: red in the low byte, dimmed as it fades in.
        void fontStart(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (std::exchange(g_orange, false)) {
                const uint32_t grey = getRegU32(ctx, 6) & 0xffu;
                setRegU32(ctx, 6, 0x80000000u | grey / 8 << 16 | grey * 5 / 8 << 8 | std::min(grey * 5 / 4, 255u));
            }
            fontStart__FP4FontiUii_0x172bc8(rdram, ctx, rt);
        }

        // --- Abilities ---
        uint32_t object(size_t ability) { return kObjects + uint32_t(ability) * kStride; }

        void buildAbilities(uint8_t *rdram)
        {
            for (size_t i = 0; i < kPlaces.size(); ++i) {
                // A place without an ability gets a skill that does nothing when cast: a saved character may still have it.
                uint32_t to = get<uint32_t>(rdram, kSkillTable + kSlashing * 4);
                if (i < g_file.abilities.size() && g_file.abilities[i].base) {
                    const Ability &ability = g_file.abilities[i];
                    const uint32_t from = get<uint32_t>(rdram, kSkillTable + uint32_t(ability.base) * 4);
                    to = object(i);
                    std::memcpy(at(rdram, to), at(rdram, from), kSkillSize);
                    std::memcpy(at(rdram, to + kOwnVtable), at(rdram, get<uint32_t>(rdram, from + kVtable)), kVtableSize);
                    put(rdram, to + kVtable, to + kOwnVtable);
                    put(rdram, to + kOwnVtable + kCostEntry, uint32_t(0));
                    put(rdram, to + kOwnVtable + kCostEntry + 4, kEnergyCost);
                    const auto scaled = [](double value, int32_t percent) { return std::clamp(value * percent / 100.0, 0.0, 32767.0); };
                    put(rdram, to + kCooldown, uint16_t(scaled(get<uint16_t>(rdram, to + kCooldown), ability.cooldown)));
                    put(rdram, to + kPowerBase, int16_t(scaled(get<int16_t>(rdram, to + kPowerBase), ability.damage) + 0.5));
                    put(rdram, to + kPowerStep, get<float>(rdram, to + kPowerStep) * float(ability.damage) / 100.0f);
                    const std::string key = "mod" + std::to_string(i);
                    std::memcpy(at(rdram, to + kOwnKey), key.c_str(), key.size() + 1);
                    put(rdram, to, to + kOwnKey);
                    putWide(rdram, to + kOwnName, ability.name);
                    putWide(rdram, to + kOwnText, ability.description.empty() ? ability.name : ability.description);
                }
                put(rdram, kSkillTable + kPlaces[i] * 4, to);
            }
        }

        // getEnergyCost(skill, rank) of our copies: the original's, by our percentage.
        void energyCost(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t back = getRegU32(ctx, 31), index = (getRegU32(ctx, 4) - kObjects) / kStride;
            setReturnU32(ctx, 0);
            if (index < g_file.abilities.size() && g_file.abilities[index].base) {
                const uint32_t from = get<uint32_t>(rdram, kSkillTable + uint32_t(g_file.abilities[index].base) * 4);
                const uint32_t entry = get<uint32_t>(rdram, from + kVtable) + kCostEntry;
                setRegU32(ctx, 4, getRegU32(ctx, 4) + uint32_t(int32_t(get<int16_t>(rdram, entry))));
                setRegU32(ctx, 31, kEnergyCost);
                bozo_call_indirect(rdram, ctx, rt, get<uint32_t>(rdram, entry + 4));
                ctx->f[0] *= float(g_file.abilities[index].cost) / 100.0f;
                setRegU32(ctx, 31, back);
            }
            ctx->pc = back;
        }

        // --- Classes ---
        uint32_t record(uint32_t slot) { return kPlayers + slot * kPlayerSize; }

        int32_t rank(const uint8_t *rdram, uint32_t slot, int32_t skill)
        {
            for (uint32_t pair = record(slot) + kRanks, i = 0; i < kRankCount && get<int16_t>(rdram, pair) != -1; ++i, pair += 4)
                if (get<int16_t>(rdram, pair) == skill)
                    return get<int16_t>(rdram, pair + 2);
            return 0;
        }

        const Class *classOf(const uint8_t *rdram, uint32_t slot)
        {
            const int32_t mark = rank(rdram, slot, kMark);
            for (const Class &c : g_file.classes)
                if (mark && classMark(c.name) == mark && c.base == get<int32_t>(rdram, record(slot) + kPlayerClass))
                    return &c;
            return nullptr;
        }

        // The base class's skill nodes and what the class has there instead, by level as the tree shows them. An ability the
        // tree has already, or an earlier place took, stays out.
        std::vector<std::pair<int32_t, int32_t>> swaps(const uint8_t *rdram, const Class &c)
        {
            const auto nodes = places(rdram, size_t(c.base));
            std::vector<int32_t> now;
            for (const auto &[level, skill] : nodes)
                now.push_back(skill);
            std::vector<std::pair<int32_t, int32_t>> out;
            // Kept ones first, so that a list may put the base class's abilities in another order.
            std::vector<int32_t> wanted(now.size(), -1), taken;
            for (size_t i = 0; i < now.size() && i < c.abilities.size(); ++i)
                wanted[i] = c.abilities[i] <= -2 ? int32_t(kPlaces[size_t(-2 - c.abilities[i])]) : c.abilities[i];
            for (size_t i = 0; i < now.size(); ++i)
                if (wanted[i] == -1)
                    taken.push_back(now[i]);
            for (size_t i = 0; i < now.size(); ++i) {
                if (wanted[i] == -1 || wanted[i] == now[i])
                    continue;
                if (std::find(taken.begin(), taken.end(), wanted[i]) == taken.end()) {
                    taken.push_back(wanted[i]);
                    out.emplace_back(now[i], wanted[i]);
                }
            }
            return out;
        }

        int32_t swapped(int32_t skill)
        {
            for (const auto &[was, now] : g_swapped)
                if (was == skill)
                    return now;
            return skill;
        }

        void restoreTree(uint8_t *rdram)
        {
            for (auto it = g_treeWas.rbegin(); it != g_treeWas.rend(); ++it)
                put(rdram, it->first, it->second);
            g_treeWas.clear();
        }

        uint32_t nodeOf(const uint8_t *rdram, uint32_t tree, int32_t skill)
        {
            for (uint32_t node = tree; get<int32_t>(rdram, node + kNodeX) != -1; node += kNodeSize)
                if (get<uint8_t>(rdram, node) && get<int64_t>(rdram, node + kNodeSkill) == skill)
                    return node;
            return 0;
        }

        // The icons are part of one picture for each class's tree. A swapped ability's comes from the picture of the tree it
        // is in: that picture again, moved so that its icon is at the new place and cut to it, between the tree (depth 3)
        // and what the game draws on it (5).
        void drawIcons(uint8_t *rdram, R5900Context *ctx, Runtime *rt, const Class &c, uint32_t screen)
        {
            const uint32_t back = getRegU32(ctx, 31), stack = getRegU32(ctx, 29);
            const int32_t left = get<int32_t>(rdram, screen), scroll = get<int32_t>(rdram, screen + kInventoryScroll);
            for (const auto &[was, now] : g_swapped) {
                const auto place = std::find(kPlaces.begin(), kPlaces.end(), uint32_t(now));
                const int32_t skill = place == kPlaces.end() ? now : g_file.abilities[size_t(place - kPlaces.begin())].base;
                const uint32_t to = nodeOf(rdram, kTrees[size_t(c.base)], was);
                uint32_t from = 0, owner = 0;
                for (uint32_t i = 0; i < kTrees.size() && !from; ++i)
                    from = nodeOf(rdram, kTrees[i], skill), owner = i;
                if (!from || !to)
                    continue;
                const int32_t x = left + get<int32_t>(rdram, to + kNodeX), y = kPictureTop - scroll + get<int32_t>(rdram, to + kNodeY);
                const int32_t top = std::max(y, kViewTop), bottom = std::min(y + kIconSize, kViewBottom);
                if (top >= bottom)
                    continue;
                setRegU32(ctx, 29, stack - 0x40u);
                setRegU32(ctx, 31, kRunTree);
                setRegU32(ctx, 4, kInventoryLump);
                setRegU32(ctx, 5, get<uint32_t>(rdram, kTreePictures + owner * 4));
                bozo_call_indirect(rdram, ctx, rt, kLumpFind);
                if (const uint32_t picture = getRegU32(ctx, 2); picture && !ctx->leaving) {
                    const std::array<int32_t, 8> arguments = {int32_t(picture), x - get<int32_t>(rdram, from + kNodeX),
                                                              y - get<int32_t>(rdram, from + kNodeY), 4, int32_t(0x80808080u), x, top,
                                                              x + kIconSize};
                    for (uint32_t i = 0; i < arguments.size(); ++i)
                        setRegU32(ctx, 4 + i, uint32_t(arguments[i]));
                    put(rdram, stack - 0x40u, uint64_t(bottom));
                    put(rdram, stack - 0x38u, uint64_t(0));
                    put(rdram, stack - 0x30u, uint64_t(0));
                    setRegU32(ctx, 31, kRunTree);
                    bozo_call_indirect(rdram, ctx, rt, kTextureDrawClipped);
                }
                if (ctx->leaving)
                    return;
            }
            setRegU32(ctx, 29, stack);
            setRegU32(ctx, 31, back);
            ctx->pc = back;
        }

        // The game copies its trees each time it shows one, so the class's own is there for that call only.
        void runTree(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            restoreTree(rdram);
            g_swapped.clear();
            const uint32_t view = getRegU32(ctx, 4) * kTreePlayerSize, slot = get<uint32_t>(rdram, kTreePlayer + view);
            const Class *c = slot < 4 ? classOf(rdram, slot) : nullptr;
            if (c) {
                g_swapped = swaps(rdram, *c);
                std::vector<int64_t> skills;
                const uint32_t tree = kTrees[size_t(c->base)];
                for (uint32_t node = tree; get<int32_t>(rdram, node + kNodeX) != -1; node += kNodeSize)
                    if (get<uint8_t>(rdram, node))
                        skills.push_back(get<int64_t>(rdram, node + kNodeSkill));
                const auto change = [&](uint32_t address) {
                    const int64_t was = get<int64_t>(rdram, address);
                    if (std::find(skills.begin(), skills.end(), was) == skills.end() || swapped(int32_t(was)) == was)
                        return;
                    g_treeWas.emplace_back(address, uint64_t(was));
                    put(rdram, address, int64_t(swapped(int32_t(was))));
                };
                for (uint32_t node = tree; get<int32_t>(rdram, node + kNodeX) != -1; node += kNodeSize) {
                    if (get<uint8_t>(rdram, node))
                        change(node + kNodeSkill);
                    change(node + kNodeParent);
                }
            }
            statsRunSkillTree__Fi_0x1bf1a8(rdram, ctx, rt);
            restoreTree(rdram);
            if (c && !ctx->leaving)
                drawIcons(rdram, ctx, rt, *c, kInventory + view);
        }

        // The pipe below a learned ability, drawn by the skill that is there in the game's own tree.
        void drawBranch(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (getRegU32(ctx, 9))
                for (const auto &[was, now] : g_swapped)
                    if (getRegU32(ctx, 10) == uint32_t(now)) {
                        g_asked = was;
                        g_answered = now;
                        setRegU64(ctx, 10, uint64_t(int64_t(was)));
                        break;
                    }
            statsDrawSkillTreeBranch__Fiiiiiil_0x1c0760(rdram, ctx, rt);
            if (!ctx->leaving)
                g_asked = -1;
        }

        void getRank(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (g_asked >= 0 && int32_t(getRegU32(ctx, 5)) == g_asked)
                setRegU32(ctx, 5, uint32_t(g_answered));
            playerGetSkillRank__Fii_0x1ac260(rdram, ctx, rt);
        }
    }

    const File &file() { return g_file; }

    void setConfigDir(const std::string &dir)
    {
        if (dir.empty() || std::getenv("CON_MODS"))
            return;
        const auto path = std::filesystem::path(dir) / "mods.ini";
        std::error_code error;
        if (const auto names = std::filesystem::path(dir) / "mods-items.txt"; !std::filesystem::exists(names, error) && !error)
            g_names = names;
        if (!std::filesystem::exists(path, error) && !error)
            std::ofstream(path) << kTemplate;
        else
            read(path);
    }

    uint32_t text(const uint8_t *rdram, uint32_t key)
    {
        if (g_file.abilities.empty())
            return 0;
        const std::string_view text = word(rdram, key);
        if (text.size() != 9 || !text.starts_with("mod") || !(text.ends_with("_name") || text.ends_with("_desc")))
            return 0;
        const size_t index = size_t(text[3] - '0');
        return index < g_file.abilities.size() ? object(index) + (text.ends_with("_name") ? kOwnName : kOwnText) : 0;
    }

    const Item *item(const uint8_t *rdram, uint32_t description)
    {
        // Its table entry, no prefix or suffix and the same attributes; the values of an empty place are whatever was there.
        const auto same = [&](const Built &built) {
            const uint8_t *own = built.bytes.data(), *other = rdram + (description & 0x1ffffffu);
            if (!built.entry || std::memcmp(own, other, 4) || std::memcmp(own + kAffixes, other + kAffixes, 2))
                return false;
            for (uint32_t slot = kAttributes; slot < kAttributes + kMaxAttributes * 8; slot += 8)
                if (std::memcmp(own + slot, other + slot, own[slot] == 0xff && own[slot + 1] == 0xff ? 2 : 8))
                    return false;
            return true;
        };
        for (size_t i = 0; i < g_built.size(); ++i)
            if (same(g_built[i]))
                return &g_file.items[i];
        return nullptr;
    }

    bool legendary(const uint8_t *rdram, uint32_t description)
    {
        const uint32_t entry = get<uint32_t>(rdram, description);
        if (entry >= kItems && entry < kItemsEnd && get<uint16_t>(rdram, description + kLegendaryAt) == kLegendary &&
            get<uint16_t>(rdram, description + kAffixes) == 0xffffu)
            return true;
        const Item *own = item(rdram, description);
        return own && own->rarity == Rarity::Legendary;
    }

    int32_t original(int32_t skill)
    {
        for (size_t i = 0; i < g_file.abilities.size(); ++i)
            if (skill == int32_t(kPlaces[i]) && g_file.abilities[i].base)
                return g_file.abilities[i].base;
        return skill;
    }

    const Class *playerClass(const uint8_t *rdram, uint32_t slot) { return classOf(rdram, slot); }

    void become(uint8_t *rdram, uint32_t slot, size_t index)
    {
        const Class &c = g_file.classes[index];
        const uint32_t player = record(slot);
        for (uint32_t i = 0; i < 4; ++i)
            put(rdram, player + kStats + i * 4, std::max(get<int32_t>(rdram, player + kStats + i * 4) + c.stats[i], 1));
        // The abilities the base class starts with, where the class has others.
        const auto changed = swaps(rdram, c);
        const auto now = [&](int32_t skill) {
            for (const auto &[was, is] : changed)
                if (was == skill)
                    return is;
            return skill;
        };
        uint32_t pair = player + kRanks;
        for (uint32_t i = 0; i + 1 < kRankCount && get<int16_t>(rdram, pair) != -1; ++i, pair += 4)
            put(rdram, pair, int16_t(now(get<int16_t>(rdram, pair))));
        put(rdram, pair, kMark);
        put(rdram, pair + 2, classMark(c.name));
        for (uint32_t i = 0; i < kSpellCount; ++i) {
            const uint32_t spell = player + kSpells + i * kSpellSize;
            const int32_t was = get<int16_t>(rdram, spell + 0x20), is = now(was);
            if (was < 0 || was == is)
                continue;
            const uint8_t type = get<uint8_t>(rdram, get<uint32_t>(rdram, kSkillTable + uint32_t(is) * 4) + 8);
            put(rdram, spell + 0x20, int16_t(type == 3 ? -1 : is)); // one that is always on is not cast
            put(rdram, spell + 0x25, type);
        }
    }

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        restoreTree(rdram);
        g_asked = -1;
        // The skills' numbers are filled in once at the start (gameInitSkillRamps); a loaded state may be from another file.
        const uint32_t slashing = get<uint32_t>(rdram, kSkillTable + kSlashing * 4), first = get<uint32_t>(rdram, kSkillTable + 37 * 4);
        if (!slashing || !first || get<float>(rdram, first + kPowerStep) == 0.0f)
            return;
        if (get<uint32_t>(rdram, kStore) != g_stamp || !get<uint32_t>(rdram, kSkillTable + kPlaces[0] * 4)) {
            buildAbilities(rdram);
            put(rdram, kStore, g_stamp);
        }
        if (!std::exchange(g_itemsReady, true)) {
            buildItems(rdram, ctx, rt);
            if (!g_names.empty())
                writeNames(rdram);
        }
    }

    void install(bozo::port::Registry &runtime)
    {
        if (const char *path = std::getenv("CON_MODS"); path && *path)
            read(path);
        runtime.registerFunction(kCreateRandom, &createRandom);
        runtime.registerFunction(kCreateNamedRandom, &createNamedRandom);
        runtime.registerFunction(kGetName, &getName);
        runtime.registerFunction(kFontStart, &fontStart);
        runtime.registerFunction(kEnergyCost, &energyCost);
        runtime.registerFunction(kRunTree, &runTree);
        runtime.registerFunction(kDrawBranch, &drawBranch);
        runtime.registerFunction(kGetRank, &getRank);
    }
}
