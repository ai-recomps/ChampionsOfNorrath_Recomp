#include "con_camera.h"
#include "con_cheats.h"
#include "con_decals.h"
#include "con_menu.h"
#include "con_mods.h"
#include "con_particles.h"
#include "con_saves.h"
#include "con_water.h"
#include "con_widescreen.h"

#include "bozo/context.h"
#include "bozo/port.h"

#include <cstdint>
#include <cstring>

namespace con::graphics
{
    void install(bozo::port::Registry &runtime);
}

namespace con::overlay
{
    void install(bozo::port::Registry &runtime);
}

namespace con::vu0
{
    void install(bozo::port::Registry &runtime);
}

namespace con::movies
{
    void install(bozo::port::Registry &runtime);
}

namespace con::automap
{
    void install(bozo::port::Registry &runtime);
}

namespace con::race_class
{
    void install(bozo::port::Registry &runtime);
}

namespace con::net
{
    void install(bozo::port::Registry &runtime);
}

namespace con::parry
{
    void install(bozo::port::Registry &runtime);
}

namespace con::feet
{
    void install(bozo::port::Registry &runtime);
}

namespace
{
    constexpr uint32_t kConEntry = 0x00100008u;
    constexpr uint32_t kInitVif = 0x0018F118u;
    constexpr uint32_t kWaterStep = 0x00187798u;
    constexpr uint32_t kSmoothPatch = 0x00178840u;

    constexpr uint32_t kLgKbMInit = 0x002E6ED0u;
    constexpr uint32_t kLgAudEnumHint = 0x002EA150u;
    constexpr uint32_t kLgReturnZero[] = {
        0x002E6D70u, 0x002E7070u, 0x002E70F8u, 0x002E7138u, 0x002E7188u, 0x002E9098u, 0x002E9550u, 0x002E96B8u,
        0x002E9828u, 0x002E9998u, 0x002E9B08u, 0x002E9BF8u, 0x002E9D70u, 0x002E9EF8u, 0x002EA080u, 0x002EA1C0u,
        0x002EA380u, 0x002EA520u, 0x002EA5F8u, 0x002EA718u, 0x002EA830u, 0x002EA8F8u, 0x002EA9C0u,
        0x002EAA88u, 0x002EAB50u, 0x002EAC18u, 0x002EAD10u, 0x002EAE08u};

    void returnFrom(R5900Context *ctx, int32_t value)
    {
        setReturnS32(ctx, value);
        ctx->pc = getRegU32(ctx, 31);
    }

    void returnZero(uint8_t *, R5900Context *ctx, Runtime *)
    {
        returnFrom(ctx, 0);
    }

    void returnVoid(uint8_t *, R5900Context *ctx, Runtime *)
    {
        ctx->pc = getRegU32(ctx, 31);
    }

    void keyboardAbsent(uint8_t *, R5900Context *ctx, Runtime *)
    {
        returnFrom(ctx, 1);
    }

    void headsetHintNone(uint8_t *rdram, R5900Context *ctx, Runtime *)
    {
        const uint32_t out = getRegU32(ctx, 4);
        if (out)
        {
            const uint32_t none = 0;
            std::memcpy(rdram + (out & 0x01FFFFFCu), &none, sizeof(none));
        }
        returnFrom(ctx, 0);
    }

    // The game's MMI loop keeps data in $sp, so an interrupt taken inside it would find no stack.
    void waterStep(uint8_t *rdram, R5900Context *ctx, Runtime *)
    {
        con::water::step(rdram, getRegU32(ctx, 4), getRegU32(ctx, 5), getRegU32(ctx, 6));
        ctx->pc = getRegU32(ctx, 31);
    }

    // smoothPatch(world, tile record). The game has fewer tiles than a camera low behind the player sees of a lava field: it then
    // starts them all anew every frame, which took 10 ms.
    void smoothPatch(uint8_t *rdram, R5900Context *ctx, Runtime *)
    {
        const auto word = [&](uint32_t address) {
            uint32_t value;
            std::memcpy(&value, rdram + (address & 0x01FFFFFCu), sizeof(value));
            return value;
        };
        const uint32_t record = getRegU32(ctx, 5), polysets = word(getRegU32(ctx, 4) + 0x24u);
        int16_t indices[4];
        std::memcpy(indices, rdram + (record & 0x01FFFFFCu), sizeof(indices));
        uint32_t beside[4];
        for (uint32_t i = 0; i < 4; ++i)
            beside[i] = indices[i] == -1 ? 0u : word(word(polysets + uint32_t(int32_t(indices[i]) * 0x3c)) + 8u);
        float slope;
        const uint32_t bits = word(getRegU32(ctx, 28) - 0x79a4u);
        std::memcpy(&slope, &bits, sizeof(slope));
        con::water::smooth(rdram, word(record + 8u), beside, slope);
        ctx->pc = getRegU32(ctx, 31);
    }

    void install(bozo::port::Registry &runtime)
    {
        con::graphics::install(runtime);
        con::overlay::install(runtime);
        con::vu0::install(runtime);
        con::movies::install(runtime);
        con::automap::install(runtime);
        con::particles::install(runtime);
        con::decals::install(runtime);
        con::camera::install(runtime);
        con::cheats::install(runtime);
        con::mods::install(runtime);
        con::race_class::install(runtime);
        con::saves::install(runtime);
        con::widescreen::install(runtime);
        con::menu::install(runtime);
        con::net::install(runtime);
        con::parry::install(runtime);
        con::feet::install(runtime);
        runtime.registerFunction(kWaterStep, &waterStep);
        runtime.registerFunction(kSmoothPatch, &smoothPatch);
        runtime.registerFunction(kInitVif, &returnVoid);
        runtime.registerFunction(kLgKbMInit, &keyboardAbsent);
        runtime.registerFunction(kLgAudEnumHint, &headsetHintNone);
        for (uint32_t address : kLgReturnZero)
            runtime.registerFunction(address, &returnZero);
    }
}

BOZO_PORT("Champions of Norrath (USA)", "SLUS_205.65", kConEntry, &install)
