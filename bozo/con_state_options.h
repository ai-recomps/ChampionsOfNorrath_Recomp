#pragma once

#include "con_state.h"

#include "bozo/host/free_host.h"

#include <cstdint>
#include <string>

namespace con
{
    template <typename Value>
    bool stateOption(const std::string &option, Value value, bozo::host::FreeOptions &options)
    {
        if (option == "--save-state")
            options.saveState = value();
        else if (option == "--save-state-at")
            options.saveStateFrame = static_cast<uint32_t>(std::stoul(value()));
        else if (option == "--load-state")
            options.loadState = value();
        else if (option == "--load-state-at")
            options.loadStateFrame = static_cast<uint32_t>(std::stoul(value()));
        else
            return false;
        return true;
    }

    inline void addStateSection(bozo::host::FreeHost &host)
    {
        host.stateSections()->add({"con", [](bozo::state::Archive &a) { state(a); }, [] { return unsaveable(); }});
    }
}
