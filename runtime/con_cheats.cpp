// Cheats, switched from the Cheats tab of the settings window (F2) or at launch by CON_INVULNERABLE, CON_DEBUG_MENU,
// CON_ONE_HIT_KILL, CON_INFINITE_MANA, CON_GOLD, CON_EXPERIENCE and CON_WARP=<level>[@frame]. Never saved: off at each launch.
//
// What the game keeps, from its own code:
// - Its own god mode, cheatInvulnerability (gp - 0x3824): playerDamageHandler drops the frame's damage while it is set.
// - MC_Debug (gp - 0x1f44), set by MC_Init when debug.sht is on the card: Start+L2+R2 then opens the debug pause menu
//   (level warp, invulnerability).
// - The debug menu's level list, warpMenu (0x37f320): 16-byte entries, a name pointer first, ended by a null one.
// - Its players at Players, one each kPlayerSize (player, 0x408600), their count at gp - 0x34b8 (amxGivePlayerGold).
// - A player's level, a byte at + 0x59, and experience, a word at + 0x5c (givePlayerExperience).
// - A player's health and its maximum, floats at + 0xac and + 0xb0 (amxHealPlayer), its mana and maximum at + 0xc4 and
//   + 0xc8 (playerRegenerateEnergy), its gold, a word at + 0xe8 (amxGivePlayerGold).
// - A creature's hurt (msg_hurt__8Creature, 0x113618, where the monsters' own end): damage in $f12, the attacker in $5,
//   whose owner is *(*(attacker + 0x4c) + 0xc) when its flags (+ 0xc) have 0x80; its health, a float at + 0x230.
//   Critters, NPCs, containers and props have their own and are left alone.
// - A player's object at + 0x5570.
// - Experience goes through givePlayerExperience(player, amount), level changes through newLevel(name), as the
//   level scripts do.
#include "con_cheats.h"

#include "con_functions.h"

#include "bozo/context.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace con::cheats
{
    namespace
    {
        constexpr uint32_t kPlayersAt = 0x408600u, kPlayerSize = 0x5db0u, kPlayerCount = 0x34b8u;
        constexpr uint32_t kHealth = 0xacu, kHealthMax = 0xb0u, kMana = 0xc4u, kManaMax = 0xc8u, kGold = 0xe8u;
        constexpr uint32_t kLevel = 0x59u, kExperience = 0x5cu, kPlayerObject = 0x5570u;
        constexpr uint32_t kCreatureHurt = 0x00113618u, kObjectFlags = 0xcu, kObjectOwned = 0x80u, kObjectOwner = 0x4cu;
        constexpr uint32_t kCreatureHealth = 0x230u;
        constexpr uint32_t kLevelName = 0x37f988u, kLevelNameBytes = 0x40u;
        constexpr uint32_t kInvulnerable = 0x3824u, kDebugMenu = 0x1f44u;
        constexpr uint32_t kWarpMenu = 0x37f320u, kWarpEntry = 0x10u, kWarpEntries = 64u;
        constexpr uint32_t kGuestFrame = 0x80u;

        std::atomic<bool> g_invulnerable{false}, g_debugMenu{false}, g_oneHitKill{false};
        std::atomic<uint32_t> g_infiniteMana{0u}, g_count{0u};
        std::atomic<int32_t> g_gold{0}, g_experience{0};
        std::array<PlayerStats, kPlayers> g_stats{};
        std::string g_level, g_warp;
        std::vector<std::string> g_levels;
        uint64_t g_warpFrame = 0, g_frame = 0;
        std::mutex g_mutex;
        bool g_log = false;
        bool g_wroteInvulnerable = false, g_wroteDebugMenu = false;

        template <typename T>
        T get(const uint8_t *rdram, uint32_t address)
        {
            T v;
            std::memcpy(&v, rdram + (address & 0x1ffffffu), sizeof(T));
            return v;
        }
        template <typename T>
        void put(uint8_t *rdram, uint32_t address, T v)
        {
            std::memcpy(rdram + (address & 0x1ffffffu), &v, sizeof(T));
        }

        using GuestFunction = void (*)(uint8_t *, R5900Context *, Runtime *);

        void callGuest(GuestFunction function, uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t a0, uint32_t a1)
        {
            const R5900Context saved = *ctx;
            setRegU32(ctx, 4, a0);
            setRegU32(ctx, 5, a1);
            setRegU32(ctx, 29, getRegU32(ctx, 29) - kGuestFrame);
            function(rdram, ctx, rt);
            *ctx = saved;
        }

        uint32_t envPlayers(const char *name)
        {
            const char *value = std::getenv(name);
            if (!value || !*value || std::string(value).find_first_not_of('0') == std::string::npos)
                return 0u;
            uint32_t mask = 0u;
            for (const char *c = value; *c; ++c)
            {
                if (*c < '1' || *c > '0' + static_cast<int>(kPlayers))
                    return kAllPlayers;
                mask |= 1u << (*c - '1');
            }
            return mask;
        }

        int32_t envAmount(const char *name)
        {
            const char *value = std::getenv(name);
            return value && *value ? static_cast<int32_t>(std::strtol(value, nullptr, 10)) : 0;
        }

        bool envOn(const char *name)
        {
            const char *value = std::getenv(name);
            return value && *value && *value != '0';
        }

        std::vector<std::string> warpLevels(const uint8_t *rdram)
        {
            std::vector<std::string> levels;
            for (uint32_t i = 0; i < kWarpEntries; ++i)
            {
                const uint32_t name = get<uint32_t>(rdram, kWarpMenu + i * kWarpEntry);
                if (!name)
                    break;
                const char *text = reinterpret_cast<const char *>(rdram + (name & 0x1ffffffu));
                levels.emplace_back(text, strnlen(text, kLevelNameBytes - 1));
            }
            return levels;
        }

        bool byPlayer(const uint8_t *rdram, R5900Context *ctx, uint32_t attacker)
        {
            if (attacker && (get<uint32_t>(rdram, attacker + kObjectFlags) & kObjectOwned))
                if (const uint32_t owned = get<uint32_t>(rdram, attacker + kObjectOwner))
                    attacker = get<uint32_t>(rdram, owned + kObjectFlags);
            if (!attacker)
                return false;
            const uint32_t count = std::min(get<uint32_t>(rdram, getRegU32(ctx, 28) - kPlayerCount), kPlayers);
            for (uint32_t i = 0; i < count; ++i)
                if (get<uint32_t>(rdram, kPlayersAt + i * kPlayerSize + kPlayerObject) == attacker)
                    return true;
            return false;
        }

        void creatureHurt(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t creature = getRegU32(ctx, 4);
            const float health = get<float>(rdram, creature + kCreatureHealth), damage = ctx->f[12];
            const bool kill = g_oneHitKill.load(std::memory_order_relaxed) && health > 0.0f && damage > 0.0f &&
                              damage < health * 4.0f && byPlayer(rdram, ctx, getRegU32(ctx, 5));
            if (kill)
                ctx->f[12] = health * 4.0f;
            msg_hurt__8CreaturefP10GameObjecti_0x113618(rdram, ctx, rt);
            if (kill && g_log)
                std::fprintf(stderr, "[con:cheats] frame %llu: one-hit kill, creature 0x%x health %.0f -> %.0f (damage %.1f)\n",
                             static_cast<unsigned long long>(g_frame), creature, health, get<float>(rdram, creature + kCreatureHealth),
                             damage);
        }

        void applyWarp(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            std::string level;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_warp.empty() || g_frame < g_warpFrame)
                    return;
                level.swap(g_warp);
            }
            if (level.size() >= kLevelNameBytes)
                return;
            const uint32_t name = getRegU32(ctx, 29) - kGuestFrame + 0x10u;
            std::memcpy(rdram + (name & 0x1ffffffu), level.c_str(), level.size() + 1);
            if (g_log)
                std::fprintf(stderr, "[con:cheats] frame %llu: warp to %s\n", static_cast<unsigned long long>(g_frame), level.c_str());
            callGuest(&newLevel__FPc_0x17fea0, rdram, ctx, rt, name, 0u);
        }
    }

    bool invulnerable() { return g_invulnerable.load(std::memory_order_relaxed); }
    void setInvulnerable(bool on) { g_invulnerable.store(on, std::memory_order_relaxed); }
    bool debugMenu() { return g_debugMenu.load(std::memory_order_relaxed); }
    void setDebugMenu(bool on) { g_debugMenu.store(on, std::memory_order_relaxed); }
    bool oneHitKill() { return g_oneHitKill.load(std::memory_order_relaxed); }
    void setOneHitKill(bool on) { g_oneHitKill.store(on, std::memory_order_relaxed); }
    uint32_t infiniteMana() { return g_infiniteMana.load(std::memory_order_relaxed); }
    void setInfiniteMana(uint32_t players) { g_infiniteMana.store(players & kAllPlayers, std::memory_order_relaxed); }
    void giveGold(int32_t amount) { g_gold.fetch_add(amount, std::memory_order_relaxed); }
    void giveExperience(int32_t amount) { g_experience.fetch_add(amount, std::memory_order_relaxed); }

    void warp(const std::string &level)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_warp = level;
        g_warpFrame = 0;
    }

    uint32_t playerCount() { return g_count.load(std::memory_order_relaxed); }

    PlayerStats stats(uint32_t player)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return player < kPlayers ? g_stats[player] : PlayerStats{};
    }

    std::string level()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_level;
    }

    std::vector<std::string> levels()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_levels;
    }

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        ++g_frame;
        const uint32_t gp = getRegU32(ctx, 28);
        const uint32_t count = std::min(get<uint32_t>(rdram, gp - kPlayerCount), kPlayers);
        const uint32_t mana = g_infiniteMana.load(std::memory_order_relaxed);
        if (const bool on = g_invulnerable.load(std::memory_order_relaxed); on != g_wroteInvulnerable)
            put<uint32_t>(rdram, gp - kInvulnerable, (g_wroteInvulnerable = on) ? 1u : 0u);
        if (const bool on = g_debugMenu.load(std::memory_order_relaxed); on != g_wroteDebugMenu)
            put<uint8_t>(rdram, gp - kDebugMenu, (g_wroteDebugMenu = on) ? 1u : 0u);
        const bool playing = count && get<float>(rdram, kPlayersAt + kHealthMax) > 0.0f;
        const int32_t gold = playing ? g_gold.exchange(0, std::memory_order_relaxed) : 0;
        const int32_t experience = playing ? g_experience.exchange(0, std::memory_order_relaxed) : 0;
        std::array<PlayerStats, kPlayers> stats{};
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t player = kPlayersAt + i * kPlayerSize;
            PlayerStats &s = stats[i];
            s.healthMax = get<float>(rdram, player + kHealthMax);
            s.health = get<float>(rdram, player + kHealth);
            s.manaMax = get<float>(rdram, player + kManaMax);
            s.mana = get<float>(rdram, player + kMana);
            s.present = s.healthMax > 0.0f;
            if (!s.present)
                continue;
            if ((mana >> i & 1u) && s.mana < s.manaMax)
                put(rdram, player + kMana, s.mana = s.manaMax);
            if (gold)
                put(rdram, player + kGold, get<int32_t>(rdram, player + kGold) + gold);
            if (experience > 0)
                callGuest(&givePlayerExperience__Fii_0x1bdf08, rdram, ctx, rt, i, static_cast<uint32_t>(experience));
            s.gold = get<int32_t>(rdram, player + kGold);
            s.level = get<uint8_t>(rdram, player + kLevel);
            s.experience = get<int32_t>(rdram, player + kExperience);
        }
        char name[kLevelNameBytes];
        std::memcpy(name, rdram + kLevelName, sizeof(name));
        name[sizeof(name) - 1] = '\0';
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_stats = stats;
            g_level = name;
            if (g_levels.empty())
                g_levels = warpLevels(rdram);
        }
        g_count.store(count, std::memory_order_relaxed);
        static float s_health = 0.0f;
        const bool hurt = stats[0].present && stats[0].health != s_health;
        s_health = stats[0].health;
        if (g_log && (gold || experience || hurt))
            std::fprintf(stderr, "[con:cheats] frame %llu: %u players, gold %+d, experience %+d; 1P level %u experience %d health %.0f/%.0f "
                         "mana %.0f/%.0f gold %d\n",
                         static_cast<unsigned long long>(g_frame), count, gold, experience, stats[0].level, stats[0].experience,
                         stats[0].health, stats[0].healthMax, stats[0].mana, stats[0].manaMax, stats[0].gold);
        applyWarp(rdram, ctx, rt);
    }

    void install(bozo::port::Registry &runtime)
    {
        g_oneHitKill.store(envOn("CON_ONE_HIT_KILL"));
        runtime.registerFunction(kCreatureHurt, &creatureHurt);
        g_invulnerable.store(envOn("CON_INVULNERABLE"));
        g_debugMenu.store(envOn("CON_DEBUG_MENU"));
        g_infiniteMana.store(envPlayers("CON_INFINITE_MANA"));
        g_gold.store(envAmount("CON_GOLD"));
        g_experience.store(envAmount("CON_EXPERIENCE"));
        g_log = envOn("CON_CHEATS_LOG");
        if (const char *warpTo = std::getenv("CON_WARP"); warpTo && *warpTo)
        {
            const std::string value = warpTo;
            const auto at = value.find('@');
            g_warp = value.substr(0, at);
            g_warpFrame = at == std::string::npos ? 0 : std::strtoull(value.c_str() + at + 1, nullptr, 10);
        }
    }

    void stateLoaded()
    {
        g_wroteInvulnerable = false;
        g_wroteDebugMenu = false;
    }
}
