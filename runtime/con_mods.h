#pragma once

#include "con_mods_file.h"

#include "bozo/port.h"

#include <cstdint>
#include <string>

// The player's own items, abilities and classes from mods.ini (con_mods_file.h reads it).
namespace con::mods
{
    void setConfigDir(const std::string &dir); // reads mods.ini there, or writes an example when there is none
    void install(bozo::port::Registry &runtime);
    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt); // puts the file in the game once its tables are up
    const File &file();

    // A name or description of ours for textGetString's key, else 0.
    uint32_t text(const uint8_t *rdram, uint32_t key);
    // The item of ours a description (item::description) is, else null.
    const Item *item(const uint8_t *rdram, uint32_t description);
    // Whether it is of the Legendary tier: a find made one, or an item of ours that says so.
    bool legendary(const uint8_t *rdram, uint32_t description);
    // The game's skill an ability of ours is a copy of; any other number as it is.
    int32_t original(int32_t skill);
    // The class of ours a player is, else null.
    const Class *playerClass(const uint8_t *rdram, uint32_t slot);
    const Class *recordClass(const uint8_t *player); // of a player's record, also one in a save
    // Makes a player playerInit has just made as class `index`'s base that class.
    void become(uint8_t *rdram, uint32_t slot, size_t index);
}
