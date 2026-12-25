// A save (BASLUS-20565_slotN on the card), as online play takes a character from it. The file is the game's save buffer
// at 0x81e240 as it is: a header, the camera, the jump gates, the map seen, then four players with their positions, the
// quests' state, and what is left of each level of this act. Nothing here touches the game: con_net.cpp puts the bytes in.
//
// Another player's save comes over the network: valid() is what keeps it from sending the game's loaders out of bounds.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace con::save_image
{
    using Bytes = std::vector<uint8_t>;

    constexpr uint32_t kAddress = 0x0081e240u, kSize = 0xb29c8u;
    // The header: the level's name in two parts, the first player's name after a tag (con_saves.cpp), player size and count,
    // difficulty.
    constexpr uint32_t kLevel = 0u, kLevelPart = 20u, kHeaderName = 76u, kHeaderNameBytes = 24u, kPlayerBytes = 0x68u, kHeaderCount = 0x6au,
                       kDifficulty = 0x6cu, kHeader = 0x70u;
    constexpr uint32_t kCount = 0x131cu;
    constexpr uint32_t kSlots = 0x1320u, kPlace = 14u, kRecord = 0x5db0u, kSlot = kPlace + kRecord; // each player: position, record
    constexpr uint32_t kState = (kSlots + 4 * kSlot + 3u) & ~3u, kStateSize = 0x24u; // entries: a name (32), a value; ends at an empty one
    constexpr uint32_t kLevels = 0x1b610u, kLevelSize = 0x18u, kLevelCount = 26u, kLevelData = 0x1b898u; // name (20) and size; the levels themselves
    // In a player's record.
    constexpr uint32_t kName = 0u, kNameBytes = 0x24u, kQuest = 0x24u, kQuestBytes = 0x20u, kStart = 0x44u, kStartBytes = 12u, kClass = 0x50u,
                       kCharacter = 0x54u, kRank = 0x59u, kBags = 0x148u, kBagSize = 0x1208u, kBagCount = 0x1200u, kItemSize = 0x48u, kBagItems = 64u,
                       kQuestLog = 0x4568u, kQuestLogBytes = 0x1004u, kObject = 0x5570u;
    constexpr uint32_t kItemTypes = 428u, kCharacters = 10u, kClasses = 5u;
    constexpr const char *kFinished = "gameComplete"; // the level of a save made after the last one: a character, but no world to go on in

    template <typename T> T get(const uint8_t *at)
    {
        T v;
        std::memcpy(&v, at, sizeof v);
        return v;
    }

    inline std::string text(const uint8_t *at, size_t most) { return {reinterpret_cast<const char *>(at), strnlen(reinterpret_cast<const char *>(at), most)}; }
    inline const uint8_t *record(const Bytes &save, uint32_t player) { return save.data() + kSlots + player * kSlot + kPlace; }
    inline bool finished(const Bytes &save) { return text(save.data() + kLevel, 20) == kFinished; }

    inline bool validRecord(const uint8_t *r)
    {
        if (!r[kName] || !std::memchr(r + kName, 0, kNameBytes) || !std::memchr(r + kQuest, 0, kQuestBytes) ||
            get<uint32_t>(r + kCharacter) >= kCharacters || get<uint32_t>(r + kClass) >= kClasses)
            return false;
        for (uint32_t bag = 0; bag < 3; ++bag)
        {
            const uint8_t *items = r + kBags + bag * kBagSize;
            const uint32_t count = get<uint32_t>(items + kBagCount);
            if (count > kBagItems)
                return false;
            for (uint32_t i = 0; i < count; ++i)
                if (get<uint32_t>(items + i * kItemSize) >= kItemTypes)
                    return false;
        }
        return true;
    }

    inline bool valid(const Bytes &save)
    {
        if (save.size() != kSize)
            return false;
        const uint8_t *d = save.data();
        const uint32_t players = get<uint32_t>(d + kCount);
        if (!d[kLevel] || !std::memchr(d + kLevel, 0, 20) || !std::memchr(d + kLevelPart, 0, 20) || get<uint16_t>(d + kPlayerBytes) != kRecord ||
            players < 1 || players > 4 || get<uint16_t>(d + kHeaderCount) != players || d[kDifficulty] > 3)
            return false;
        for (uint32_t i = 0; i < players; ++i)
            if (!validRecord(record(save, i)))
                return false;
        uint32_t at = kState;
        for (; d[at]; at += kStateSize)
            if (at + 2 * kStateSize > kLevels || !std::memchr(d + at, 0, 32))
                return false;
        uint32_t data = kLevelData; // a level: the sizes of its things and of its floor each before them, then its map
        for (uint32_t i = 0; i < kLevelCount && d[kLevels + i * kLevelSize]; ++i)
        {
            const uint8_t *level = d + kLevels + i * kLevelSize;
            const uint32_t size = get<uint32_t>(level + 20);
            if (!std::memchr(level, 0, 20) || size < 16 || size > kSize - data)
                return false;
            const uint32_t things = get<uint32_t>(d + data);
            if (things > size - 16 || get<uint32_t>(d + data + 8 + things) > size - 16 - things)
                return false;
            data += size;
        }
        return true;
    }

    // The save with `player` of it as its only one.
    inline Bytes alone(Bytes save, uint32_t player)
    {
        if (player)
            std::memmove(save.data() + kSlots, save.data() + kSlots + player * kSlot, kSlot);
        std::memset(save.data() + kSlots + kSlot, 0, 3 * kSlot);
        const uint32_t one = 1;
        std::memcpy(save.data() + kCount, &one, 4);
        std::memcpy(save.data() + kHeaderCount, &one, 2);
        return save;
    }

    // Most of a save is zeros: runs of them as a count, each followed by the count of the bytes that come next and those.
    inline Bytes pack(const Bytes &save)
    {
        constexpr size_t most = 0xffff, worth = 5;
        Bytes out;
        for (size_t at = 0; at < save.size();)
        {
            size_t zeros = 0, count = 0, tail = 0;
            while (at + zeros < save.size() && zeros < most && !save[at + zeros])
                ++zeros;
            at += zeros;
            while (at + count < save.size() && count < most && tail < worth)
                tail = save[at + count++] ? 0 : tail + 1;
            if (tail == worth)
                count -= tail;
            for (const size_t n : {zeros, count})
                out.push_back(uint8_t(n)), out.push_back(uint8_t(n >> 8));
            out.insert(out.end(), save.begin() + long(at), save.begin() + long(at + count));
            at += count;
        }
        return out;
    }

    // A save from what pack() made of it; nothing when it is not one.
    inline std::optional<Bytes> unpack(const Bytes &packed)
    {
        Bytes out;
        out.reserve(kSize);
        for (size_t at = 0; at < packed.size();)
        {
            if (packed.size() - at < 4)
                return {};
            const size_t zeros = get<uint16_t>(packed.data() + at), count = get<uint16_t>(packed.data() + at + 2);
            at += 4;
            if (count > packed.size() - at || zeros + count > kSize - out.size())
                return {};
            out.resize(out.size() + zeros);
            out.insert(out.end(), packed.begin() + long(at), packed.begin() + long(at + count));
            at += count;
        }
        if (!valid(out))
            return {};
        return out;
    }

    inline uint32_t hash(const Bytes &bytes, uint32_t from = 2166136261u)
    {
        for (const uint8_t b : bytes)
            from = (from ^ b) * 16777619u;
        return from;
    }

    // What everyone in a game shares of the first player's: where they are, and their quests (the game's own
    // MC_ReplicateFirstPlayersImportantThings, 0x2510b8).
    inline void share(const uint8_t *first, uint8_t *other)
    {
        std::memcpy(other + kQuest, first + kQuest, kQuestBytes);
        std::memcpy(other + kStart, first + kStart, kStartBytes);
        std::memcpy(other + kQuestLog, first + kQuestLog, kQuestLogBytes);
    }
}
