#pragma once

#include "bozo/port.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace con::cheats
{
    constexpr uint32_t kPlayers = 4;
    constexpr uint32_t kAllPlayers = (1u << kPlayers) - 1u;

    struct PlayerStats
    {
        bool present = false;
        float health = 0.0f, healthMax = 0.0f;
        float mana = 0.0f, manaMax = 0.0f;
        int32_t gold = 0, experience = 0;
        uint32_t level = 0;
    };

    bool invulnerable();
    void setInvulnerable(bool on);
    bool debugMenu();
    void setDebugMenu(bool on);
    bool oneHitKill();
    void setOneHitKill(bool on);
    uint32_t infiniteMana();
    void setInfiniteMana(uint32_t players);
    void giveGold(int32_t amount);
    void giveExperience(int32_t amount);
    void warp(const std::string &level);

    uint32_t playerCount();
    PlayerStats stats(uint32_t player);
    std::string level();
    std::vector<std::string> levels();

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt);
    void install(bozo::port::Registry &runtime);
    void stateLoaded();
}
