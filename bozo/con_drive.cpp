#include "con_drive.h"

#include "con_guest_call.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace con::drive
{
    namespace
    {
        constexpr uint64_t kRamSize = 0x2000000u, kLargestRead = 0x400000u;

        void reply(const std::string &text)
        {
            std::printf("@ %s\n", text.c_str());
            std::fflush(stdout);
        }

        int nibble(char c)
        {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
            if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
            return -1;
        }
    }

    void Session::attach(bozo::host::FreeHost &host, uint8_t *ram)
    {
        host_ = &host;
        ram_ = ram;
        host.libraries().pad.input = this;
    }

    void Session::read(uint32_t, int player, bozo::libs::PadInputState &out)
    {
        if (player < 0 || player >= static_cast<int>(pads_.size()))
            return;
        const Pad &pad = pads_[static_cast<size_t>(player)];
        out.connected = player == 0 || pad.used;
        out.buttons = pad.buttons;
        out.lx = pad.lx;
        out.ly = pad.ly;
        out.rx = pad.rx;
        out.ry = pad.ry;
        for (size_t i = 0; i < out.pressure.size(); ++i)
            out.pressure[i] = pad.buttons & bozo::libs::kPadPressureOrder[i] ? 255 : 0;
    }

    void Session::stateMessage(bool ok, const std::string &message)
    {
        stateDone_ = true;
        stateText_ = std::string(ok ? "state ok " : "state failed ") + message;
    }

    void Session::frameEnded()
    {
        const std::string frame = std::to_string(host_->framesEnded());
        if (awaitingState_)
        {
            if (!stateDone_)
                return;
            awaitingState_ = false;
            reply(stateText_);
        }
        else if (awaitingCall_)
        {
            con::guestcall::Result result;
            awaitingCall_ = false;
            if (!con::guestcall::take(result))
                reply("error the call did not run");
            else if (!result.found)
                reply("error no function at that address");
            else
            {
                char text[64];
                std::snprintf(text, sizeof text, "result %x %.9g", result.value, static_cast<double>(result.real));
                reply(text);
            }
        }
        else if (remaining_)
        {
            if (--remaining_)
                return;
            reply("frame " + frame);
        }
        else if (!greeted_)
            reply("ready " + frame);
        greeted_ = true;
        std::string line;
        while (std::getline(std::cin, line))
            if (!command(line))
                return;
        host_->requestStop();
    }

    bool Session::command(const std::string &line)
    {
        std::istringstream in(line);
        std::string name;
        in >> name;
        if (name == "run")
        {
            uint64_t frames = 1;
            in >> frames;
            remaining_ = std::max<uint64_t>(frames, 1);
            return false;
        }
        if (name == "quit")
        {
            host_->requestStop();
            reply("bye");
            return false;
        }
        if (name == "save" || name == "load")
        {
            std::string path;
            std::getline(in >> std::ws, path);
            if (path.empty())
            {
                reply("error " + name + " needs a path");
                return true;
            }
            awaitingState_ = true;
            stateDone_ = false;
            if (name == "save")
                host_->requestSave(path);
            else
                host_->requestLoad(path);
            return false;
        }
        if (name == "pad")
        {
            unsigned player = 0, buttons = 0, lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;
            in >> player >> std::hex >> buttons >> std::dec >> lx >> ly >> rx >> ry;
            if (player >= pads_.size() || buttons > 0xffffu || std::max({lx, ly, rx, ry}) > 0xffu)
            {
                reply("error pad PLAYER BUTTONS LX LY RX RY");
                return true;
            }
            pads_[player] = {true, static_cast<uint16_t>(buttons), static_cast<uint8_t>(lx), static_cast<uint8_t>(ly),
                             static_cast<uint8_t>(rx), static_cast<uint8_t>(ry)};
            reply("ok");
            return true;
        }
        if (name == "r")
        {
            uint64_t address = 0, length = 0;
            in >> std::hex >> address >> length;
            address &= kRamSize - 1;
            if (!length || length > kLargestRead || address + length > kRamSize)
            {
                reply("error r ADDRESS LENGTH");
                return true;
            }
            static const char digits[] = "0123456789abcdef";
            std::string text(length * 2, '0');
            for (uint64_t i = 0; i < length; ++i)
            {
                text[i * 2] = digits[ram_[address + i] >> 4];
                text[i * 2 + 1] = digits[ram_[address + i] & 15];
            }
            reply(text);
            return true;
        }
        if (name == "w")
        {
            uint64_t address = 0;
            std::string bytes;
            in >> std::hex >> address >> bytes;
            address &= kRamSize - 1;
            const bool hex = std::all_of(bytes.begin(), bytes.end(), [](char c) { return nibble(c) >= 0; });
            if (bytes.empty() || bytes.size() % 2 || !hex || address + bytes.size() / 2 > kRamSize)
            {
                reply("error w ADDRESS HEXBYTES");
                return true;
            }
            for (size_t i = 0; i < bytes.size(); i += 2)
                ram_[address + i / 2] = static_cast<uint8_t>(nibble(bytes[i]) << 4 | nibble(bytes[i + 1]));
            reply("ok");
            return true;
        }
        if (name == "dump")
        {
            std::string path;
            std::getline(in >> std::ws, path);
            std::FILE *file = path.empty() ? nullptr : std::fopen(path.c_str(), "wb");
            if (!file)
            {
                reply("error dump PATH");
                return true;
            }
            const bool written = std::fwrite(ram_, 1, kRamSize, file) == kRamSize;
            std::fclose(file);
            reply(written ? "ok" : "error the dump was not written");
            return true;
        }
        if (name == "call")
        {
            con::guestcall::Request request;
            in >> std::hex >> request.address >> std::dec;
            std::string word;
            size_t integers = 0, floats = 0;
            bool valid = request.address != 0;
            while (valid && in >> word)
            {
                if (word[0] == 'f' && floats < request.floats.size())
                    request.floats[floats++] = std::strtof(word.c_str() + 1, nullptr);
                else if (word[0] == '@' && integers < request.integers.size() && word.size() % 2 == 1 &&
                         std::all_of(word.begin() + 1, word.end(), [](char c) { return nibble(c) >= 0; }))
                {
                    for (size_t i = 1; i < word.size(); i += 2)
                        request.blobs[integers].push_back(static_cast<uint8_t>(nibble(word[i]) << 4 | nibble(word[i + 1])));
                    ++integers;
                }
                else if (word[0] != 'f' && word[0] != '@' && integers < request.integers.size() &&
                         std::all_of(word.begin(), word.end(), [](char c) { return nibble(c) >= 0; }))
                    request.integers[integers++] = static_cast<uint32_t>(std::stoul(word, nullptr, 16));
                else
                    valid = false;
            }
            if (!valid)
            {
                reply("error call ADDRESS [HEX | @HEXBYTES | fFLOAT]...");
                return true;
            }
            con::guestcall::request(std::move(request));
            awaitingCall_ = true;
            return false;
        }
        if (name == "stat")
        {
            reply(status ? status() : "");
            return true;
        }
        reply("error unknown command " + name);
        return true;
    }
}
