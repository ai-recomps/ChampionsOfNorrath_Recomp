// Save states: CoN's own section (BozoEngine/docs/save-states.md).
#pragma once

#include "bozo/state.h"

#include <string>

namespace con
{
    constexpr const char *kGameTag = "SLUS-20565";

    void state(bozo::state::Archive &a);
    std::string unsaveable();
}
