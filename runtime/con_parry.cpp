// Parry: a melee attack blocked just as the block begins stuns the attacker for a second. All of it is in game memory, so
// online every machine comes to the same result.
#include "con_parry.h"

#include "con_functions.h"

#include "bozo/context.h"
#include "bozo/port.h"

#include <cstring>

namespace con::parry
{
    namespace
    {
        constexpr uint32_t kEveryFrame = 0x0010ebf8u, kBlockSparks = 0x001a7d20u, kBlockedHit = 0x001a491cu; // the call in msg_hurt__6Player
        constexpr uint32_t kFindSound = 0x00165dc0u, kSounds = 0x484d10u, kSoundName = 0x46cc20u; // a critical hit's
        constexpr uint32_t kPlayersAt = 0x408600u, kPlayerSize = 0x5db0u, kBlockClock = 0x5bf4u;
        constexpr uint32_t kFlags = 0x0cu, kPosition = 0x10u, kMethods = 0x48u, kPlayer = 0x3c0u, kState = 0x578u;
        constexpr uint32_t kStun = 0xd0u; // in kMethods
        constexpr uint32_t kHealth = 0x230u, kCreatureState = 0x23cu, kStunEnd = 0x324u, kStunClock = 0x328u;
        constexpr int16_t kStunned = 9;
        constexpr uint32_t kCreature = 0x20u, kIsPlayer = 0x40u;
        constexpr uint32_t kSecond = 60, kTextSize = 0x98u;

        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(T));
            return value;
        }

        // Runs guest functions on registers of their own, below the caller's stack: every call runs through to its return.
        struct Call
        {
            uint8_t *rdram;
            Runtime *rt;
            R5900Context own;
            uint32_t scratch;

            Call(uint8_t *memory, const R5900Context *ctx, Runtime *runtime)
                : rdram(memory), rt(runtime), own(*ctx), scratch((getRegU32(ctx, 29) - 0x100u) & ~0xfu) {}
            uint32_t operator()(void (*function)(uint8_t *, R5900Context *, Runtime *), uint32_t a0, uint32_t a1)
            {
                return run([&] { function(rdram, &own, rt); }, a0, a1);
            }
            uint32_t operator()(uint32_t function, uint32_t a0, uint32_t a1)
            {
                return run([&] { bozo_call_indirect(rdram, &own, rt, function); }, a0, a1);
            }

        private:
            template <typename F> uint32_t run(F function, uint32_t a0, uint32_t a1)
            {
                setRegU32(&own, 29, scratch - 0x100u);
                setRegU32(&own, 4, a0);
                setRegU32(&own, 5, a1);
                function();
                return getRegU32(&own, 2);
            }
        };

        // An arrow's or a thrown weapon's hit: msg_hurt was called by gameAttackResolver, and that by msg_collision__13MissileWeapon.
        // Some of them have a blade's kinds, so the return addresses on the game's stack (0xd0 and 0x1e0 bytes a frame) tell.
        bool missile(const uint8_t *rdram, uint32_t stack)
        {
            const uint32_t from = get<uint32_t>(rdram, stack + 0xa8u), by = get<uint32_t>(rdram, stack + 0xd0u + 0x1a8u);
            return from >= 0x1ce218u && from < 0x1d0600u && (by == 0x1471c0u || by == 0x1471fcu);
        }

        // The creature's own stun: the game's state and stars.
        void stun(Call &call, uint32_t creature)
        {
            const uint32_t entry = get<uint32_t>(call.rdram, creature + kMethods) + kStun;
            call(get<uint32_t>(call.rdram, entry + 4u), creature + uint32_t(int32_t(get<int16_t>(call.rdram, entry))), kSecond);
        }

        void parry(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t attacker)
        {
            Call call(rdram, ctx, rt);
            stun(call, attacker);
            if (const uint32_t sound = call(kFindSound, kSounds, kSoundName))
            {
                call.own.f[12] = 1.0f;
                call(&soundPlaySequence__FP15AnimationHeaderP10GameObjectf_0x24d308, sound, attacker);
            }
            // As a damage number, so it follows that setting.
            if (const uint32_t text = call(&blockAlloc__Fi_0x1441b8, kTextSize, 0))
            {
                std::memcpy(rdram + (call.scratch & 0x1ffffffu), rdram + ((attacker + kPosition) & 0x1ffffffu), 12);
                std::memcpy(rdram + ((call.scratch + 0x10u) & 0x1ffffffu), "Parry!", 7);
                setRegU32(&call.own, 6, call.scratch + 0x10u);
                setRegU32(&call.own, 7, 1); // yellow
                for (int i = 8; i < 12; ++i)
                    setRegU32(&call.own, i, 0);
                call(&__10FlyingTextG6Point3PciiiiPUs_0x1e5a00, text, call.scratch);
            }
        }

        // playerBlockSparks(player, kind), from msg_hurt__6Player: there s2 is the attacker and s4 the kinds of the hit.
        void blockSparks(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t player = getRegU32(ctx, 4), attacker = getRegU32(ctx, 18);
            if (getRegU32(ctx, 31) == kBlockedHit && attacker)
            {
                const uint32_t block = kPlayersAt + get<uint32_t>(rdram, player + kPlayer) * kPlayerSize;
                if ((get<uint32_t>(rdram, attacker + kFlags) & (kCreature | kIsPlayer)) == kCreature &&
                    inTime(get<int32_t>(rdram, player + kState), get<float>(rdram, block + kBlockClock)) &&
                    melee(getRegU32(ctx, 20)) && !missile(rdram, getRegU32(ctx, 29)))
                    parry(rdram, ctx, rt, attacker);
            }
            playerBlockSparks__6Playeri_0x1a7d20(rdram, ctx, rt);
        }

        // everyFrame(creature, model): some, as orcs, choose their next move right after their blow and drop the stun with it.
        // Their frame after a parry starts with the whole second left: it is given again then.
        void everyFrame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t creature = getRegU32(ctx, 4);
            if (get<uint32_t>(rdram, creature + kStunEnd) - get<uint32_t>(rdram, creature + kStunClock) == kSecond &&
                get<int16_t>(rdram, creature + kCreatureState) != kStunned && get<float>(rdram, creature + kHealth) > 0.0f)
            {
                Call call(rdram, ctx, rt);
                stun(call, creature);
            }
            everyFrame__8CreatureP12_modelHeader_0x10ebf8(rdram, ctx, rt);
        }
    }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kBlockSparks, &blockSparks);
        runtime.registerFunction(kEveryFrame, &everyFrame);
    }
}
