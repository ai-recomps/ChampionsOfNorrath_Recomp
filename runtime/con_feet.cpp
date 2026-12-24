// Feet on the stairs. The game stands a character on the highest floor within its radius, and walking down starts a fall from
// rest at every step, so the players hovered down stairs. Here they step down with the stairs, and are drawn at the mean
// height of the floor under them. The step is in game memory and the drawing keeps nothing, so online stays in step.
#include "con_feet.h"

#include "con_functions.h"

#include "bozo/context.h"
#include "bozo/port.h"

#include <cmath>
#include <cstring>

namespace con::feet
{
    namespace
    {
        constexpr uint32_t kMove = 0x00141b70u, kDrawPlayer = 0x00196fc8u;
        constexpr uint32_t kFlags = 0x0cu, kPosition = 0x10u, kHeight = 0x18u, kRadius = 0x1cu, kSpeed = 0x30u, kMount = 0x530u;
        constexpr uint32_t kIsPlayer = 0x40u;
        constexpr uint32_t kWorld = 0xffffcab0u, kGravity = 0xffff82f4u; // from gp
        constexpr float kNarrow = 3.0f; // the smallest radius that always finds one of the 4 unit cells
        constexpr int kSamples = 16;
        constexpr float kFoot = 8.0f;

        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(T));
            return value;
        }
        void put(uint8_t *rdram, uint32_t address, float value) { std::memcpy(rdram + (address & 0x1ffffffu), &value, sizeof(value)); }

        // The game's own lookup, on registers of its own below the caller's stack. It only reads.
        struct Floor
        {
            uint8_t *rdram;
            Runtime *rt;
            R5900Context own;
            uint32_t world, point;

            Floor(uint8_t *memory, const R5900Context *ctx, Runtime *runtime)
                : rdram(memory), rt(runtime), own(*ctx), world(get<uint32_t>(memory, getRegU32(ctx, 28) + kWorld)),
                  point((getRegU32(ctx, 29) - 0x100u) & ~0xfu) {}
            float operator()(float x, float y, float z, float radius)
            {
                put(rdram, point, x);
                put(rdram, point + 4u, y);
                put(rdram, point + 8u, z);
                setRegU32(&own, 29, point - 0x100u);
                setRegU32(&own, 4, world);
                setRegU32(&own, 5, point);
                own.f[12] = radius;
                worldFindStandHeight__FP12_worldHeaderG6Point3f_0x175fe0(rdram, &own, rt);
                return own.f[0];
            }
        };

        struct Body
        {
            float x, y, z, radius;
            Body(const uint8_t *rdram, uint32_t object)
                : x(get<float>(rdram, object + kPosition)), y(get<float>(rdram, object + kPosition + 4u)),
                  z(get<float>(rdram, object + kHeight)), radius(get<float>(rdram, object + kRadius)) {}
        };

        bool walks(const uint8_t *rdram, uint32_t object)
        {
            return (get<uint32_t>(rdram, object + kFlags) & kIsPlayer) && !get<uint32_t>(rdram, object + kMount);
        }

        // genericMove(object, velocity, ignored)
        void move(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t object = getRegU32(ctx, 4);
            const float speed = get<float>(rdram, object + kSpeed), fall = get<float>(rdram, getRegU32(ctx, 28) + kGravity);
            if (speed == -fall && walks(rdram, object))
            {
                const Body body(rdram, object);
                const float stand = Floor(rdram, ctx, rt)(body.x, body.y, body.z, body.radius);
                if (steppedDown(body.z, speed, fall, stand))
                {
                    put(rdram, object + kHeight, stand);
                    put(rdram, object + kSpeed, 0.0f);
                }
            }
            genericMove__10GameObjectG6Point3P10GameObject_0x141b70(rdram, ctx, rt);
        }

        // The mean over a disc. Its points are spread like a sunflower's seeds, so no two cross into the next cell together.
        float meanFloor(Floor &floor, const Body &body, float stand)
        {
            float sum = 0.0f;
            for (int i = 0; i < kSamples; ++i)
            {
                const float r = kFoot * std::sqrt((float(i) + 0.5f) / kSamples), a = 2.3999632f * float(i);
                const float h = floor(body.x + r * std::cos(a), body.y + r * std::sin(a), stand, kNarrow);
                sum += h > stand - kReach && h < stand ? h : stand;
            }
            return sum / kSamples;
        }

        // The object is moved for its own drawing only. Its height comes back even when a thread stop unwinds past here.
        void drawPlayer(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            struct Lowered
            {
                uint8_t *rdram;
                uint32_t at;
                float z;
                ~Lowered() { put(rdram, at, z); }
            };
            const uint32_t player = getRegU32(ctx, 4);
            const Lowered lowered{rdram, player + kHeight, get<float>(rdram, player + kHeight)};
            put(rdram, lowered.at, drawnHeight(rdram, ctx, rt, player));
            msg_draw__6Player_0x196fc8(rdram, ctx, rt);
        }
    }

    float drawnHeight(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t player)
    {
        const Body body(rdram, player);
        if (!walks(rdram, player))
            return body.z;
        Floor floor(rdram, ctx, rt);
        const float stand = std::min(body.z, floor(body.x, body.y, body.z, body.radius));
        return drawnAt(body.z, get<float>(rdram, player + kSpeed), stand, meanFloor(floor, body, stand));
    }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kMove, &move);
        runtime.registerFunction(kDrawPlayer, &drawPlayer);
    }
}
