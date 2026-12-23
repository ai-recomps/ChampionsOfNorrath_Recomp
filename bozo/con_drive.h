#pragma once

#include "bozo/host/free_host.h"
#include "bozo/libs/pad.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace con::drive
{
    class Session final : public bozo::libs::PadInput
    {
    public:
        void attach(bozo::host::FreeHost &host, uint8_t *ram);
        void read(uint32_t frame, int player, bozo::libs::PadInputState &out) override;
        void frameEnded();
        void stateMessage(bool ok, const std::string &message);

        std::function<std::string()> status;

    private:
        struct Pad
        {
            bool used = false;
            uint16_t buttons = 0;
            uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;
        };

        bool command(const std::string &line);

        bozo::host::FreeHost *host_ = nullptr;
        uint8_t *ram_ = nullptr;
        std::array<Pad, 4> pads_{};
        uint64_t remaining_ = 0;
        bool greeted_ = false, awaitingState_ = false, stateDone_ = false, awaitingCall_ = false;
        std::string stateText_;
    };
}
