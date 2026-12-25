// MCA_Process (0x25c038) keeps sceMcOpen's return (0) as the file and takes any sceMcSync result of an open but 0
// as an error: on a PS2 the card hands out the lowest free file number, 0 while the game keeps one file open.
// BozoEngine counts up from 1, so every save failed ("data corruption") and left empty icon files on the card.
//
// One memory card: sceMcGetInfo (0x2e16c0) reports no card on port 1, so the game never offers its card picker and
// keeps everything on port 0 (mc0).
//
// Save labels: a save's 112-byte header (0x81e240 in the game's save buffer) has room after its level name. The save
// puts the first player's name there (after a tag), and the browser's long level name for that header (0x25bf40) reads
// "<name> - <area>", built in the browser's own copy of the header. Saves made before carry no tag: area only.
// Online the game puts this machine's player first in what it writes (0x259e10); the name follows.
#include "con_saves.h"

#include "con_functions.h"
#include "con_guest.h"
#include "con_race_class.h"
#include "con_save_image.h"

#include "bozo/context.h"
#include "bozo/port.h"

#include <cstring>

namespace con::saves
{
    namespace
    {
        constexpr uint32_t kMcaProcess = 0x0025c038u;
        constexpr uint32_t kMcGetInfo = 0x002e16c0u;
        constexpr uint32_t kLongLevelName = 0x0025bf40u;
        constexpr uint32_t kModifyForNetSave = 0x00259e10u;
        // bozo:native kHeaderSites
        constexpr uint32_t kHeaderSites[] = {0x00259394u}; // updateRamSlot, the header written, s0 its address
        constexpr uint32_t kRamMask = 0x1ffffffu, kPlayers = 0x00408600u;
        constexpr uint32_t kHeaders = 0x008d0c08u, kHeaderSize = 112u, kHeaderCount = 10u; // the browser's copies
        // In a header: the label (UTF-16, browser copy only), the tag, the player's name (bytes).
        constexpr uint32_t kLabel = 20u, kLabelUnits = 26u, kTag = 72u, kName = 76u, kNameBytes = 24u, kShownName = 12u;
        bozo::libs::Libraries *g_libraries = nullptr;

        void mcaProcess(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (g_libraries)
            {
                auto &mc = g_libraries->mc;
                int32_t fd = 0;
                while (mc.files.count(fd))
                    ++fd;
                mc.nextDescriptor = fd;
            }
            MCA_Process__FPi_0x25c038(rdram, ctx, rt);
        }

        // sceMcGetInfo(port, slot, type, free, format): port 1 has no card (sceMcSync -10, type 0).
        void mcGetInfo(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (getRegU32(ctx, 4) != 1 || !g_libraries)
            {
                bozo::port::callLibrary(rt, ctx, kMcGetInfo);
                return;
            }
            if (const uint32_t type = getRegU32(ctx, 6))
                std::memset(rdram + (type & 0x1ffffffu), 0, 4);
            g_libraries->mc.pending = true;
            g_libraries->mc.function = 1;
            g_libraries->mc.result = -10;
            setReturnS32(ctx, 0);
            ctx->pc = getRegU32(ctx, 31);
        }
    }

    namespace
    {
        void label(uint8_t *header, const uint8_t *name)
        {
            std::memcpy(header + kTag, "NAME", 4);
            std::memset(header + kName, 0, kNameBytes);
            for (uint32_t i = 0; i + 1 < kNameBytes && name[i] >= ' '; ++i)
                header[kName + i] = name[i];
        }

        void modifyForNetSave(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            runThrough(&modifyRamSlotForNetSave__Fv_0x259e10, rdram, ctx, rt);
            uint8_t *image = rdram + save_image::kAddress;
            label(image, image + save_image::kSlots + save_image::kPlace);
        }

        constexpr int kSaves = 10; // as many as the game's browser lists

        std::vector<uint8_t> read(int save)
        {
            if (!g_libraries)
                return {};
            const auto *entry = g_libraries->mc.card(0).find("BASLUS-20565/BASLUS-20565_slot" + std::to_string(save));
            return entry && save_image::valid(entry->data) ? entry->data : std::vector<uint8_t>();
        }
    }

    std::vector<Character> characters()
    {
        std::vector<Character> out;
        for (int save = 0; save < kSaves; ++save)
            if (const auto data = read(save); !data.empty())
                for (uint32_t i = 0; i < save_image::get<uint32_t>(data.data() + save_image::kCount); ++i)
                {
                    const uint8_t *record = save_image::record(data, i);
                    out.push_back({std::to_string(save) + "." + std::to_string(i),
                                   race_class::describe(race_class::choiceOf(record)) + ", level " + std::to_string(record[save_image::kRank]) +
                                       " (save " + std::to_string(save + 1) + ")"});
                }
        return out;
    }

    std::vector<uint8_t> character(const std::string &id)
    {
        if (id.size() != 3 || id[0] < '0' || id[0] > '9' || id[1] != '.' || id[2] < '0' || id[2] > '3')
            return {};
        const auto data = read(id[0] - '0');
        const uint32_t player = uint32_t(id[2] - '0');
        if (data.empty() || player >= save_image::get<uint32_t>(data.data() + save_image::kCount))
            return {};
        return save_image::alone(data, player);
    }

    // getLongLevelName(header): the browser's copy of a labelled save's header gets "<name> - <area>" and is returned.
    void longLevelName(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        const uint32_t header = getRegU32(ctx, 4);
        getLongLevelName__FPc_0x25bf40(rdram, ctx, rt);
        const uint32_t at = header - kHeaders;
        if (ctx->leaving || at >= kHeaderSize * kHeaderCount || at % kHeaderSize)
            return;
        uint8_t *h = rdram + (header & kRamMask);
        if (std::memcmp(h + kTag, "NAME", 4) || !h[kName])
            return;
        const uint32_t area = getRegU32(ctx, 2);
        const uint8_t *from = area ? rdram + (area & kRamMask) : nullptr;
        uint16_t label[kLabelUnits] = {};
        uint32_t n = 0;
        for (uint32_t i = 0; i < kShownName && h[kName + i]; ++i)
            label[n++] = h[kName + i];
        for (const char c : {' ', '-', ' '})
            label[n++] = uint16_t(c);
        for (uint32_t i = 0; from && n + 1 < kLabelUnits; ++i)
        {
            uint16_t unit;
            std::memcpy(&unit, from + 2 * i, 2);
            if (!unit)
                break;
            label[n++] = unit;
        }
        std::memcpy(h + kLabel, label, sizeof label);
        setReturnU32(ctx, header + kLabel);
    }

    bool instruction(uint8_t *rdram, R5900Context *ctx, uint32_t pc)
    {
        if (pc == kHeaderSites[0])
        {
            label(rdram + (getRegU32(ctx, 16) & kRamMask), rdram + kPlayers);
        }
        return false;
    }

    void attach(bozo::libs::Libraries &libraries) { g_libraries = &libraries; }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kMcaProcess, &mcaProcess);
        runtime.registerFunction(kMcGetInfo, &mcGetInfo);
        runtime.registerFunction(kLongLevelName, &longLevelName);
        runtime.registerFunction(kModifyForNetSave, &modifyForNetSave);
    }
}
