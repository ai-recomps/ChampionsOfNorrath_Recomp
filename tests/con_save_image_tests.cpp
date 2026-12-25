// con_save_image.h: a save packed and unpacked again, a character taken out of one, and what is refused from the network.
#include "con_save_image.h"

#include <cstdio>
#include <cstdlib>

using namespace con::save_image;

namespace
{
    void check(bool ok, const char *what)
    {
        if (!ok)
            std::fprintf(stderr, "FAIL: %s\n", what), std::exit(1);
    }

    template <typename T> void put(Bytes &save, uint32_t at, T v) { std::memcpy(save.data() + at, &v, sizeof v); }

    Bytes made(uint32_t players)
    {
        Bytes save(kSize);
        std::memcpy(save.data(), "kelethin", 8);
        put<uint16_t>(save, kPlayerBytes, kRecord);
        put<uint16_t>(save, kHeaderCount, uint16_t(players));
        put<uint32_t>(save, kCount, players);
        for (uint32_t i = 0; i < players; ++i)
        {
            const uint32_t r = kSlots + i * kSlot + kPlace;
            save[r] = uint8_t('a' + i);
            put<uint32_t>(save, r + kBags + kBagCount, 64);
            put<uint32_t>(save, r + kBags, kItemTypes - 1);
        }
        std::memcpy(save.data() + kLevels, "kelethin", 8);
        put<uint32_t>(save, kLevels + 20, 40);
        put<uint32_t>(save, kLevelData, 8);
        put<uint32_t>(save, kLevelData + 16, 16);
        return save;
    }
}

int main()
{
    const Bytes save = made(3);
    check(valid(save), "a right save is valid");

    // Packed: small, the same afterwards, and also with nothing to win.
    const Bytes packed = pack(save);
    check(packed.size() < 4096 && unpack(packed) == save, "pack and unpack");
    Bytes dense = save;
    for (uint32_t at = kLevelData + 40; at < kSize; ++at)
        dense[at] = uint8_t(1 + at * 7 % 251 * (at % 9 != 0));
    check(unpack(pack(dense)) == dense, "a full save");
    check(pack(dense).size() <= kSize + kSize / 0x4000u + 64u, "a full save stays under the limit con_net.cpp takes");

    // Cut off, too long, or anything else: refused, never out of bounds.
    for (size_t n = 0; n < packed.size(); ++n)
        check(!unpack(Bytes(packed.begin(), packed.begin() + long(n))), "a cut packet");
    Bytes longer = packed;
    longer.insert(longer.end(), {1, 0, 0, 0});
    check(!unpack(longer), "one byte too many");
    std::srand(1);
    for (int i = 0; i < 20000; ++i)
    {
        Bytes bad = packed;
        for (int n = 0; n < 3; ++n)
            bad[size_t(std::rand()) % bad.size()] = uint8_t(std::rand());
        (void)unpack(bad);
    }

    // One player of three.
    const Bytes one = alone(save, 2);
    check(valid(one) && get<uint32_t>(one.data() + kCount) == 1 && record(one, 0)[0] == 'c' && !record(one, 1)[0], "one of three");

    const auto refused = [&](uint32_t at, uint32_t v, const char *what) {
        Bytes bad = save;
        put(bad, at, v);
        check(!valid(bad), what);
    };
    const uint32_t r = kSlots + kPlace;
    refused(kCount, 5, "five players");
    refused(kCount, 2, "two counts that differ");
    refused(r + kBags + kBagCount, 65, "a bag too full");
    refused(r + kBags + kBagCount, ~0u, "a bag of less than nothing");
    refused(r + kBags, kItemTypes, "an unknown item");
    refused(r + kCharacter, kCharacters, "an unknown character");
    refused(r + kClass, kClasses, "an unknown class");
    refused(kLevels + 20, kSize, "a level longer than the save");
    refused(kLevelData, 25, "things longer than their level");
    refused(kLevelData, ~0u, "things of a negative size");
    Bytes endless = save;
    for (uint32_t at = kState; at < kLevels; at += kStateSize)
        endless[at] = 'x';
    check(!valid(endless), "a state without an end");
    Bytes nameless = save;
    std::memset(nameless.data() + r, 'x', kNameBytes);
    check(!valid(nameless), "a name without an end");
    std::puts("con-save-image-tests: pass");
}
